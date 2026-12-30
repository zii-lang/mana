#include <Z/Mana/Collect/Resolver.hpp>
#include <algorithm>
#include <cassert>
#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>

#include "../Syntax.hpp"

namespace Z::Mana::Collect {
    namespace {
        using namespace Syntax;

        /// What a name must be where it is written.
        enum class Expected { Value, Type };

        /// Why the locals outside a scope are not visible inside it.
        enum class Barrier {
            None,
            /// A function captures nothing (C1).
            Function,
            /// A default value in a type declaration is checked without any
            /// variables.
            TypeDeclaration,
            /// A module-level constant is visible in any order (U3), so its
            /// initializer cannot depend on the statements before it.
            Constant,
        };

        struct Scope {
            Barrier                            barrier = Barrier::None;
            std::unordered_map<NameId, Entity> names;
        };

        /// The names that a pattern or a condition binds, in order.
        using Bindings = std::vector<LocalId>;

        class Resolver {
           private:
            const ParsedFile&  m_file;
            Context&           m_context;
            Resolution         m_result;
            std::vector<Scope> m_scopes;
            /// The module-level function whose body is being visited.
            std::optional<DeclId> m_function;
            /// The type parameters of the functions and types around the code
            /// being visited, from the outside to the inside.
            std::vector<TypeId> m_type_parameters;

            /// The first module-level `let const` of each name, while the
            /// module's declarations are collected.
            std::unordered_map<NameId, const Let*>      m_constants;
            std::unordered_map<const Let*, bool>        m_is_constant;
            std::unordered_map<NameId, const TypeDecl*> m_module_types;
            /// The same as m_is_constant, for the default values of fields.
            std::unordered_map<const AST::ExpressionNode<ZOffsetType>*, bool>
                m_is_constant_default;

            // ─────────────────────────────────────────────
            // Helpers
            // ─────────────────────────────────────────────

            std::string_view text(const ZAtomic& name) const {
                return m_file.text_of(*name);
            }

            NameId intern(const ZAtomic& name) {
                return m_context.names.intern(this->text(name));
            }

            Span span(const AST::Node<ZOffsetType>& node) const {
                return {m_file.source, node.location()};
            }

            void report(DiagnosticCode code, std::string rule, Span where,
                        std::string message, std::vector<Label> related = {}) {
                m_context.report(code, std::move(rule), where,
                                 std::move(message), std::move(related));
            }

            void unsupported(const AST::Node<ZOffsetType>& node,
                             std::string_view              what) {
                this->report(DiagnosticCode::Unsupported, "", this->span(node),
                             std::string(what) + " cannot be checked yet");
            }

            template<typename F>
            void in_scope(Barrier barrier, F visit) {
                m_scopes.push_back({barrier, {}});
                visit();
                m_scopes.pop_back();
            }

            // ─────────────────────────────────────────────
            // Lookup
            // ─────────────────────────────────────────────

            /// Records what `name` refers to, and reports it if that is
            /// nothing or the wrong kind of thing.
            void refer(const ZAtomic& name, Expected expected) {
                const auto entity          = this->find(name, expected);
                m_result.names[name.get()] = entity;

                const auto* id = std::get_if<DeclId>(&entity);
                if (id != nullptr && m_function &&
                    m_context.declarations[id->value].kind ==
                        DeclKind::Function) {
                    m_result.uses[*m_function].push_back(*id);
                }
            }

            Entity find(const ZAtomic& name, Expected expected) {
                const auto             id      = this->intern(name);
                auto                   barrier = Barrier::None;
                std::optional<LocalId> hidden;
                auto                   hidden_by = Barrier::None;

                for (auto scope = m_scopes.rbegin(); scope != m_scopes.rend();
                     ++scope) {
                    if (const auto found = scope->names.find(id);
                        found != scope->names.end()) {
                        const auto* local =
                            std::get_if<LocalId>(&found->second);
                        if (local == nullptr || barrier == Barrier::None) {
                            return this->expect(name, found->second, expected);
                        }
                        if (!hidden) {
                            hidden    = *local;
                            hidden_by = barrier;
                        }
                    }
                    if (barrier == Barrier::None) barrier = scope->barrier;
                }
                if (const auto found = m_context.prelude.find(id);
                    found != m_context.prelude.end()) {
                    return this->expect(name, found->second, expected);
                }
                if (const auto found = m_context.prelude_cases.find(id);
                    found != m_context.prelude_cases.end()) {
                    return this->expect(name, found->second, expected);
                }

                if (hidden) {
                    this->report_hidden(name, *hidden, hidden_by);
                } else if (this->text(name) == "self") {
                    this->report(DiagnosticCode::MisplacedSelf, "R8",
                                 this->span(*name),
                                 "`self` exists only in the methods of a trait "
                                 "or an enforce");
                } else {
                    const bool is_type = expected == Expected::Type;
                    this->report(
                        DiagnosticCode::UnknownName,
                        is_type ? "WF-Named" : "T-Var", this->span(*name),
                        (is_type ? "unknown type `" : "unknown name `") +
                            std::string(this->text(name)) + "`");
                }
                return Unresolved{};
            }

            void report_hidden(const ZAtomic& name, LocalId local,
                               Barrier barrier) {
                std::string      rule;
                std::string_view where;
                switch (barrier) {
                    case Barrier::Function:
                        rule = "C1";
                        where =
                            "this function: a `func` captures nothing, so "
                            "pass it as a parameter";
                        break;
                    case Barrier::TypeDeclaration:
                        rule  = "T-TypeDecl";
                        where = "a type declaration";
                        break;
                    case Barrier::Constant:
                        rule  = "K28";
                        where = "the value of a constant";
                        break;
                    case Barrier::None:
                        assert(false && "a visible local is not hidden");
                        break;
                }
                this->report(DiagnosticCode::HiddenLocal, std::move(rule),
                             this->span(*name),
                             "the variable `" + std::string(this->text(name)) +
                                 "` is not visible in " + std::string(where),
                             {{m_result.locals[local.value].span,
                               "the variable is declared here"}});
            }

            /// Returns `entity` if it is of the expected kind.
            Entity expect(const ZAtomic& name, Entity entity,
                          Expected expected) {
                if (std::holds_alternative<Unresolved>(entity)) return entity;

                const auto* declaration = std::get_if<DeclId>(&entity);
                const bool  is_type =
                    std::holds_alternative<TypeId>(entity) ||
                    (declaration != nullptr &&
                     m_context.declarations[declaration->value].kind ==
                         DeclKind::Type);
                if (is_type == (expected == Expected::Type)) return entity;

                const auto quoted = "`" + std::string(this->text(name)) + "`";
                if (is_type) {
                    this->report(DiagnosticCode::NotAValue, "T-Var",
                                 this->span(*name),
                                 quoted + " is a type, not a value");
                } else {
                    this->report(DiagnosticCode::NotAType, "WF-Named",
                                 this->span(*name), quoted + " is not a type");
                }
                return Unresolved{};
            }

            // ─────────────────────────────────────────────
            // Declarations
            // ─────────────────────────────────────────────

            LocalId add_local(const ZAtomic& name) {
                const auto id =
                    LocalId{static_cast<std::uint32_t>(m_result.locals.size())};
                m_result.locals.push_back(
                    {this->intern(name), this->span(*name), std::nullopt});
                m_result.names[name.get()] = id;
                return id;
            }

            /// Makes a new variable visible from here on. It hides an earlier
            /// one of the same name (K5).
            LocalId bind(const ZAtomic& name) {
                const auto id = this->add_local(name);
                this->show(id);
                return id;
            }

            void show(LocalId id) {
                m_scopes.back().names.insert_or_assign(
                    m_result.locals[id.value].name, id);
            }

            /// Adds a declaration to the current scope, where the names of
            /// declarations must be distinct.
            void declare(DeclKind kind, const ZAtomic& name,
                         const AST::DeclarationNode<ZOffsetType>& syntax,
                         bool                                     is_module) {
                const auto id = DeclId{
                    static_cast<std::uint32_t>(m_context.declarations.size())};
                m_context.declarations.push_back({.kind   = kind,
                                                  .name   = this->intern(name),
                                                  .span   = this->span(*name),
                                                  .syntax = &syntax});
                this->declare(name, id, is_module);
            }

            void declare(const ZAtomic& name, Entity entity, bool is_module) {
                m_result.names[name.get()] = entity;

                const auto id     = this->intern(name);
                const auto quoted = "`" + std::string(this->text(name)) + "`";
                if (is_module && (m_context.prelude.contains(id) ||
                                  m_context.prelude_cases.contains(id))) {
                    this->report(DiagnosticCode::ReservedName, "U10",
                                 this->span(*name),
                                 quoted + " is a name of the prelude");
                }

                const auto [entry, inserted] =
                    m_scopes.back().names.try_emplace(id, entity);
                if (inserted) return;

                std::vector<Label> related;
                if (const auto* first = std::get_if<DeclId>(&entry->second)) {
                    if (const auto& where =
                            m_context.declarations[first->value].span) {
                        related.push_back({*where, "first declared here"});
                    }
                }
                this->report(DiagnosticCode::DuplicateDeclaration,
                             is_module ? "U3" : "K7", this->span(*name),
                             quoted + " is already declared in this " +
                                 (is_module ? "module" : "block"),
                             std::move(related));
            }

            /// Declares what is visible in the whole block, before its
            /// statements are visited in order (K7).
            void collect(std::span<const ZStatement> statements,
                         bool                        is_module) {
                if (is_module) this->collect_constants(statements);

                for (const auto& statement: statements) {
                    const auto* node = declaration_in(statement);
                    if (node == nullptr) continue;

                    if (node->is_public()) this->report_pub(*node, is_module);

                    using Trait =
                        ZAST::Declarations::TraitDeclarationNode<ZOffsetType>;
                    using Use =
                        ZAST::Declarations::UseDeclarationNode<ZOffsetType>;
                    if (const auto* type =
                            dynamic_cast<const TypeDecl*>(node)) {
                        this->declare(DeclKind::Type, type->get_id(), *node,
                                      is_module);
                    } else if (const auto* let =
                                   dynamic_cast<const Let*>(node)) {
                        if (is_module) this->collect_module_let(*let);
                    } else if (const auto* trait =
                                   dynamic_cast<const Trait*>(node)) {
                        this->unsupported(*trait->get_name(), "a trait");
                        this->declare(trait->get_name(), Unresolved{},
                                      is_module);
                    } else if (const auto* use =
                                   dynamic_cast<const Use*>(node)) {
                        this->unsupported(*use, "a `use`");
                        this->declare(use->get_alias() ? use->get_alias()
                                                       : use->get_path().back(),
                                      Unresolved{}, is_module);
                    } else {
                        this->unsupported(*node, "an `enforce`");
                    }
                }

                for (const auto& statement: statements) {
                    const auto* type = dynamic_cast<const TypeDecl*>(
                        declaration_in(statement));
                    if (type != nullptr && type->get_annotation()) {
                        this->type_body(*type);
                    }
                }
            }

            void type_body(const TypeDecl& node) {
                const auto  body = node.get_annotation();
                const auto* structure =
                    as<ZAnno::StructAnnotationNode<ZOffsetType>>(body);
                const auto* variant =
                    as<ZAnno::VariantAnnotationNode<ZOffsetType>>(body);
                if (structure == nullptr && variant == nullptr) {
                    this->annotation(body);
                    return;
                }
                const auto id =
                    std::get<DeclId>(m_result.names.at(node.get_id().get()));
                this->in_scope(Barrier::None, [&] {
                    const auto outer = m_type_parameters.size();
                    this->type_parameters(structure != nullptr
                                              ? structure->get_generics()
                                              : variant->get_generics());
                    auto& declaration = m_context.declarations[id.value];
                    declaration.type_parameters  = m_type_parameters;
                    declaration.outer_parameters = outer;
                    this->annotation(body);
                    m_type_parameters.resize(outer, TypeId{});
                });
            }

            /// Makes the type parameters visible in the current scope.
            void type_parameters(const ZGenerics& nodes) {
                // A default stands for a type outside of the declaration
                // (WF-Named), so it does not see the parameters.
                bool needs_default = false;
                for (const auto& node: nodes) {
                    if (node->get_default()) {
                        this->annotation(node->get_default());
                        needs_default = true;
                    } else if (needs_default) {
                        this->report(DiagnosticCode::InvalidDeclaration,
                                     "WF-Named", this->span(*node),
                                     "a parameter after one with a default "
                                     "needs a default too");
                    }
                }

                std::unordered_map<NameId, Span> seen;
                for (const auto& node: nodes) {
                    const auto name = node->get_name();
                    const auto id   = this->intern(name);
                    const auto [first, inserted] =
                        seen.emplace(id, this->span(*name));
                    if (!inserted) {
                        this->report(DiagnosticCode::DuplicateDeclaration,
                                     "WF-Var", this->span(*name),
                                     "the type parameter `" +
                                         std::string(this->text(name)) +
                                         "` is declared twice",
                                     {{first->second, "first declared here"}});
                    }
                    const bool is_bounded = !node->get_bounds().empty();
                    if (is_bounded) {
                        this->unsupported(*node->get_bounds().front(),
                                          "a bound");
                    }
                    const auto type = m_context.add_type_parameter(
                        {id, node.get(), is_bounded});
                    m_type_parameters.push_back(type);
                    const auto entity =
                        is_bounded ? Entity{Unresolved{}} : Entity{type};
                    m_result.names[name.get()] = entity;
                    m_scopes.back().names.insert_or_assign(id, entity);
                }
            }

            void report_pub(const AST::DeclarationNode<ZOffsetType>& node,
                            bool is_module) {
                // The node starts at the `pub`.
                auto where      = this->span(node);
                where.range.end = where.range.begin + 3;
                if (is_module) {
                    this->report(DiagnosticCode::MisplacedPub, "U21", where,
                                 "nothing can use `main.z`, so its "
                                 "declarations cannot be `pub`");
                } else {
                    this->report(DiagnosticCode::MisplacedPub, "U11", where,
                                 "`pub` is allowed only at the top level of a "
                                 "module file");
                }
            }

            /// A module-level function or constant is a declaration. Any other
            /// `let` is a statement, and is bound when it is reached.
            void collect_module_let(const Let& let) {
                const auto name = let.get_identifier();
                if (this->text(name) == "_") return;
                if (as<Function>(let.get_initializer()) != nullptr) {
                    this->declare(DeclKind::Function, name, let, true);
                } else if (this->is_constant(let)) {
                    this->declare(DeclKind::Constant, name, let, true);
                }
            }

            // ─────────────────────────────────────────────
            // Constants (K28)
            // ─────────────────────────────────────────────

            void collect_constants(std::span<const ZStatement> statements) {
                for (const auto& statement: statements) {
                    const auto* node = declaration_in(statement);
                    if (const auto* type =
                            dynamic_cast<const TypeDecl*>(node)) {
                        m_module_types.try_emplace(this->intern(type->get_id()),
                                                   type);
                    } else if (const auto* let = dynamic_cast<const Let*>(node);
                               let != nullptr && let->is_const()) {
                        m_constants.try_emplace(
                            this->intern(let->get_identifier()), let);
                    }
                }
            }

            /// Whether a module-level `let` is a constant (U22). This looks
            /// only at the form of its initializer. Types and values are
            /// checked when it is evaluated.
            bool is_constant(const Let& let) {
                if (!let.is_const() || !let.get_initializer()) return false;

                // Constants defined through each other count as constants, so
                // that evaluating them reports the cycle.
                const auto [entry, inserted] =
                    m_is_constant.try_emplace(&let, true);
                if (!inserted) return entry->second;

                const bool result   = this->is_constant(let.get_initializer());
                m_is_constant[&let] = result;
                return result;
            }

            bool is_constant(const ZExpression& node) {
                if (const auto* primary = as<Primary>(node)) {
                    return this->is_constant(primary->get_value());
                }
                if (const auto* group = as<Group>(node)) {
                    return this->is_constant(group->inner());
                }
                if (const auto* binary = as<Binary>(node)) {
                    return binary->get_op() != Expr::BinaryOperator::Coalesce &&
                           this->is_constant(binary->get_left()) &&
                           this->is_constant(binary->get_right());
                }
                if (const auto* prefix = as<Prefix>(node)) {
                    switch (prefix->get_operator()) {
                        case Expr::PrefixOperator::Neg:
                        case Expr::PrefixOperator::BNeg:
                        case Expr::PrefixOperator::LNeg:
                            return this->is_constant(prefix->get_expr());
                        default:
                            return false;
                    }
                }
                if (const auto* index = as<Index>(node)) {
                    return this->is_constant(index->expr()) &&
                           this->is_constant(index->access());
                }
                if (const auto* member = as<Member>(node)) {
                    return this->is_constant(member->get_base());
                }
                if (const auto* path = as<Path>(node)) {
                    // A positional case is a function until it is called.
                    return this->payload_size(*path) == 0U;
                }
                if (const auto* call = as<Call>(node)) {
                    // `Shape::Circle(1)` is a vari literal, not a call.
                    const auto  callee  = call->get_callee();
                    const auto* path    = as<Path>(callee);
                    const auto* primary = as<Primary>(callee);
                    const auto  size =
                        path != nullptr ? this->payload_size(*path)
                        : primary != nullptr
                            ? this->payload_size(primary->get_value())
                            : std::nullopt;
                    return size == call->get_argc() &&
                           std::all_of(call->arg_begin(), call->arg_end(),
                                       [this](const ZExpression& argument) {
                                           return this->is_constant(argument);
                                       });
                }
                if (const auto* literal = as<StructLiteral>(node)) {
                    return std::ranges::all_of(
                               literal->get_fields(),
                               [this](const auto& field) {
                                   return this->is_constant(field->get_value());
                               }) &&
                           this->has_constant_defaults(*literal);
                }
                return false;
            }

            bool is_constant(const ZAtomic& atomic) {
                const auto* literal = as<Literal>(atomic);
                if (literal == nullptr) {
                    const auto found = m_constants.find(this->intern(atomic));
                    return found != m_constants.end()
                               ? this->is_constant(*found->second)
                               : this->payload_size(atomic) == 0U;
                }
                switch (literal->get_kind()) {
                    case AST::Atomics::LiteralKind::Boolean:
                    case AST::Atomics::LiteralKind::Numeric:
                    case AST::Atomics::LiteralKind::String:
                    case AST::Atomics::LiteralKind::Char:
                        return true;
                    case AST::Atomics::LiteralKind::Array:
                        return std::ranges::all_of(
                            literal->get<std::vector<ZExpression>>(),
                            [this](const ZExpression& element) {
                                return this->is_constant(element);
                            });
                    default:
                        return false;
                }
            }

            /// The struct, enum or vari that `node` names. Empty if there is
            /// none.
            struct Nominal {
                const TypeDecl*          syntax  = nullptr;
                const Types::Definition* prelude = nullptr;
            };

            Nominal nominal_type(const ZExpression& node) {
                if (const auto* turbofish = as<Turbofish>(node)) {
                    return this->nominal_type(turbofish->get_base());
                }
                const auto* primary = as<Primary>(node);
                if (primary == nullptr ||
                    as<Literal>(primary->get_value()) != nullptr) {
                    return {};
                }
                auto name = primary->get_value();
                // As many steps as there can be aliases (K6), also in a cycle.
                for (std::size_t i = 0;
                     i <= m_context.declarations.size() + m_module_types.size();
                     ++i) {
                    const auto* type = this->type_named(name);
                    if (type == nullptr) {
                        return {nullptr, this->prelude_definition(name)};
                    }
                    const auto* alias =
                        as<ZAnno::NamedAnnotationNode<ZOffsetType>>(
                            type->get_annotation());
                    if (alias == nullptr) return {type, nullptr};
                    if (alias->get_segments().size() != 1) return {};
                    name = alias->get_segments().front().name;
                }
                return {};
            }

            const Types::Definition* prelude_definition(const ZAtomic& name) {
                const auto type = m_context.prelude.find(this->intern(name));
                if (type == m_context.prelude.end()) return nullptr;
                const auto* named = std::get_if<Types::NamedType>(
                    &m_context.types.get(type->second));
                if (named == nullptr) return nullptr;
                const auto found =
                    m_context.definitions.find(named->declaration);
                return found != m_context.definitions.end() ? &found->second
                                                            : nullptr;
            }

            const TypeDecl* type_named(const ZAtomic& name) {
                // Constants are collected before names are resolved. Only
                // types of the module are visible to them.
                const auto known = m_result.names.find(name.get());
                if (known == m_result.names.end()) {
                    const auto type = m_module_types.find(this->intern(name));
                    return type != m_module_types.end() ? type->second
                                                        : nullptr;
                }
                const auto* id = std::get_if<DeclId>(&known->second);
                return id != nullptr
                           ? dynamic_cast<const TypeDecl*>(
                                 m_context.declarations[id->value].syntax)
                           : nullptr;
            }

            /// How many arguments the case of a prelude type takes. Nothing
            /// if this is another name.
            std::optional<std::size_t> payload_size(const ZAtomic& name) {
                const auto found =
                    m_context.prelude_cases.find(this->intern(name));
                if (found == m_context.prelude_cases.end()) return std::nullopt;
                const auto& named = std::get<Types::NamedType>(
                    m_context.types.get(found->second.type));
                return std::get<Types::VariantDefinition>(
                           m_context.definitions.at(named.declaration))
                    .cases[found->second.item]
                    .payload.size();
            }

            /// How many arguments a case like `Color::Red` takes. Nothing if
            /// the path does not go through an enum or a vari. The name can
            /// still be missing from it.
            std::optional<std::size_t> payload_size(const Path& path) {
                const auto type = this->nominal_type(path.get_base());
                if (type.prelude != nullptr) {
                    const auto  id = this->intern(path.get_member());
                    const auto& cases =
                        std::get<Types::VariantDefinition>(*type.prelude).cases;
                    const auto found =
                        std::ranges::find(cases, id, &Types::VariantCase::name);
                    return found != cases.end() ? found->payload.size() : 0;
                }
                if (type.syntax == nullptr) return std::nullopt;
                const auto body = type.syntax->get_annotation();
                if (as<ZAnno::EnumAnnotationNode<ZOffsetType>>(body)) return 0;
                const auto* variant =
                    as<ZAnno::VariantAnnotationNode<ZOffsetType>>(body);
                if (variant == nullptr) return std::nullopt;
                for (const auto& item: variant->get_cases()) {
                    if (this->text(item->get_name()) ==
                            this->text(path.get_member()) &&
                        item->get_payload_kind() ==
                            ZAnno::VariantPayloadKind::Positional) {
                        return item->get_payload().size();
                    }
                }
                return 0;
            }

            /// Whether the fields that a struct literal leaves out have
            /// constants as their defaults.
            bool has_constant_defaults(const StructLiteral& literal) {
                const auto type = this->nominal_type(literal.get_type()).syntax;
                const auto* structure =
                    type != nullptr
                        ? as<ZAnno::StructAnnotationNode<ZOffsetType>>(
                              type->get_annotation())
                        : nullptr;
                if (structure == nullptr) return true;
                return std::ranges::all_of(
                    structure->get_fields(), [&](const auto& field) {
                        const auto name = this->text(field->get_name());
                        return !field->get_initializer() ||
                               std::ranges::any_of(
                                   literal.get_fields(),
                                   [&](const auto& written) {
                                       return this->text(written->get_name()) ==
                                              name;
                                   }) ||
                               this->is_constant_default(
                                   field->get_initializer());
                    });
            }

            bool is_constant_default(const ZExpression& node) {
                const auto [entry, inserted] =
                    m_is_constant_default.try_emplace(node.get(), true);
                if (!inserted) return entry->second;
                const bool result                 = this->is_constant(node);
                m_is_constant_default[node.get()] = result;
                return result;
            }

            // ─────────────────────────────────────────────
            // Statements
            // ─────────────────────────────────────────────

            /// Visits the statements of a block in a scope of their own.
            void block(std::span<const ZStatement> statements) {
                this->in_scope(Barrier::None, [&] {
                    this->collect(statements, false);
                    for (const auto& statement: statements) {
                        this->statement(statement);
                    }
                });
            }

            /// The body of an `if` or `loop` can be one statement without
            /// braces. What it declares ends with it.
            void body(const ZStatement& statement) {
                this->block(std::span(&statement, 1));
            }

            void statement(const ZStatement& node) {
                namespace S = AST::Statements;
                if (const auto* expression =
                        as<S::ExpressionStatement<ZOffsetType>>(node)) {
                    this->expression(expression->get());
                } else if (const auto* block =
                               as<S::BlockStatement<ZOffsetType>>(node)) {
                    this->block(
                        std::span(block->stmt_begin(), block->stmt_end()));
                } else if (const auto* flow =
                               as<S::FlowStatement<ZOffsetType>>(node)) {
                    if (flow->has_return_expr()) {
                        this->expression(flow->get_expr());
                    }
                } else if (const auto* let =
                               dynamic_cast<const Let*>(declaration_in(node))) {
                    this->let(*let);
                }
                // Other declarations were visited by collect(). Labels are not
                // names in a scope.
            }

            void let(const Let& let) {
                const auto name        = let.get_identifier();
                const auto declared    = m_result.names.find(name.get());
                const bool is_declared = declared != m_result.names.end();
                const auto entity =
                    is_declared ? declared->second : Entity{Unresolved{}};
                const bool is_function =
                    is_declared &&
                    as<Function>(let.get_initializer()) != nullptr;
                if (is_function) m_function = std::get<DeclId>(entity);
                const bool is_constant =
                    is_declared &&
                    as<Function>(let.get_initializer()) == nullptr;

                // Only this is a generic function (K3).
                const auto* function   = as<Function>(let.get_initializer());
                const bool  is_generic = function != nullptr &&
                                         !function->get_generics().empty() &&
                                         this->text(name) != "_";
                if (is_generic && let.get_annotation()) {
                    this->report(DiagnosticCode::MisplacedGeneric, "T-LetGen",
                                 this->span(*let.get_annotation()),
                                 "the variable of a generic function has no "
                                 "type annotation: write the types on the "
                                 "function");
                }

                this->in_scope(is_constant ? Barrier::Constant : Barrier::None,
                               [&] {
                                   if (let.get_annotation()) {
                                       this->annotation(let.get_annotation());
                                   }
                                   if (is_generic) {
                                       this->function(*function);
                                   } else if (let.get_initializer()) {
                                       this->expression(let.get_initializer());
                                   }
                               });

                if (is_function) m_function.reset();
                if (is_declared) {
                    // For the statements after it, it hides an earlier variable
                    // of the same name (K5).
                    m_scopes.back().names.insert_or_assign(this->intern(name),
                                                           entity);
                } else if (this->text(name) != "_") {
                    this->bind(name);  // `let _ = e;` binds nothing (V10).
                }
            }

            // ─────────────────────────────────────────────
            // Expressions
            // ─────────────────────────────────────────────

            void expression(const ZExpression& node) {
                if (const auto* primary = as<Primary>(node)) {
                    const auto  value   = primary->get_value();
                    const auto* literal = as<Literal>(value);
                    if (literal == nullptr) {
                        this->refer(value, Expected::Value);
                    } else if (literal->get_kind() ==
                               AST::Atomics::LiteralKind::Array) {
                        for (const auto& element:
                             literal->get<std::vector<ZExpression>>()) {
                            this->expression(element);
                        }
                    }
                } else if (const auto* group = as<Group>(node)) {
                    this->expression(group->inner());
                } else if (const auto* binary = as<Binary>(node)) {
                    this->expression(binary->get_left());
                    this->expression(binary->get_right());
                } else if (const auto* assignment =
                               as<Expr::AssignmentExpression<ZOffsetType>>(
                                   node)) {
                    this->expression(assignment->get_left());
                    // Only C has assignments with a type on the right.
                    this->expression(
                        std::get<ZExpression>(assignment->get_right()));
                } else if (const auto* prefix = as<Prefix>(node)) {
                    this->expression(prefix->get_expr());
                } else if (const auto* suffix =
                               as<Expr::SuffixExpression<ZOffsetType>>(node)) {
                    this->expression(suffix->get_expr());
                } else if (const auto* call = as<Call>(node)) {
                    this->expression(call->get_callee());
                    std::for_each(call->arg_begin(), call->arg_end(),
                                  [this](const ZExpression& argument) {
                                      this->expression(argument);
                                  });
                } else if (const auto* index = as<Index>(node)) {
                    this->expression(index->expr());
                    this->expression(index->access());
                } else if (const auto* member = as<Member>(node)) {
                    this->expression(member->get_base());
                } else if (const auto* path = as<Path>(node)) {
                    this->path_base(path->get_base());
                } else if (const auto* turbofish = as<Turbofish>(node)) {
                    this->expression(turbofish->get_base());
                    this->annotations(turbofish->get_arguments());
                } else if (const auto* literal = as<StructLiteral>(node)) {
                    this->path_base(literal->get_type());
                    for (const auto& field: literal->get_fields()) {
                        this->expression(field->get_value());
                    }
                } else if (const auto* function = as<Function>(node)) {
                    if (!function->get_generics().empty()) {
                        this->report(
                            DiagnosticCode::MisplacedGeneric, "T-LetGen",
                            this->span(*function->get_generics().front()),
                            "a function has type parameters only when a `let` "
                            "gives it a name");
                    }
                    this->function(*function);
                } else if (const auto* conditional = as<
                               ZExpr::ConditionalExpressionNode<ZOffsetType>>(
                               node)) {
                    this->conditional(*conditional);
                } else {
                    assert(false && "unknown kind of expression");
                }
            }

            /// The left side of a `::`, or the type of a struct literal. Its
            /// first segment names a type.
            void path_base(const ZExpression& node) {
                if (const auto* path = as<Path>(node)) {
                    this->path_base(path->get_base());
                } else if (const auto* turbofish = as<Turbofish>(node)) {
                    this->path_base(turbofish->get_base());
                    this->annotations(turbofish->get_arguments());
                } else if (const auto* primary = as<Primary>(node);
                           primary != nullptr &&
                           as<Literal>(primary->get_value()) == nullptr) {
                    this->refer(primary->get_value(), Expected::Type);
                } else {
                    // The grammar allows `f()::x`, but only a name can have
                    // members.
                    this->report(DiagnosticCode::NotAType, "WF-Named",
                                 this->span(*node),
                                 "only a type can stand before `::`");
                }
            }

            void function(const Function& node) {
                this->in_scope(Barrier::Function, [&] {
                    const auto outer = m_type_parameters.size();
                    this->type_parameters(node.get_generics());
                    if (!node.get_generics().empty()) {
                        m_result.type_parameters.emplace(
                            &node,
                            std::vector(m_type_parameters.begin() +
                                            static_cast<std::ptrdiff_t>(outer),
                                        m_type_parameters.end()));
                    }
                    const std::span params(node.arg_begin(), node.arg_end());

                    // The types come first: a parameter does not hide a type
                    // in its own signature.
                    for (const auto& param: params) {
                        if (param->get_annotation()) {
                            this->annotation(param->get_annotation());
                        }
                    }
                    if (node.get_return_type()) {
                        this->annotation(node.get_return_type());
                    }

                    Bindings bound;
                    for (const auto& param: params) {
                        const auto name = param->get_name();
                        if (this->text(name) == "self") {
                            this->report(DiagnosticCode::MisplacedSelf, "R8",
                                         this->span(*name),
                                         "`self` can only be a parameter of a "
                                         "method in a trait or an enforce");
                        }
                        if (this->text(name) == "_") {
                            // It has a place in the signature, and nothing
                            // can name it.
                            this->add_local(name);
                        } else {
                            this->bind_distinct(name, bound, "T-Func");
                        }
                    }
                    this->statement(node.get_body());
                    m_type_parameters.resize(outer, TypeId{});
                });
            }

            void conditional(
                const ZExpr::ConditionalExpressionNode<ZOffsetType>& node) {
                if (const auto& form = node.get_short_form()) {
                    this->expression(form->value);
                    this->in_scope(Barrier::None, [&] {
                        if (form->pattern) {
                            Bindings bound;
                            this->pattern(form->pattern, bound);
                        }
                        this->body(form->body);
                    });
                }
                if (const auto headers = node.get_headers()) {
                    for (const auto& header: headers->get_headers()) {
                        this->expression(header);
                    }
                }
                for (const auto& when: node.get_whens()) {
                    this->in_scope(Barrier::None, [&] {
                        this->condition(when->get_condition());
                        this->body(when->get_result());
                    });
                }
                if (const auto otherwise = node.get_else()) {
                    this->body(otherwise->get_result());
                }
            }

            // ─────────────────────────────────────────────
            // Conditions and patterns
            // ─────────────────────────────────────────────

            /// Binds a name that may appear only once in its list.
            void bind_distinct(const ZAtomic& name, Bindings& bound,
                               std::string rule) {
                const auto id    = this->intern(name);
                const auto first = this->find_binding(bound, id);
                if (first) this->report_twice(this->span(*name), *first, rule);
                bound.push_back(this->bind(name));
            }

            std::optional<LocalId> find_binding(const Bindings& bound,
                                                NameId          name) const {
                const auto found =
                    std::ranges::find_if(bound, [&](LocalId local) {
                        return m_result.locals[local.value].name == name;
                    });
                if (found == bound.end()) return std::nullopt;
                return *found;
            }

            void report_twice(Span where, LocalId first, std::string rule) {
                const auto& local = m_result.locals[first.value];
                this->report(
                    DiagnosticCode::DuplicateBinding, std::move(rule), where,
                    "`" + std::string(m_context.names.text(local.name)) +
                        "` is bound twice",
                    {{local.span, "first bound here"}});
            }

            /// Leaves what the condition binds in the current scope.
            Bindings condition(const ZCondition& node) {
                Bindings bound;
                if (const auto* expression =
                        as<ZAST::ExpressionConditionNode<ZOffsetType>>(node)) {
                    this->expression(expression->get_expression());
                } else if (const auto* group =
                               as<ZAST::GroupConditionNode<ZOffsetType>>(
                                   node)) {
                    return this->condition(group->get_inner());
                } else if (const auto* half =
                               as<ZAST::HalfCondition<ZOffsetType>>(node)) {
                    this->expression(half->get_comparison().operand);
                } else if (const auto* is =
                               as<ZAST::PatternConditionNode<ZOffsetType>>(
                                   node)) {
                    if (is->get_subject()) this->expression(is->get_subject());
                    this->pattern(is->get_pattern(), bound);
                } else if (const auto* both =
                               as<ZAST::ConditionCombinatorNode<ZOffsetType>>(
                                   node)) {
                    return both->get_operator() ==
                                   ZAST::ConditionCombinatorOperator::And
                               ? this->and_condition(*both)
                               : this->or_condition(*both);
                } else if (const auto* function =
                               as<ZAST::FunctionConditionNode<ZOffsetType>>(
                                   node)) {
                    if (const auto* exact =
                            as<ZAST::ExactConditionNode<ZOffsetType>>(node)) {
                        for (const auto& argument: exact->get_arguments()) {
                            this->expression(argument);
                        }
                    }
                    this->refer(function->get_id(), Expected::Value);
                    if (const auto& comparison = function->get_comparison()) {
                        this->expression(comparison->operand);
                    }
                } else {
                    assert(false && "unknown kind of condition");
                }
                return bound;
            }

            /// The right side sees what the left side binds (C-And).
            Bindings and_condition(
                const ZAST::ConditionCombinatorNode<ZOffsetType>& node) {
                auto       bound = this->condition(node.get_lhs());
                const auto right = this->condition(node.get_rhs());
                for (const auto id: right) {
                    const auto& local = m_result.locals[id.value];
                    if (const auto first =
                            this->find_binding(bound, local.name)) {
                        this->report_twice(local.span, *first, "C-And");
                    }
                }
                bound.insert(bound.end(), right.begin(), right.end());
                return bound;
            }

            /// Both sides must bind the same names (K4). They are the same
            /// variables, because the body cannot know which side matched.
            Bindings or_condition(
                const ZAST::ConditionCombinatorNode<ZOffsetType>& node) {
                Bindings left;
                Bindings right;
                this->in_scope(Barrier::None,
                               [&] { left = this->condition(node.get_lhs()); });
                this->in_scope(Barrier::None, [&] {
                    right = this->condition(node.get_rhs());
                });

                std::vector<LocalId> unmatched;
                for (const auto id: right) {
                    const auto name = m_result.locals[id.value].name;
                    if (const auto same = this->find_binding(left, name)) {
                        m_result.locals[id.value].same_as = same;
                    } else {
                        unmatched.push_back(id);
                    }
                }
                for (const auto id: left) {
                    const auto name = m_result.locals[id.value].name;
                    if (!this->find_binding(right, name)) {
                        unmatched.push_back(id);
                    }
                }
                if (!unmatched.empty()) {
                    const auto& local =
                        m_result.locals[unmatched.front().value];
                    this->report(
                        DiagnosticCode::MismatchedAlternatives, "K4",
                        local.span,
                        "`" + std::string(m_context.names.text(local.name)) +
                            "` must be bound on both sides of the `or`");
                }

                // The names of either side stay visible, so that a mismatch
                // does not make the body report them as unknown.
                for (const auto id: right) {
                    if (!m_result.locals[id.value].same_as) left.push_back(id);
                }
                for (const auto id: left) this->show(id);
                return left;
            }

            /// Adds what the pattern binds to `bound` and to the scope.
            void pattern(const ZPattern& node, Bindings& bound) {
                using Name          = ZAST::NamePatternNode<ZOffsetType>;
                const auto* pattern = as<Name>(node);
                if (pattern == nullptr) return;  // A literal.

                using Arguments   = ZAST::PatternArgumentsKind;
                const auto& first = pattern->get_path().front();
                if (pattern->get_path().size() > 1) {
                    this->refer(first, Expected::Type);
                } else if (const auto item = m_context.prelude_cases.find(
                               this->intern(first));
                           item != m_context.prelude_cases.end()) {
                    // The only ones that can be written without their type
                    // (K15).
                    m_result.names[first.get()] = item->second;
                } else if (pattern->get_arguments_kind() != Arguments::None) {
                    m_result.names[first.get()] = Unresolved{};
                    this->report(DiagnosticCode::UnqualifiedCase, "K15",
                                 this->span(*first),
                                 "a case is written with its type, as in "
                                 "`Type::" +
                                     std::string(this->text(first)) + "`");
                } else if (this->text(first) != "_") {
                    this->bind_distinct(first, bound, "P-Bind");
                }

                for (const auto& argument: pattern->get_positional()) {
                    this->pattern(argument, bound);
                }
                for (const auto& field: pattern->get_fields()) {
                    if (field.pattern) {
                        this->pattern(field.pattern, bound);
                    } else {
                        this->bind_distinct(field.name, bound, "P-CtorFields");
                    }
                }
            }

            // ─────────────────────────────────────────────
            // Types
            // ─────────────────────────────────────────────

            void annotations(const std::vector<ZAnnotation>& nodes) {
                for (const auto& node: nodes) this->annotation(node);
            }

            void annotation(const ZAnnotation& node) {
                namespace A  = AST::Annotations;
                namespace ZA = ZAST::Annotations;
                if (const auto* named =
                        as<ZA::NamedAnnotationNode<ZOffsetType>>(node)) {
                    this->refer(named->get_segments().front().name,
                                Expected::Type);
                    for (const auto& segment: named->get_segments()) {
                        this->annotations(segment.arguments);
                    }
                } else if (const auto* pointer =
                               as<A::PointerAnnotation<ZOffsetType>>(node)) {
                    this->annotation(pointer->get_pointee());
                } else if (const auto* array =
                               as<A::ArrayAnnotation<ZOffsetType>>(node)) {
                    this->annotation(array->get_element());
                    this->expression(array->get_num_elements());
                } else if (const auto* chain =
                               as<A::ChainAnnotation<ZOffsetType>>(node)) {
                    this->annotation(chain->get_from());
                    this->annotation(chain->get_to());
                } else if (const auto* structure =
                               as<ZA::StructAnnotationNode<ZOffsetType>>(
                                   node)) {
                    this->fields(structure->get_fields());
                    for (const auto& field: structure->get_fields()) {
                        const auto value = field->get_initializer();
                        if (value && this->is_constant_default(value)) {
                            m_result.constant_defaults.insert(value.get());
                        }
                    }
                } else if (const auto* enumeration =
                               as<ZA::EnumAnnotationNode<ZOffsetType>>(node)) {
                    if (enumeration->get_tag_type()) {
                        this->annotation(enumeration->get_tag_type());
                    }
                    this->fields(enumeration->get_members());
                } else if (const auto* variant =
                               as<ZA::VariantAnnotationNode<ZOffsetType>>(
                                   node)) {
                    if (variant->get_tag_type()) {
                        this->annotation(variant->get_tag_type());
                    }
                    for (const auto& item: variant->get_cases()) {
                        this->fields(item->get_payload());
                        if (item->get_tag())
                            this->default_value(item->get_tag());
                    }
                } else {
                    // `..` names nothing.
                    assert(node->get_annotation_kind() ==
                           AST::AnnotationKind::Vararg);
                }
            }

            /// Struct fields, enum members or the payload of a vari case.
            template<typename Node>
            void fields(const std::vector<std::shared_ptr<Node>>& nodes) {
                for (const auto& node: nodes) {
                    if (node->get_annotation()) {
                        this->annotation(node->get_annotation());
                    }
                    if (node->get_initializer()) {
                        this->default_value(node->get_initializer());
                    }
                }
            }

            void default_value(const ZExpression& node) {
                this->in_scope(Barrier::TypeDeclaration,
                               [&] { this->expression(node); });
            }

           public:
            Resolver(const ParsedFile& file, Context& context) :
                m_file(file), m_context(context) {
            }

            Resolution run() {
                const auto statements = statements_of(m_file);

                // The outer scope holds the module's declarations, which every
                // body sees. The inner one holds the variables of `main.z`.
                this->in_scope(Barrier::None, [&] {
                    this->collect(statements, true);
                    this->in_scope(Barrier::None, [&] {
                        for (const auto& statement: statements) {
                            this->statement(statement);
                        }
                    });
                });

                return std::move(m_result);
            }
        };
    }  // namespace

    Resolution resolve_main(const ParsedFile& file, Context& context) {
        return Resolver(file, context).run();
    }
}  // namespace Z::Mana::Collect
