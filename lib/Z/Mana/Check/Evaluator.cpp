#include "Evaluator.hpp"

#include <Z/Mana/Types/Inference.hpp>
#include <cassert>
#include <cmath>
#include <limits>
#include <type_traits>
#include <utility>

#include "Literals.hpp"

namespace Z::Mana::Check {
    using namespace Types;
    using Kind = EvaluationError::Kind;

    namespace {
        std::unexpected<EvaluationError> fail(Kind kind, Span where,
                                              std::string message = {}) {
            return std::unexpected(
                EvaluationError{kind, where, std::move(message)});
        }

        // ─────────────────────────────────────────────
        // Integers
        // ─────────────────────────────────────────────

        constexpr auto MAX = std::numeric_limits<std::uint64_t>::max();

        Integer make(std::uint64_t magnitude, bool is_negative) {
            return {magnitude, is_negative && magnitude != 0};
        }

        Integer negated(Integer a) {
            return make(a.magnitude, !a.is_negative);
        }

        /// Nothing when the sum does not fit 64 bits and a sign, which is
        /// also too large for every type.
        std::optional<Integer> add(Integer a, Integer b) {
            if (a.is_negative == b.is_negative) {
                if (a.magnitude > MAX - b.magnitude) return std::nullopt;
                return make(a.magnitude + b.magnitude, a.is_negative);
            }
            if (a.magnitude >= b.magnitude) {
                return make(a.magnitude - b.magnitude, a.is_negative);
            }
            return make(b.magnitude - a.magnitude, b.is_negative);
        }

        std::optional<Integer> multiply(Integer a, Integer b) {
            if (b.magnitude != 0 && a.magnitude > MAX / b.magnitude) {
                return std::nullopt;
            }
            return make(a.magnitude * b.magnitude,
                        a.is_negative != b.is_negative);
        }

        std::uint64_t mask_of(IntKind kind) {
            return MAX >> (64 - bits_of(kind));
        }

        /// The two's-complement bits of a value of the type.
        std::uint64_t to_bits(Integer a, IntKind kind) {
            return (a.is_negative ? ~a.magnitude + 1 : a.magnitude) &
                   mask_of(kind);
        }

        Integer from_bits(std::uint64_t bits, IntKind kind) {
            bits &= mask_of(kind);
            const auto sign = std::uint64_t{1} << (bits_of(kind) - 1);
            if (is_signed(kind) && (bits & sign) != 0) {
                return make((~bits + 1) & mask_of(kind), true);
            }
            return make(bits, false);
        }

        EvaluationResult integer_operation(BinaryOperator op, Integer a,
                                           Integer b, IntKind kind, Span span) {
            const auto in_range =
                [&](std::optional<Integer> result) -> EvaluationResult {
                if (!result || !fits(*result, kind)) {
                    return fail(Kind::Panics, span,
                                "the result does not fit its type");
                }
                return ConstantValue{*result};
            };
            const auto from = [&](std::uint64_t bits) -> EvaluationResult {
                return ConstantValue{from_bits(bits, kind)};
            };

            switch (op) {
                case BinaryOperator::Add:
                    return in_range(add(a, b));
                case BinaryOperator::Sub:
                    return in_range(add(a, negated(b)));
                case BinaryOperator::Mul:
                    return in_range(multiply(a, b));
                case BinaryOperator::Div:
                case BinaryOperator::Mod: {
                    if (b.magnitude == 0) {
                        return fail(Kind::Panics, span, "division by zero");
                    }
                    // The quotient truncates toward zero, and the remainder
                    // has the sign of `a` (EC2).
                    const auto quotient = make(a.magnitude / b.magnitude,
                                               a.is_negative != b.is_negative);
                    if (op == BinaryOperator::Div) return in_range(quotient);
                    return in_range(
                        make(a.magnitude % b.magnitude, a.is_negative));
                }
                case BinaryOperator::And:
                    return from(to_bits(a, kind) & to_bits(b, kind));
                case BinaryOperator::Or:
                    return from(to_bits(a, kind) | to_bits(b, kind));
                case BinaryOperator::Xor:
                    return from(to_bits(a, kind) ^ to_bits(b, kind));
                case BinaryOperator::Shl:
                case BinaryOperator::Shr: {
                    const auto width =
                        static_cast<std::uint64_t>(bits_of(kind));
                    if (b.is_negative || b.magnitude >= width) {
                        return fail(Kind::Panics, span,
                                    "the shift count is not less than the "
                                    "width of the type");
                    }
                    const auto bits = to_bits(a, kind);
                    if (op == BinaryOperator::Shl) {
                        return from(bits << b.magnitude);
                    }
                    auto shifted = bits >> b.magnitude;
                    if (a.is_negative) {
                        // The sign bit fills the free places.
                        shifted |=
                            mask_of(kind) & ~(mask_of(kind) >> b.magnitude);
                    }
                    return from(shifted);
                }
                default:
                    assert(false && "not an integer operation");
                    return fail(Kind::Reported, span);
            }
        }

        bool less(Integer a, Integer b) {
            if (a.is_negative != b.is_negative) return a.is_negative;
            return a.is_negative ? a.magnitude > b.magnitude
                                 : a.magnitude < b.magnitude;
        }

        // ─────────────────────────────────────────────
        // Other operations
        // ─────────────────────────────────────────────

        EvaluationResult float_operation(BinaryOperator op, double a, double b,
                                         FloatKind kind) {
            double result = 0;
            switch (op) {
                case BinaryOperator::Add:
                    result = a + b;
                    break;
                case BinaryOperator::Sub:
                    result = a - b;
                    break;
                case BinaryOperator::Mul:
                    result = a * b;
                    break;
                case BinaryOperator::Div:
                    result = a / b;
                    break;
                case BinaryOperator::Mod:
                    result = std::fmod(a, b);
                    break;
                default:
                    assert(false && "not a float operation");
            }
            // One operation in `double` and then rounding gives the same
            // result as the operation in `float`.
            if (kind == FloatKind::F32) result = static_cast<float>(result);
            return ConstantValue{result};
        }

        bool boolean_operation(BinaryOperator op, bool a, bool b) {
            switch (op) {
                case BinaryOperator::And:
                    return a && b;
                case BinaryOperator::Or:
                    return a || b;
                default:
                    assert(op == BinaryOperator::Xor);
                    return a != b;
            }
        }

        template<typename T>
        bool compare(BinaryOperator op, const T& a, const T& b) {
            const auto before = [](const T& x, const T& y) {
                if constexpr (std::is_same_v<T, Integer>) {
                    return less(x, y);
                } else {
                    return x < y;
                }
            };
            switch (op) {
                case BinaryOperator::Eq:
                    return a == b;
                case BinaryOperator::Neq:
                    return !(a == b);
                case BinaryOperator::Lt:
                    return before(a, b);
                case BinaryOperator::Gt:
                    return before(b, a);
                case BinaryOperator::Lte:
                    // Not `!(b < a)`, which is true for a NaN.
                    return before(a, b) || a == b;
                case BinaryOperator::Gte:
                    return before(b, a) || a == b;
                default:
                    assert(false && "not a comparison");
                    return false;
            }
        }

        /// T-Arith. Anything else on a float is reported by the checker.
        bool rule_allows_float(BinaryOperator op) {
            switch (op) {
                case BinaryOperator::Add:
                case BinaryOperator::Sub:
                case BinaryOperator::Mul:
                case BinaryOperator::Div:
                case BinaryOperator::Mod:
                    return true;
                default:
                    return false;
            }
        }

        /// T-Bit.
        bool rule_allows_bool(BinaryOperator op) {
            return op == BinaryOperator::And || op == BinaryOperator::Or ||
                   op == BinaryOperator::Xor;
        }

        bool is_comparison(BinaryOperator op) {
            switch (op) {
                case BinaryOperator::Eq:
                case BinaryOperator::Neq:
                case BinaryOperator::Lt:
                case BinaryOperator::Gt:
                case BinaryOperator::Lte:
                case BinaryOperator::Gte:
                    return true;
                default:
                    return false;
            }
        }
    }  // namespace

    Evaluator::Evaluator(Scope scope) : m_scope(std::move(scope)) {
    }

    EvaluationResult Evaluator::evaluate(ExpressionId id) {
        const auto& expression = m_scope.body[id];
        const auto  span       = expression.span;
        if (std::holds_alternative<ErrorType>(m_scope.type(expression.type))) {
            // It can have a value of any kind, whatever the code around it
            // expects.
            return fail(Kind::Reported, span);
        }
        return std::visit(
            [&]<typename T>(const T& node) -> EvaluationResult {
                if constexpr (std::is_same_v<T, ErrorExpression>) {
                    return fail(Kind::Reported, span);
                } else if constexpr (std::is_same_v<T, IntegerLiteral>) {
                    const auto* type =
                        std::get_if<IntType>(&m_scope.type(expression.type));
                    if (type == nullptr || !fits(node.value, type->kind)) {
                        return fail(Kind::Reported, span);
                    }
                    return ConstantValue{
                        make(node.value.magnitude, node.value.is_negative)};
                } else if constexpr (std::is_same_v<T, FloatLiteral> ||
                                     std::is_same_v<T, BoolLiteral> ||
                                     std::is_same_v<T, CharLiteral> ||
                                     std::is_same_v<T, StringLiteral>) {
                    return ConstantValue{node.value};
                } else if constexpr (std::is_same_v<T, ArrayLiteral>) {
                    return this->array(node);
                } else if constexpr (std::is_same_v<T, LocalReference>) {
                    return this->local(node.local, span);
                } else if constexpr (std::is_same_v<T, DeclarationReference>) {
                    if (std::holds_alternative<FunctionType>(
                            m_scope.type(expression.type))) {
                        return fail(Kind::NotConstant, span,
                                    "a function is not a constant expression");
                    }
                    const auto* value = m_scope.constant(node.declaration);
                    if (value == nullptr) return fail(Kind::Reported, span);
                    return *value;
                } else if constexpr (std::is_same_v<T, BinaryExpression>) {
                    return this->binary(node, span);
                } else if constexpr (std::is_same_v<T, UnaryExpression>) {
                    return this->unary(node, expression.type, span);
                } else if constexpr (std::is_same_v<T, IndexExpression>) {
                    return this->index(node, span);
                } else if constexpr (std::is_same_v<T, FieldExpression>) {
                    return this->field(node);
                } else if constexpr (std::is_same_v<T, EnumMemberExpression>) {
                    return ConstantValue{EnumValue{node.member}};
                } else if constexpr (std::is_same_v<T, StructExpression>) {
                    return this->structure(node, expression.type, span);
                } else if constexpr (std::is_same_v<T, VariantLiteral>) {
                    return this->variant(node, expression.type, span);
                } else if constexpr (std::is_same_v<T, CallExpression>) {
                    return this->constructor(node, span);
                } else {
                    return fail(Kind::NotConstant, span,
                                "this is not a constant expression");
                }
            },
            expression.node);
    }

    EvaluationResult Evaluator::array(const ArrayLiteral& node) {
        ArrayValue out;
        out.elements.reserve(node.elements.size());
        for (const auto element: node.elements) {
            auto value = this->evaluate(element);
            if (!value) return value;
            out.elements.push_back(std::move(*value));
        }
        return ConstantValue{std::move(out)};
    }

    EvaluationResult Evaluator::field(const FieldExpression& node) {
        auto object = this->evaluate(node.object);
        if (!object) return object;
        return std::get<StructValue>(object->value).fields[node.field];
    }

    std::expected<std::vector<std::optional<ConstantValue>>, EvaluationError>
    Evaluator::fields(std::span<const FieldValue> written, std::size_t count) {
        std::vector<std::optional<ConstantValue>> out(count);
        for (const auto& field: written) {
            auto value = this->evaluate(field.value);
            if (!value) return std::unexpected(value.error());
            out[field.field] = std::move(*value);
        }
        return out;
    }

    EvaluationResult Evaluator::structure(const StructExpression& node,
                                          TypeId type, Span span) {
        const auto  id = std::get<NamedType>(m_scope.type(type)).declaration;
        const auto* definition = m_scope.definition(id);
        if (definition == nullptr) return fail(Kind::Reported, span);
        const auto& fields = std::get<StructDefinition>(*definition).fields;
        auto        values = this->fields(node.fields, fields.size());
        if (!values) return std::unexpected(values.error());

        StructValue out;
        for (std::uint32_t i = 0; i < fields.size(); ++i) {
            auto& value = (*values)[i];
            if (!value) {
                if (!fields[i].has_default) return fail(Kind::Reported, span);
                auto computed = m_scope.default_value(id, i);
                if (!computed) return computed;
                value = std::move(*computed);
            }
            out.fields.push_back(std::move(*value));
        }
        return ConstantValue{std::move(out)};
    }

    EvaluationResult Evaluator::variant(const VariantLiteral& node, TypeId type,
                                        Span span) {
        const auto  id = std::get<NamedType>(m_scope.type(type)).declaration;
        const auto* definition = m_scope.definition(id);
        if (definition == nullptr) return fail(Kind::Reported, span);
        const auto& item =
            std::get<VariantDefinition>(*definition).cases[node.item];
        auto values = this->fields(node.fields, item.payload.size());
        if (!values) return std::unexpected(values.error());

        VariantValue out{node.item, {}};
        for (auto& value: *values) {
            if (!value) return fail(Kind::Reported, span);
            out.payload.push_back(std::move(*value));
        }
        return ConstantValue{std::move(out)};
    }

    EvaluationResult Evaluator::constructor(const CallExpression& node,
                                            Span                  span) {
        const auto* target = std::get_if<ConstructorReference>(
            &m_scope.body[node.function].node);
        if (target == nullptr) {
            return fail(Kind::NotConstant, span,
                        "a function call is not a constant expression");
        }
        const auto id =
            std::get<NamedType>(m_scope.type(target->type)).declaration;
        const auto* definition = m_scope.definition(id);
        if (definition == nullptr) return fail(Kind::Reported, span);
        const auto& item =
            std::get<VariantDefinition>(*definition).cases[target->item];
        if (node.arguments.size() != item.payload.size()) {
            return fail(Kind::NotConstant, span,
                        "a function is not a constant expression");
        }
        VariantValue out{target->item, {}};
        for (const auto argument: node.arguments) {
            auto value = this->evaluate(argument);
            if (!value) return value;
            out.payload.push_back(std::move(*value));
        }
        return ConstantValue{std::move(out)};
    }

    EvaluationResult Evaluator::local(LocalId id, Span span) {
        if (const auto known = m_locals.find(id); known != m_locals.end()) {
            return known->second;
        }
        const auto initializer = m_scope.initializer(id);
        if (!initializer) {
            return fail(Kind::NotConstant, span,
                        "this is a variable, not a constant");
        }
        auto result = this->evaluate(*initializer);
        m_locals.emplace(id, result);
        return result;
    }

    EvaluationResult Evaluator::binary(const BinaryExpression& node,
                                       Span                    span) {
        const auto left = this->evaluate(node.left);
        if (!left) return left;
        const auto right = this->evaluate(node.right);

        if (node.operation == BinaryOperator::Land ||
            node.operation == BinaryOperator::Lor) {
            const bool value = std::get<bool>(left->value);
            if (value == (node.operation == BinaryOperator::Lor)) {
                // The right side does not run, so it may panic. It still has
                // to be a constant expression.
                if (!right && right.error().kind != Kind::Panics) return right;
                return ConstantValue{value};
            }
            return right;
        }
        if (!right) return right;

        const auto op = node.operation;
        return std::visit(
            [&]<typename T>(const T& a) -> EvaluationResult {
                const auto& b = std::get<T>(right->value);
                if constexpr (std::is_same_v<T, char>) {
                    // By the order of the byte.
                    return ConstantValue{
                        compare(op, static_cast<unsigned char>(a),
                                static_cast<unsigned char>(b))};
                } else if constexpr (std::is_same_v<T, EnumValue>) {
                    if (op == BinaryOperator::Eq) return ConstantValue{a == b};
                    if (op == BinaryOperator::Neq) return ConstantValue{a != b};
                } else if constexpr (std::is_same_v<T, Integer> ||
                                     std::is_same_v<T, double> ||
                                     std::is_same_v<T, bool>) {
                    if (is_comparison(op)) {
                        return ConstantValue{compare(op, a, b)};
                    }
                    const auto& type =
                        m_scope.type(m_scope.body[node.left].type);
                    if constexpr (std::is_same_v<T, Integer>) {
                        return integer_operation(
                            op, a, b, std::get<IntType>(type).kind, span);
                    } else if constexpr (std::is_same_v<T, double>) {
                        if (rule_allows_float(op)) {
                            return float_operation(
                                op, a, b, std::get<FloatType>(type).kind);
                        }
                    } else if (rule_allows_bool(op)) {
                        return ConstantValue{boolean_operation(op, a, b)};
                    }
                }
                // No such operator on this type, which is reported.
                return fail(Kind::Reported, span);
            },
            left->value);
    }

    EvaluationResult Evaluator::unary(const UnaryExpression& node, TypeId type,
                                      Span span) {
        const auto operand = this->evaluate(node.operand);
        if (!operand) return operand;

        if (const auto* value = std::get_if<bool>(&operand->value)) {
            if (node.operation != UnaryOperator::Not) {
                return fail(Kind::Reported, span);
            }
            return ConstantValue{!*value};
        }
        if (const auto* value = std::get_if<double>(&operand->value)) {
            if (node.operation != UnaryOperator::Negate) {
                return fail(Kind::Reported, span);
            }
            return ConstantValue{-*value};
        }
        const auto* value = std::get_if<Integer>(&operand->value);
        if (value == nullptr || node.operation == UnaryOperator::Not) {
            return fail(Kind::Reported, span);
        }
        const auto kind = std::get<IntType>(m_scope.type(type)).kind;
        if (node.operation == UnaryOperator::BitNot) {
            return ConstantValue{from_bits(~to_bits(*value, kind), kind)};
        }
        if (!is_signed(kind)) return fail(Kind::Reported, span);  // T-Neg
        if (!fits(negated(*value), kind)) {
            return fail(Kind::Panics, span, "the result does not fit its type");
        }
        return ConstantValue{negated(*value)};
    }

    EvaluationResult Evaluator::index(const IndexExpression& node, Span span) {
        const auto array = this->evaluate(node.array);
        if (!array) return array;
        const auto index = this->evaluate(node.index);
        if (!index) return index;

        const auto& elements = std::get<ArrayValue>(array->value).elements;
        const auto  position = std::get<Integer>(index->value).magnitude;
        if (position >= elements.size()) {
            return fail(Kind::Panics, span,
                        "the index " + std::to_string(position) +
                            " is outside the array, which has " +
                            std::to_string(elements.size()) + " elements");
        }
        return elements[position];
    }
}  // namespace Z::Mana::Check
