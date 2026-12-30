// Type parameters: the arguments that fill them, and what an argument may be.

#include <Z/Mana/Types/Substitution.hpp>
#include <algorithm>
#include <cassert>
#include <string>
#include <type_traits>
#include <unordered_set>
#include <utility>

#include "BodyChecker.hpp"
#include "ModuleChecker.hpp"

namespace Z::Mana::Check {
    // ─────────────────────────────────────────────
    // Names of types and their arguments
    // ─────────────────────────────────────────────

    std::optional<ModuleChecker::TypeName> ModuleChecker::type_named(
        const ZAtomic& name, BodyChecker& body) {
        const auto entity = this->entity(name);
        if (const auto* type = std::get_if<TypeId>(&entity)) {
            const auto* named =
                std::get_if<NamedType>(&m_context.types.get(*type));
            if (named == nullptr) return TypeName{*type, {}};
            const auto& declaration =
                m_context.declarations[named->declaration.value];
            return TypeName{*type, declaration.own_parameters()};
        }
        const auto* id = std::get_if<DeclId>(&entity);
        if (id == nullptr ||
            m_context.declarations[id->value].kind != Collect::DeclKind::Type) {
            return std::nullopt;
        }
        const auto type = this->type_of(*id, body);
        if (type == this->error()) return std::nullopt;
        return TypeName{type,
                        m_context.declarations[id->value].own_parameters()};
    }

    const Collect::TypeParameter& ModuleChecker::type_parameter(
        TypeId type) const {
        return m_context.type_parameters
            [std::get<ParameterType>(m_context.types.get(type)).parameter];
    }

    std::span<const TypeId> ModuleChecker::type_parameters(
        const Function& node) const {
        const auto found = m_names.type_parameters.find(&node);
        if (found == m_names.type_parameters.end()) return {};
        return found->second;
    }

    std::optional<TypeId> ModuleChecker::default_argument(TypeId parameter,
                                                          BodyChecker& body) {
        const auto* syntax = this->type_parameter(parameter).syntax;
        if (syntax == nullptr || !syntax->get_default()) return std::nullopt;

        const auto [entry, inserted] =
            m_default_arguments.try_emplace(parameter, std::optional<TypeId>{});
        if (!inserted) {
            if (!entry->second) {
                m_context.report(DiagnosticCode::CyclicDefinition, "WF-Named",
                                 this->span(*syntax->get_default()),
                                 "this default depends on itself");
                entry->second = this->error();
            }
            return entry->second;
        }
        const auto type   = this->type_or_opaque(syntax->get_default(), body);
        auto&      result = m_default_arguments.at(parameter);
        if (!result) result = type;
        return result;
    }

    void ModuleChecker::check_default_arguments(
        std::span<const TypeId> parameters, BodyChecker& body) {
        for (const auto parameter: parameters) {
            this->default_argument(parameter, body);
        }
    }

    std::optional<std::vector<TypeId>> ModuleChecker::type_arguments(
        std::span<const TypeId>      parameters,
        std::span<const ZAnnotation> written, const ArgumentList& list,
        BodyChecker& body) {
        std::vector<TypeId> out;
        for (const auto& argument: written) {
            out.push_back(this->type_or_opaque(argument, body));
        }

        const auto has_default = [this](TypeId parameter) {
            const auto* syntax = this->type_parameter(parameter).syntax;
            return syntax != nullptr && syntax->get_default() != nullptr;
        };
        const auto required =
            parameters.size() - static_cast<std::size_t>(std::ranges::count_if(
                                    parameters, has_default));
        if (out.size() < required || out.size() > parameters.size()) {
            const auto quoted = "`" + std::string(list.name) + "`";
            m_context.report(
                DiagnosticCode::WrongTypeArguments, std::string(list.rule),
                list.where,
                parameters.empty()
                    ? quoted + " has no type parameters"
                    : quoted + " takes " +
                          (required < parameters.size()
                               ? std::to_string(required) + " to "
                               : "") +
                          std::to_string(parameters.size()) +
                          (parameters.size() == 1 ? " type argument"
                                                  : " type arguments") +
                          ", found " + std::to_string(out.size()));
            return std::nullopt;
        }
        for (auto i = out.size(); i < parameters.size(); ++i) {
            // A missing default before this one was reported.
            out.push_back(this->default_argument(parameters[i], body)
                              .value_or(this->error()));
        }
        return out;
    }

    TypeId ModuleChecker::apply(const TypeName&         name,
                                std::span<const TypeId> arguments, Span where) {
        const auto type =
            substitute(m_context.types, name.type, name.parameters, arguments);
        if (!arguments.empty()) m_written_types.emplace_back(type, where);
        return type;
    }

    TypeId ModuleChecker::part_of(const NamedType& owner, TypeId part) {
        return substitute(
            m_context.types, part,
            m_context.declarations[owner.declaration.value].type_parameters,
            owner.arguments);
    }

    // ─────────────────────────────────────────────
    // What an argument may be
    // ─────────────────────────────────────────────

    bool ModuleChecker::depends_on(TypeId id, TypeId parameter, Demand demand,
                                   std::unordered_set<TypeId>& visited) {
        return std::visit(
            [&]<typename T>(const T& type) {
                const auto depends = [&](TypeId part) {
                    return this->depends_on(part, parameter, demand, visited);
                };
                if constexpr (std::is_same_v<T, ParameterType>) {
                    return id == parameter;
                } else if constexpr (std::is_same_v<T, PointerType>) {
                    // `*T` is fine for any T. `*box<T>` needs a `box<T>` that
                    // is well formed.
                    return demand == Demand::NotOpaque &&
                           type.pointee != parameter && depends(type.pointee);
                } else if constexpr (std::is_same_v<T, ArrayType>) {
                    return depends(type.element);
                } else if constexpr (std::is_same_v<T, FunctionType>) {
                    return demand == Demand::NotOpaque &&
                           (depends(type.parameter) || depends(type.result));
                } else if constexpr (std::is_same_v<T, NamedType>) {
                    const auto& parameters =
                        m_context.declarations[type.declaration.value]
                            .type_parameters;
                    for (std::size_t i = 0; i < type.arguments.size(); ++i) {
                        const auto argument  = type.arguments[i];
                        const auto passes_on = [&] {
                            return this->find_demand(type.declaration,
                                                     parameters[i], demand,
                                                     visited);
                        };
                        const bool found =
                            demand == Demand::NotOpaque && argument != parameter
                                ? depends(argument)
                                : depends(argument) && passes_on();
                        if (found) return true;
                    }
                    return false;
                } else {
                    return false;
                }
            },
            m_context.types.get(id));
    }

    bool ModuleChecker::find_demand(DeclId type, TypeId parameter,
                                    Demand                      demand,
                                    std::unordered_set<TypeId>& visited) {
        auto& known = m_demands[static_cast<std::size_t>(demand)];
        if (const auto found = known.find(parameter); found != known.end()) {
            return found->second;
        }
        if (!visited.insert(parameter).second) return false;
        const auto found = m_context.definitions.find(type);
        if (found == m_context.definitions.end()) return false;

        const auto has = [&](std::span<const Field> fields) {
            return std::ranges::any_of(fields, [&](const Field& field) {
                return this->depends_on(field.type, parameter, demand, visited);
            });
        };
        bool result = false;
        if (const auto* structure =
                std::get_if<StructDefinition>(&found->second)) {
            result = has(structure->fields);
        } else if (const auto* variant =
                       std::get_if<VariantDefinition>(&found->second)) {
            result = std::ranges::any_of(
                variant->cases,
                [&](const VariantCase& item) { return has(item.payload); });
        }
        if (result) known.emplace(parameter, true);
        return result;
    }

    bool ModuleChecker::has_demand(DeclId type, TypeId parameter,
                                   Demand demand) {
        auto& known = m_demands[static_cast<std::size_t>(demand)];
        std::unordered_set<TypeId> visited;
        // Types can use each other. A round takes "no" for each parameter that
        // it has already visited, which is final once a round finds nothing
        // new.
        while (true) {
            const auto before = known.size();
            visited.clear();
            if (this->find_demand(type, parameter, demand, visited)) {
                return true;
            }
            if (known.size() == before) break;
        }
        // It can still change while definitions are missing.
        if (m_defining.empty()) {
            for (const auto id: visited) known.emplace(id, false);
        }
        return false;
    }

    bool ModuleChecker::stores_opaque(TypeId id) {
        const auto* named = std::get_if<NamedType>(&m_context.types.get(id));
        if (named == nullptr) return false;
        const auto& parameters =
            m_context.declarations[named->declaration.value].type_parameters;
        for (std::size_t i = 0; i < named->arguments.size(); ++i) {
            if (this->is_opaque(named->arguments[i]) &&
                this->has_demand(named->declaration, parameters[i],
                                 Demand::NotOpaque)) {
                return true;
            }
        }
        return false;
    }

    void ModuleChecker::report_stored_opaque(TypeId type, Span where) {
        m_reported_types.insert(type);
        m_context.report(DiagnosticCode::OpaqueValue, "WF-Opaque", where,
                         "`" + m_context.describe(type) +
                             "` would store a value of an opaque type, whose "
                             "size is not known: use a pointer to it");
    }

    void ModuleChecker::check_written_types() {
        if (!m_defining.empty()) return;
        for (const auto& [type, where]: std::exchange(m_written_types, {})) {
            if (this->stores_opaque(type)) {
                this->report_stored_opaque(type, where);
            }
        }
    }

    void ModuleChecker::check_inferred_type(TypeId type, Span where) {
        if (!this->stores_opaque(type) || m_reported_types.contains(type)) {
            return;
        }
        // The parts of an expression come before it, and one of them can be
        // the reason.
        const bool has_reported_part =
            m_opaque_part && m_opaque_part->range.begin >= where.range.begin &&
            m_opaque_part->range.end <= where.range.end;
        if (!has_reported_part) this->report_stored_opaque(type, where);
        m_opaque_part = where;
    }

    // ─────────────────────────────────────────────
    // Instantiation
    // ─────────────────────────────────────────────

    std::vector<TypeId> BodyChecker::fresh_arguments(
        std::span<const TypeId> parameters, Span span) {
        std::vector<TypeId> out;
        for (const auto parameter: parameters) {
            out.push_back(
                m_module.type_parameter(parameter).is_error
                    ? m_module.error()
                    : m_inference.fresh(VariableKind::Any, "T-Inst", span));
        }
        return out;
    }

    TypeId BodyChecker::fresh_type(const ModuleChecker::TypeName& name,
                                   Span                           span) {
        return substitute(m_context.types, name.type, name.parameters,
                          this->fresh_arguments(name.parameters, span));
    }

    TypeId BodyChecker::instantiate(TypeId                  scheme,
                                    std::span<const TypeId> parameters,
                                    std::span<const TypeId> arguments,
                                    Span                    span) {
        scheme = m_inference.resolve_all(scheme);
        std::vector<TypeId> from(parameters.begin(), parameters.end());
        std::vector<TypeId> to(arguments.begin(), arguments.end());

        // A part that is not known yet can still turn out to contain a type
        // parameter. Each use gets its own copy, which is compared later.
        std::vector<TypeId> leaves;
        collect_leaves(m_context.types, scheme, leaves);
        for (const auto leaf: leaves) {
            const auto kind = m_inference.kind_of(leaf);
            if (!kind) continue;
            const auto copy = m_inference.fresh(*kind, "T-Inst", span);
            m_copies.push_back({leaf,
                                copy,
                                {parameters.begin(), parameters.end()},
                                {arguments.begin(), arguments.end()},
                                span});
            from.push_back(leaf);
            to.push_back(copy);
        }
        return substitute(m_context.types, scheme, from, to);
    }

    bool BodyChecker::finish_copies(Inference&                    inference,
                                    std::span<BodyChecker* const> bodies,
                                    bool                          is_last) {
        const auto is_known = [&](BodyChecker& body, TypeId type) {
            std::vector<TypeId> leaves;
            collect_leaves(body.m_context.types, type, leaves);
            return std::ranges::none_of(leaves, [&](TypeId leaf) {
                return inference.kind_of(leaf).has_value();
            });
        };
        bool has_changed = false;
        for (auto* body: bodies) {
            std::vector<Copy> later;
            for (auto& copy: std::exchange(body->m_copies, {})) {
                const auto original = inference.resolve_all(copy.original);
                if (!is_last && !is_known(*body, original)) {
                    later.push_back(std::move(copy));
                    continue;
                }
                has_changed = true;
                const auto expected =
                    substitute(body->m_context.types, original, copy.parameters,
                               copy.arguments);
                if (inference.unify(copy.type, expected)) {
                    // Another original can still decide an unknown part.
                    if (is_last) later.push_back(std::move(copy));
                    continue;
                }
                body->report_mismatch(copy.type, expected, "T-Inst", copy.span);
                inference.give_up(copy.type);
                inference.give_up(expected);
            }
            body->m_copies = std::move(later);
        }
        return has_changed;
    }

    std::optional<std::vector<TypeId>> BodyChecker::arguments_of(
        std::span<const TypeId> parameters, const Turbofish* turbofish,
        Span span) {
        if (turbofish == nullptr) {
            return this->fresh_arguments(parameters, span);
        }
        return m_module.type_arguments(
            parameters, turbofish->get_arguments(),
            {m_module.text(*turbofish->get_base()), "T-Turbofish",
             m_module.span(*turbofish)},
            *this);
    }

    ExpressionId BodyChecker::function_name(DeclId           id,
                                            const Turbofish* turbofish,
                                            Span             span) {
        const auto type = m_module.type_of_function(id, m_inference);
        if (!type) {
            // Only the constants in type declarations are checked before the
            // functions.
            m_context.report(DiagnosticCode::NotConstant, "K28", span,
                             "a function cannot be used in a constant "
                             "expression");
            return this->add_error(span);
        }
        const auto* let =
            dynamic_cast<const Let*>(m_context.declarations[id.value].syntax);
        const auto parameters =
            m_module.type_parameters(*as<Function>(let->get_initializer()));
        if (parameters.empty()) {
            if (turbofish != nullptr) {
                this->arguments_of(parameters, turbofish, span);
                return this->add_error(span);
            }
            return this->add(
                DeclarationReference{id, {}}, *type, span,
                let->is_const() ? Mutability::Const : Mutability::Mut);
        }

        if (m_function == id) {
            // In its own body it has one type (T-LetRec).
            std::vector<TypeId> own(parameters.begin(), parameters.end());
            if (turbofish != nullptr) {
                const auto written =
                    this->arguments_of(parameters, turbofish, span);
                if (!written) return this->add_error(span);
                if (*written != own) {
                    m_context.report(
                        DiagnosticCode::WrongTypeArguments, "T-LetRec",
                        m_module.span(*turbofish),
                        "a generic function can use itself only with its own "
                        "type parameters");
                    return this->add_error(span);
                }
            }
            return this->add(DeclarationReference{id, std::move(own)}, *type,
                             span, Mutability::Const);
        }

        auto arguments = this->arguments_of(parameters, turbofish, span);
        if (!arguments) return this->add_error(span);
        const auto instance =
            this->instantiate(*type, parameters, *arguments, span);
        // A generic function is no place (P-Var).
        return this->add(DeclarationReference{id, std::move(*arguments)},
                         instance, span);
    }

    bool BodyChecker::expect(TypeId type, Expected expected, Span span) {
        std::vector<TypeId> leaves;
        collect_leaves(m_context.types, m_inference.resolve_all(type), leaves);
        const bool has_unknown = std::ranges::any_of(leaves, [&](TypeId leaf) {
            return m_inference.kind_of(leaf).has_value();
        });
        if (!has_unknown || this->is_never(expected.type) ||
            std::holds_alternative<ErrorType>(this->get(expected.type))) {
            return true;
        }

        const auto* to = this->pointer(expected.type);
        const bool  to_const =
            to != nullptr && to->mutability == Mutability::Const;
        // It can still become a `*T`, which converts.
        if (to_const && m_inference.kind_of(type)) return true;
        const auto* from = this->pointer(type);
        const bool  converts =
            to_const && from != nullptr && from->mutability == Mutability::Mut;
        if (converts ? m_inference.unify(from->pointee, to->pointee)
                     : m_inference.unify(type, expected.type)) {
            return true;
        }
        this->report_mismatch(type, expected.type, expected.rule, span);
        m_inference.give_up(type);
        m_inference.give_up(expected.type);
        return false;
    }

    ExpressionId BodyChecker::misplaced_generic(const Function& node) {
        // Reported when names were resolved (K3).
        this->function(node, this->signature(node, std::nullopt));
        return this->add_error(m_module.span(node));
    }
}  // namespace Z::Mana::Check
