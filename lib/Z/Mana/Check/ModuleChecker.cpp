#include "ModuleChecker.hpp"

#include <Z/Mana/Types/Substitution.hpp>
#include <algorithm>
#include <cassert>
#include <memory>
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
        const auto body    = syntax.get_annotation();
        const auto nominal = m_context.types.intern(
            NamedType{id, m_context.declarations[id.value].type_parameters});
        const auto* structure =
            as<ZAnno::StructAnnotationNode<ZOffsetType>>(body);
        const auto* variant =
            as<ZAnno::VariantAnnotationNode<ZOffsetType>>(body);
        if (body == nullptr || structure != nullptr || variant != nullptr ||
            as<ZAnno::EnumAnnotationNode<ZOffsetType>>(body) != nullptr) {
            return nominal;
        }
        return this->type_or_opaque(body, checker);
    }

    bool ModuleChecker::is_opaque(TypeId type) const {
        const auto* named = std::get_if<NamedType>(&m_context.types.get(type));
        if (named == nullptr) return false;
        const auto* syntax = dynamic_cast<const TypeDecl*>(
            m_context.declarations[named->declaration.value].syntax);
        return syntax != nullptr && syntax->get_annotation() == nullptr;
    }

    void ModuleChecker::report_opaque(TypeId type, Span where) {
        m_context.report(DiagnosticCode::OpaqueValue, "WF-Opaque", where,
                         "`" + m_context.describe(type) +
                             "` is opaque, so its size is not known: use a "
                             "pointer to it");
    }

    TypeId ModuleChecker::type_of(const ZAnnotation& node, BodyChecker& body) {
        const auto type = this->type_or_opaque(node, body);
        if (!this->is_opaque(type)) return type;
        this->report_opaque(type, this->span(*node));
        return this->error();
    }

    TypeId ModuleChecker::type_or_opaque(const ZAnnotation& node,
                                         BodyChecker&       body) {
        auto& types = m_context.types;
        if (const auto* named =
                as<ZAnno::NamedAnnotationNode<ZOffsetType>>(node)) {
            return this->named_type(*named, body);
        }
        if (const auto* pointer =
                as<Anno::PointerAnnotation<ZOffsetType>>(node)) {
            const auto pointee =
                this->type_or_opaque(pointer->get_pointee(), body);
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
        const auto& first = node.get_segments().front();
        if (std::holds_alternative<Collect::Unresolved>(
                this->entity(first.name))) {
            return this->error();
        }
        if (node.get_segments().size() > 1) {
            this->unsupported(node, "a path to a type");
            return this->error();
        }

        const auto name = this->type_named(first.name, body);
        if (!name) return this->error();
        const auto arguments = this->type_arguments(
            name->parameters, first.arguments,
            {this->text(*first.name), "WF-Named", this->span(node)}, body);
        if (!arguments) return this->error();
        return this->apply(*name, *arguments, this->span(node));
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
        Inference             inference(m_context.types);
        BodyChecker           checker(*this, inference);
        std::optional<TypeId> annotation;
        if (syntax->get_annotation()) {
            annotation = this->type_of(syntax->get_annotation(), checker);
        }
        const auto initializer = checker.constant(*syntax, annotation);
        checker.settle();
        auto value = checker.evaluate(initializer, "K28");
        auto body  = checker.take();

        auto& type = m_constant_types.at(id);
        if (!type) type = annotation.value_or(body[initializer].type);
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

    std::vector<std::vector<DeclId>> ModuleChecker::function_groups() const {
        // Tarjan's algorithm for strongly connected components. It keeps its
        // own stack, because a chain of calls can be long.
        struct Mark {
            std::size_t index;
            std::size_t low;
            bool        is_open;
        };
        struct Visit {
            DeclId      function;
            std::size_t next_use;
        };
        static const std::vector<DeclId> no_uses;

        const auto uses_of = [this](DeclId id) -> const std::vector<DeclId>& {
            const auto found = m_names.uses.find(id);
            return found != m_names.uses.end() ? found->second : no_uses;
        };

        std::vector<std::vector<DeclId>> groups;
        std::unordered_map<DeclId, Mark> marks;
        std::vector<DeclId>              open;
        std::vector<Visit>               visits;

        const auto enter = [&](DeclId id) {
            marks.emplace(id, Mark{marks.size(), marks.size(), true});
            open.push_back(id);
            visits.push_back({id, 0});
        };
        for (const auto& statement: statements_of(m_file)) {
            const auto* let =
                dynamic_cast<const Let*>(declaration_in(statement));
            const auto* function =
                let != nullptr ? as<Function>(let->get_initializer()) : nullptr;
            if (function == nullptr ||
                this->text(*let->get_identifier()) == "_") {
                continue;
            }
            const auto root =
                std::get<DeclId>(this->entity(let->get_identifier()));
            if (marks.contains(root)) continue;

            enter(root);
            while (!visits.empty()) {
                const auto  id   = visits.back().function;
                const auto& uses = uses_of(id);
                if (visits.back().next_use < uses.size()) {
                    const auto use  = uses[visits.back().next_use++];
                    const auto seen = marks.find(use);
                    if (seen == marks.end()) {
                        enter(use);
                    } else if (seen->second.is_open) {
                        auto& low = marks.at(id).low;
                        low       = std::min(low, seen->second.index);
                    }
                    continue;
                }

                visits.pop_back();
                const auto mark = marks.at(id);
                if (!visits.empty()) {
                    auto& low = marks.at(visits.back().function).low;
                    low       = std::min(low, mark.low);
                }
                if (mark.low != mark.index) continue;

                auto&  group = groups.emplace_back();
                DeclId member{};
                do {
                    member = open.back();
                    open.pop_back();
                    marks.at(member).is_open = false;
                    group.push_back(member);
                } while (member != id);
            }
        }
        return groups;
    }

    void ModuleChecker::check_functions(std::span<const DeclId> group) {
        Inference inference(m_context.types);

        struct Member {
            DeclId                       id;
            const Let*                   syntax;
            std::unique_ptr<BodyChecker> checker;
            ExpressionId                 function{};
        };
        std::vector<Member> members;
        for (const auto id: group) {
            const auto* syntax = dynamic_cast<const Let*>(
                m_context.declarations[id.value].syntax);
            auto checker = std::make_unique<BodyChecker>(*this, inference, id);
            m_functions.emplace(
                id,
                FunctionState{checker->begin_function(*syntax), &inference});
            members.push_back({id, syntax, std::move(checker)});
        }
        for (auto& member: members) {
            member.function = member.checker->finish_function(*member.syntax);
        }

        std::vector<BodyChecker*> bodies;
        for (const auto& member: members)
            bodies.push_back(member.checker.get());
        BodyChecker::settle(inference, bodies);
        for (auto& member: members) {
            auto       body           = member.checker->take();
            const auto type           = body[member.function].type;
            m_functions.at(member.id) = {type, nullptr};
            this->check_scope(type, *member.syntax);
            m_result.functions.emplace(
                member.id,
                TypedFunction{type, std::move(body), member.function});
        }
    }

    void ModuleChecker::check_scope(TypeId type, const Let& function) {
        const auto parameters =
            this->type_parameters(*as<Function>(function.get_initializer()));
        std::vector<TypeId> leaves;
        collect_leaves(m_context.types, type, leaves);
        for (const auto leaf: leaves) {
            if (!std::holds_alternative<ParameterType>(
                    m_context.types.get(leaf)) ||
                std::ranges::contains(parameters, leaf)) {
                continue;
            }
            const auto name = function.get_identifier();
            m_context.report(
                DiagnosticCode::UnknownType, "WF-Var", this->span(*name),
                "the type of `" + std::string(this->text(*name)) +
                    "` would contain `" + m_context.describe(leaf) +
                    "`, a type parameter of another function: write its types "
                    "out");
            return;
        }
    }

    std::optional<TypeId> ModuleChecker::type_of_function(
        DeclId function, const Inference& inference) {
        const auto found = m_functions.find(function);
        if (found == m_functions.end()) return std::nullopt;
        const auto& state = found->second;
        // Functions are checked before the code that uses them, or together
        // with it.
        assert(state.inference == nullptr || state.inference == &inference);
        (void) inference;
        return state.type;
    }

    TypedModule ModuleChecker::run() {
        const auto statements = statements_of(m_file);
        {
            // The sizes of arrays in the types are expressions.
            Inference   inference(m_context.types);
            BodyChecker checker(*this, inference);
            this->declare_types(statements, checker);
            checker.settle();
        }
        for (const auto& group: this->function_groups()) {
            this->check_functions(group);
        }
        this->check_defaults();
        for (const auto& statement: statements) {
            const auto* let =
                dynamic_cast<const Let*>(declaration_in(statement));
            if (let == nullptr || this->text(*let->get_identifier()) == "_") {
                continue;
            }
            const auto  entity = this->entity(let->get_identifier());
            const auto* id     = std::get_if<DeclId>(&entity);
            if (id != nullptr && m_context.declarations[id->value].kind ==
                                     Collect::DeclKind::Constant) {
                this->type_of_constant(*id, this->span(*let->get_identifier()));
            }
        }

        Inference   inference(m_context.types);
        BodyChecker main(*this, inference);
        m_result.main_statements = main.main(statements);
        m_result.main            = main.take();
        this->check_defaults();
        return std::move(m_result);
    }
}  // namespace Z::Mana::Check
