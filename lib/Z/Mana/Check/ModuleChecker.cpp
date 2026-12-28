#include "ModuleChecker.hpp"

#include <cassert>
#include <string>
#include <utility>

#include "BodyChecker.hpp"
#include "Literals.hpp"

namespace Z::Mana::Check {
    ModuleChecker::ModuleChecker(const ParsedFile&          file,
                                 const Collect::Resolution& names,
                                 Context&                   context) :
        m_file(file), m_names(names), m_context(context) {
    }

    Context& ModuleChecker::context() {
        return m_context;
    }

    std::string_view ModuleChecker::text(
        const AST::Node<ZOffsetType>& node) const {
        return m_file.text_of(node);
    }

    std::string_view ModuleChecker::text(Span span) const {
        return m_file.text->text().substr(span.range.begin,
                                          span.range.end - span.range.begin);
    }

    Span ModuleChecker::span(const AST::Node<ZOffsetType>& node) const {
        return {m_file.source, node.location()};
    }

    Collect::Entity ModuleChecker::entity(const ZAtomic& name) const {
        const auto entity = m_names.names.at(name.get());
        if (const auto* local = std::get_if<LocalId>(&entity)) {
            if (const auto& same = m_names.locals[local->value].same_as) {
                return *same;
            }
        }
        return entity;
    }

    TypeId ModuleChecker::error() {
        return m_context.types.intern(ErrorType{});
    }

    void ModuleChecker::unsupported(const AST::Node<ZOffsetType>& node,
                                    std::string_view              what) {
        m_context.report(DiagnosticCode::Unsupported, "", this->span(node),
                         std::string(what) + " cannot be checked yet");
    }

    TypeId ModuleChecker::type_of(DeclId id, BodyChecker& body) {
        const auto [entry, inserted] = m_types.try_emplace(id);
        if (!inserted) {
            if (entry->second) return *entry->second;
            const auto& declaration = m_context.declarations[id.value];
            m_context.report(
                DiagnosticCode::CyclicDefinition, "K6", *declaration.span,
                "the alias `" +
                    std::string(m_context.names.text(declaration.name)) +
                    "` stands for itself");
            entry->second = this->error();
            return *entry->second;
        }
        const auto* syntax = dynamic_cast<const TypeDecl*>(
            m_context.declarations[id.value].syntax);
        assert(syntax != nullptr);
        const auto type = this->alias_or_nominal(id, *syntax, body);
        // A cycle was reported meanwhile. Keep its error.
        auto& result = m_types.at(id);
        if (!result) result = type;
        return *result;
    }

    TypeId ModuleChecker::alias_or_nominal(DeclId id, const TypeDecl& syntax,
                                           BodyChecker& checker) {
        const auto  body    = syntax.get_annotation();
        const auto  nominal = m_context.types.intern(NamedType{id, {}});
        const auto* structure =
            as<ZAnno::StructAnnotationNode<ZOffsetType>>(body);
        const auto* variant =
            as<ZAnno::VariantAnnotationNode<ZOffsetType>>(body);
        if ((structure != nullptr && !structure->get_generics().empty()) ||
            (variant != nullptr && !variant->get_generics().empty())) {
            return this->error();  // Reported when names were resolved.
        }
        if (body == nullptr || structure != nullptr || variant != nullptr ||
            as<ZAnno::EnumAnnotationNode<ZOffsetType>>(body) != nullptr) {
            return nominal;
        }
        return this->type_of(body, checker);
    }

    TypeId ModuleChecker::type_of(const ZAnnotation& node, BodyChecker& body) {
        auto& types = m_context.types;
        if (const auto* named =
                as<ZAnno::NamedAnnotationNode<ZOffsetType>>(node)) {
            return this->named_type(*named, body);
        }
        if (const auto* pointer =
                as<Anno::PointerAnnotation<ZOffsetType>>(node)) {
            const auto pointee = this->type_of(pointer->get_pointee(), body);
            return types.intern(PointerType{pointee, pointer->is_const()
                                                         ? Mutability::Const
                                                         : Mutability::Mut});
        }
        if (const auto* array = as<Anno::ArrayAnnotation<ZOffsetType>>(node)) {
            const auto element = this->type_of(array->get_element(), body);
            const auto size    = body.array_size(array->get_num_elements());
            if (!size) return this->error();
            return types.intern(ArrayType{element, *size});
        }
        if (const auto* chain = as<Anno::ChainAnnotation<ZOffsetType>>(node)) {
            const auto parameter = this->type_of(chain->get_from(), body);
            const auto result    = this->type_of(chain->get_to(), body);
            return types.intern(FunctionType{parameter, result});
        }
        this->unsupported(*node, "`..`");
        return this->error();
    }

    TypeId ModuleChecker::named_type(
        const ZAnno::NamedAnnotationNode<ZOffsetType>& node,
        BodyChecker&                                   body) {
        const auto& first  = node.get_segments().front();
        const auto  entity = this->entity(first.name);
        if (std::holds_alternative<Collect::Unresolved>(entity)) {
            return this->error();
        }
        if (node.get_segments().size() > 1) {
            this->unsupported(node, "a path to a type");
            return this->error();
        }

        const auto* prelude = std::get_if<TypeId>(&entity);
        const auto  type = prelude != nullptr
                               ? *prelude
                               : this->type_of(std::get<DeclId>(entity), body);
        if (!first.arguments.empty() && type != this->error()) {
            m_context.report(DiagnosticCode::WrongTypeArguments, "WF-Named",
                             this->span(node),
                             "`" + std::string(this->text(*first.name)) +
                                 "` has no type parameters");
            return this->error();
        }
        return type;
    }

    TypeId ModuleChecker::type_of_constant(DeclId id, Span use) {
        const auto [entry, inserted] = m_constant_types.try_emplace(id);
        if (!inserted) {
            if (!entry->second) {
                m_context.report(DiagnosticCode::CyclicDefinition, "K28", use,
                                 "this constant is defined through itself, "
                                 "so it has no value");
                entry->second = this->error();
            }
            return *entry->second;
        }

        const auto* syntax =
            dynamic_cast<const Let*>(m_context.declarations[id.value].syntax);
        assert(syntax != nullptr);
        BodyChecker checker(*this);
        const auto  initializer = checker.constant(*syntax);
        checker.settle();
        auto value = checker.evaluate(initializer, "K28");
        auto body  = checker.take();

        auto& type = m_constant_types.at(id);
        if (!type) type = body[initializer].type;
        m_result.constants.emplace(
            id, TypedConstant{*type, std::move(body), initializer,
                              std::move(value)});
        return *type;
    }

    const ConstantValue* ModuleChecker::value_of(DeclId constant) const {
        const auto found = m_result.constants.find(constant);
        if (found == m_result.constants.end() || !found->second.value) {
            return nullptr;
        }
        return &*found->second.value;
    }

    TypedModule ModuleChecker::run() {
        BodyChecker main(*this);
        for (const auto& statement: statements_of(m_file)) {
            const auto* let =
                dynamic_cast<const Let*>(declaration_in(statement));
            if (let != nullptr && this->text(*let->get_identifier()) != "_") {
                // A `let` that declares a function or a constant does not
                // run with the statements.
                const auto name   = let->get_identifier();
                const auto entity = this->entity(name);
                if (const auto* id = std::get_if<DeclId>(&entity)) {
                    if (m_context.declarations[id->value].kind ==
                        Collect::DeclKind::Constant) {
                        this->type_of_constant(*id, this->span(*name));
                    } else if (as<Function>(let->get_initializer())
                                   ->get_generics()
                                   .empty()) {
                        this->unsupported(*name, "a function");
                    }
                    continue;
                }
            }
            if (const auto id = main.statement(statement)) {
                m_result.main_statements.push_back(*id);
            }
            // Each statement at the top level decides its own types. Only
            // the code inside a function or a block is solved together.
            main.settle();
        }
        m_result.main = main.take();
        return std::move(m_result);
    }
}  // namespace Z::Mana::Check
