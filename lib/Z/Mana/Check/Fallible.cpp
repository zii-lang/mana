// The operators on `option` and `result`: `?`, `??` and `!!`.

#include <string>

#include "BodyChecker.hpp"

namespace Z::Mana::Check {
    std::optional<BodyChecker::Fallible> BodyChecker::fallible(
        ExpressionId id, std::string_view operation, std::string_view rule) {
        const auto type = m_body[id].type;
        if (this->is_error(id)) return std::nullopt;
        if (const auto* named = this->named(type)) {
            if (named->declaration == m_context.option) {
                return Fallible{named->arguments[0], std::nullopt};
            }
            if (named->declaration == m_context.result) {
                return Fallible{named->arguments[0], named->arguments[1]};
            }
        }
        if (m_inference.kind_of(type) == VariableKind::Any) {
            this->report_unknown(id);
        } else {
            m_context.report(DiagnosticCode::InvalidOperand, std::string(rule),
                             m_body[id].span,
                             "`" + std::string(operation) +
                                 "` needs an `option` or a `result`, found " +
                                 this->describe(type));
        }
        return std::nullopt;
    }

    ExpressionId BodyChecker::propagate(const Suffix& node, Span span) {
        const auto operand = this->infer(node.get_expr());
        if (this->is_never(m_body[operand].type)) return operand;
        const auto parts = this->fallible(operand, "?", "T-TryOpt");
        if (!parts) return this->add_error(span);

        const std::string rule = parts->error ? "T-TryRes" : "T-TryOpt";
        if (!m_enclosing.result) {
            m_context.report(DiagnosticCode::MisplacedJump, rule, span,
                             "`?` is allowed only in a function");
            return this->add(PropagateExpression{operand}, parts->value, span);
        }
        m_enclosing.returns_a_value = true;

        // The function returns the same kind of type, with the same error.
        // Its value can be of another type.
        const auto value = m_inference.fresh(VariableKind::Any, "T-Func", span);
        const auto needed = this->intern(
            parts->error ? NamedType{m_context.result, {value, *parts->error}}
                         : NamedType{m_context.option, {value}});
        if (!m_inference.unify(needed, *m_enclosing.result)) {
            m_context.report(DiagnosticCode::TypeMismatch, rule, span,
                             "`?` returns the failure of " +
                                 this->describe(m_body[operand].type) +
                                 ", but this function returns " +
                                 this->describe(*m_enclosing.result));
            m_inference.give_up(needed);
            m_inference.give_up(*m_enclosing.result);
        }
        return this->add(PropagateExpression{operand}, parts->value, span);
    }

    ExpressionId BodyChecker::unwrap(const Suffix& node, Span span) {
        const auto operand = this->infer(node.get_expr());
        if (this->is_never(m_body[operand].type)) return operand;
        // That the error enforces `Show` (EC6) is not checked yet.
        const auto parts = this->fallible(operand, "!!", "T-Unwrap");
        if (!parts) return this->add_error(span);
        return this->add(UnwrapExpression{operand}, parts->value, span);
    }

    ExpressionId BodyChecker::coalesce(const Binary& node, Span span) {
        const auto left     = this->infer(node.get_left());
        const bool is_never = this->is_never(m_body[left].type);
        const auto parts =
            is_never ? std::nullopt : this->fallible(left, "??", "T-Coalesce");
        if (!parts) {
            this->infer(node.get_right());
            return is_never ? left : this->add_error(span);
        }
        const auto right =
            this->check(node.get_right(), parts->value, "T-Coalesce");
        return this->add(
            BinaryExpression{BinaryOperator::Coalesce, left, right},
            parts->value, span);
    }
}  // namespace Z::Mana::Check
