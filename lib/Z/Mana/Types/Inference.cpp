#include <Z/Mana/Types/Inference.hpp>
#include <algorithm>
#include <cassert>
#include <type_traits>
#include <utility>

namespace Z::Mana::Types {
    bool is_signed(IntKind kind) noexcept {
        switch (kind) {
            case IntKind::I8:
            case IntKind::I16:
            case IntKind::I32:
            case IntKind::I64:
            case IntKind::Isize:
                return true;
            default:
                return false;
        }
    }

    namespace {
        bool accepts(VariableKind kind, const Type& type) {
            const auto* integer = std::get_if<IntType>(&type);
            switch (kind) {
                case VariableKind::Any:
                    return true;
                case VariableKind::Integer:
                    return integer != nullptr;
                case VariableKind::SignedInteger:
                    return integer != nullptr && is_signed(integer->kind);
                case VariableKind::Float:
                    return std::holds_alternative<FloatType>(type);
            }
            return false;
        }

        /// The kind that satisfies both, if there is one.
        std::optional<VariableKind> meet(VariableKind a, VariableKind b) {
            if (a == b || b == VariableKind::Any) return a;
            if (a == VariableKind::Any) return b;
            if (a == VariableKind::Float || b == VariableKind::Float) {
                return std::nullopt;
            }
            return VariableKind::SignedInteger;
        }
    }  // namespace

    Inference::Inference(TypeTable& types) : m_types(types) {
    }

    TypeId Inference::fresh(VariableKind kind, std::string rule, Span origin) {
        const auto id = static_cast<std::uint32_t>(m_variables.size());
        m_variables.push_back({kind, std::nullopt, std::move(rule), origin});
        return m_types.intern(InferenceType{id});
    }

    TypeId Inference::resolve(TypeId type) const {
        while (const auto* unknown =
                   std::get_if<InferenceType>(&m_types.get(type))) {
            const auto& solution = m_variables[unknown->variable].solution;
            if (!solution) break;
            type = *solution;
        }
        return type;
    }

    TypeId Inference::resolve_all(TypeId id) const {
        id = this->resolve(id);
        return std::visit(
            [this, id]<typename T>(const T& type) -> TypeId {
                if constexpr (std::is_same_v<T, PointerType>) {
                    return m_types.intern(PointerType{
                        this->resolve_all(type.pointee), type.mutability});
                } else if constexpr (std::is_same_v<T, ArrayType>) {
                    return m_types.intern(
                        ArrayType{this->resolve_all(type.element), type.size});
                } else if constexpr (std::is_same_v<T, FunctionType>) {
                    return m_types.intern(
                        FunctionType{this->resolve_all(type.parameter),
                                     this->resolve_all(type.result)});
                } else if constexpr (std::is_same_v<T, NamedType>) {
                    auto named = type;
                    for (auto& argument: named.arguments) {
                        argument = this->resolve_all(argument);
                    }
                    return m_types.intern(std::move(named));
                } else {
                    return id;
                }
            },
            m_types.get(id));
    }

    std::optional<VariableKind> Inference::kind_of(TypeId type) const {
        const auto* unknown =
            std::get_if<InferenceType>(&m_types.get(this->resolve(type)));
        if (unknown == nullptr) return std::nullopt;
        return m_variables[unknown->variable].kind;
    }

    bool Inference::occurs(std::uint32_t variable, TypeId id) const {
        return std::visit(
            [this, variable]<typename T>(const T& type) {
                if constexpr (std::is_same_v<T, InferenceType>) {
                    return type.variable == variable;
                } else if constexpr (std::is_same_v<T, PointerType>) {
                    return this->occurs(variable, type.pointee);
                } else if constexpr (std::is_same_v<T, ArrayType>) {
                    return this->occurs(variable, type.element);
                } else if constexpr (std::is_same_v<T, FunctionType>) {
                    return this->occurs(variable, type.parameter) ||
                           this->occurs(variable, type.result);
                } else if constexpr (std::is_same_v<T, NamedType>) {
                    return std::ranges::any_of(
                        type.arguments, [&](TypeId argument) {
                            return this->occurs(variable, argument);
                        });
                } else {
                    return false;
                }
            },
            m_types.get(this->resolve(id)));
    }

    bool Inference::solve(std::uint32_t variable, TypeId type) {
        if (!accepts(m_variables[variable].kind, m_types.get(type)) ||
            this->occurs(variable, type)) {
            return false;
        }
        m_variables[variable].solution = type;
        return true;
    }

    bool Inference::unify(TypeId a, TypeId b) {
        a = this->resolve(a);
        b = this->resolve(b);
        if (a == b) return true;

        const auto& left      = m_types.get(a);
        const auto& right     = m_types.get(b);
        const auto* a_unknown = std::get_if<InferenceType>(&left);
        const auto* b_unknown = std::get_if<InferenceType>(&right);

        const bool a_error = std::holds_alternative<ErrorType>(left);
        const bool b_error = std::holds_alternative<ErrorType>(right);
        if (a_error || b_error) {
            // The variable depends on a mistake that has a diagnostic, so it
            // must not be reported as unknown.
            if (a_unknown) m_variables[a_unknown->variable].solution = b;
            if (b_unknown) m_variables[b_unknown->variable].solution = a;
            this->give_up(a);
            this->give_up(b);
            return true;
        }

        if (a_unknown && b_unknown) {
            const auto kind = meet(m_variables[a_unknown->variable].kind,
                                   m_variables[b_unknown->variable].kind);
            if (!kind) return false;
            // The older one stays, so that a report names the first cause.
            const bool a_first = a_unknown->variable < b_unknown->variable;
            const auto kept =
                a_first ? a_unknown->variable : b_unknown->variable;
            const auto other =
                a_first ? b_unknown->variable : a_unknown->variable;
            m_variables[kept].kind      = *kind;
            m_variables[other].solution = a_first ? a : b;
            return true;
        }
        if (a_unknown) return this->solve(a_unknown->variable, b);
        if (b_unknown) return this->solve(b_unknown->variable, a);

        if (left.index() != right.index()) return false;
        return std::visit(
            [this, &right]<typename T>(const T& x) {
                const auto& y = std::get<T>(right);
                if constexpr (std::is_same_v<T, PointerType>) {
                    return x.mutability == y.mutability &&
                           this->unify(x.pointee, y.pointee);
                } else if constexpr (std::is_same_v<T, ArrayType>) {
                    return x.size == y.size &&
                           this->unify(x.element, y.element);
                } else if constexpr (std::is_same_v<T, FunctionType>) {
                    return this->unify(x.parameter, y.parameter) &&
                           this->unify(x.result, y.result);
                } else if constexpr (std::is_same_v<T, NamedType>) {
                    return x.declaration == y.declaration &&
                           std::ranges::equal(x.arguments, y.arguments,
                                              [this](TypeId one, TypeId two) {
                                                  return this->unify(one, two);
                                              });
                } else {
                    return false;  // Equal ones have the same id.
                }
            },
            left);
    }

    void Inference::give_up(TypeId id) {
        std::visit(
            [this]<typename T>(const T& type) {
                if constexpr (std::is_same_v<T, InferenceType>) {
                    auto& variable = m_variables[type.variable];
                    if (variable.kind == VariableKind::Any) {
                        variable.solution = m_types.intern(ErrorType{});
                    }
                } else if constexpr (std::is_same_v<T, PointerType>) {
                    this->give_up(type.pointee);
                } else if constexpr (std::is_same_v<T, ArrayType>) {
                    this->give_up(type.element);
                } else if constexpr (std::is_same_v<T, FunctionType>) {
                    this->give_up(type.parameter);
                    this->give_up(type.result);
                } else if constexpr (std::is_same_v<T, NamedType>) {
                    for (const auto argument: type.arguments) {
                        this->give_up(argument);
                    }
                }
            },
            m_types.get(this->resolve(id)));
    }

    std::vector<Inference::Variable> Inference::finish() {
        std::vector<Variable> unknown;
        for (auto& variable: m_variables) {
            if (variable.solution) continue;
            switch (variable.kind) {
                case VariableKind::Integer:
                    variable.solution = m_types.intern(IntType{IntKind::U32});
                    break;
                case VariableKind::SignedInteger:
                    variable.solution = m_types.intern(IntType{IntKind::I32});
                    break;
                case VariableKind::Float:
                    variable.solution =
                        m_types.intern(FloatType{FloatKind::F64});
                    break;
                case VariableKind::Any:
                    unknown.push_back(variable);
                    variable.solution = m_types.intern(ErrorType{});
                    break;
            }
        }
        return unknown;
    }

    void Inference::clear() {
        m_variables.clear();
    }
}  // namespace Z::Mana::Types
