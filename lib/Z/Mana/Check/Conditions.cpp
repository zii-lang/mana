#include <cassert>
#include <utility>

#include "BodyChecker.hpp"

namespace Z::Mana::Check {
    namespace {
        BinaryOperator operator_of(AST::BooleanOperator op) {
            switch (op) {
                case AST::BooleanOperator::Eq:
                    return BinaryOperator::Eq;
                case AST::BooleanOperator::Neq:
                    return BinaryOperator::Neq;
                case AST::BooleanOperator::Lt:
                    return BinaryOperator::Lt;
                case AST::BooleanOperator::Gt:
                    return BinaryOperator::Gt;
                case AST::BooleanOperator::Lte:
                    return BinaryOperator::Lte;
                case AST::BooleanOperator::Gte:
                    return BinaryOperator::Gte;
            }
            assert(false && "unknown comparison");
            return BinaryOperator::Eq;
        }

        bool is_literal_true(const ZExpression& node) {
            const auto* primary = as<Primary>(node);
            if (primary == nullptr) return false;
            const auto  value   = primary->get_value();
            const auto* literal = as<Literal>(value);
            return literal != nullptr && literal->get_bool();
        }

        /// One clause, with the literal `true` as its condition, and no
        /// `else`. This is a question of form only (V11).
        bool repeats_forever(const Conditional& node) {
            if (node.get_else()) return false;
            if (const auto& form = node.get_short_form()) {
                return !form->pattern && is_literal_true(form->value);
            }
            if (node.get_whens().size() != 1) return false;
            const auto  condition = node.get_whens().front()->get_condition();
            const auto* value =
                as<ZAST::ExpressionConditionNode<ZOffsetType>>(condition);
            return value != nullptr && is_literal_true(value->get_expression());
        }
    }  // namespace

    ConditionId BodyChecker::add_condition(decltype(Condition::node) node,
                                           Span                      span) {
        m_body.conditions.push_back({std::move(node), span});
        return {static_cast<std::uint32_t>(m_body.conditions.size() - 1)};
    }

    StatementId BodyChecker::clause_body(const ZStatement&       node,
                                         std::optional<Expected> expected) {
        if (as<Stmt::BlockStatement<ZOffsetType>>(node) != nullptr) {
            return *this->statement(node, expected);
        }
        return this->block(std::span(&node, 1), m_module.span(*node), expected);
    }

    ExpressionId BodyChecker::conditional(const Conditional& node, Span span,
                                          std::optional<Expected> expected) {
        const bool is_loop =
            node.condition_kind() == ZExpr::ConditionalExpressionKind::Loop;
        const auto label = std::exchange(m_loop_label, std::nullopt);

        ConditionalExpression   out;
        std::vector<ZStatement> bodies;
        bool                    has_independent = false;

        // Every condition comes before the bodies, because the conditions
        // decide whether the bodies have to agree on a type.
        if (const auto& form = node.get_short_form()) {
            std::optional<ConditionId> condition;
            if (form->pattern) {
                const auto subject = this->infer(form->value);
                condition          = this->match(subject, form->pattern,
                                                 m_module.span(*form->pattern));
            } else {
                const auto value = this->check(
                    form->value, this->intern(BoolType{}), "C-Expr");
                condition = this->add_condition(ValueCondition{value},
                                                m_module.span(*form->value));
            }
            out.clauses.push_back({*condition, false, {}});
            bodies.push_back(form->body);
        }
        if (const auto headers = node.get_headers()) {
            for (const auto& header: headers->get_headers()) {
                out.headers.push_back(this->infer(header));
            }
        }
        for (const auto& when: node.get_whens()) {
            // Each clause starts from the whole list.
            std::size_t next = 0;
            const auto  condition =
                this->condition(when->get_condition(), out.headers, next);
            out.clauses.push_back({condition, when->is_independent(), {}});
            bodies.push_back(when->get_result());
            has_independent = has_independent || when->is_independent();
        }

        // V5 and K16. Without a value, the bodies can have any type.
        const bool can_have_value = !is_loop && !has_independent;
        const auto covered =
            can_have_value && node.get_else() == nullptr
                ? this->coverage(node, out.clauses, out.headers.size())
                : Coverage::Partial;
        const bool has_value = can_have_value && (node.get_else() != nullptr ||
                                                  covered == Coverage::Full);
        std::optional<Expected> target;
        if (has_value) {
            target =
                expected
                    ? expected
                    : Expected{m_inference.fresh(VariableKind::Any, "V7", span),
                               "V7"};
        }

        if (is_loop) {
            out.loop = LoopId{m_loop_count++};
            m_enclosing.loops.push_back({*out.loop, label});
        }
        bool never_ends = true;
        for (std::size_t i = 0; i < bodies.size(); ++i) {
            const auto body     = this->clause_body(bodies[i], target);
            out.clauses[i].body = body;
            never_ends = never_ends && this->is_never(m_body[body].type);
        }
        bool has_break = false;
        if (is_loop) {
            has_break = m_enclosing.loops.back().has_break;
            m_enclosing.loops.pop_back();
        }
        if (const auto otherwise = node.get_else()) {
            // The `else` of a loop is outside the loop.
            out.otherwise = this->clause_body(otherwise->get_result(), target);
            never_ends =
                never_ends && this->is_never(m_body[*out.otherwise].type);
        }

        auto type = this->intern(UnitType{});
        if (is_loop) {
            if (repeats_forever(node) && !has_break) {
                type = this->intern(NeverType{});
            }
        } else if (has_value && never_ends) {
            type = this->intern(NeverType{});
            if (!expected) m_inference.unify(target->type, type);
        } else if (has_value) {
            type = target->type;
        } else if (covered == Coverage::Unknown) {
            // The mistake decides whether there is a value.
            type = m_module.error();
        }
        return this->add(std::move(out), type, span);
    }

    ConditionId BodyChecker::condition(const ZCondition&             node,
                                       std::span<const ExpressionId> headers,
                                       std::size_t&                  next) {
        const auto span = m_module.span(*node);
        if (const auto* group =
                as<ZAST::GroupConditionNode<ZOffsetType>>(node)) {
            return this->condition(group->get_inner(), headers, next);
        }
        if (const auto* value =
                as<ZAST::ExpressionConditionNode<ZOffsetType>>(node)) {
            const auto id = this->check(value->get_expression(),
                                        this->intern(BoolType{}), "C-Expr");
            return this->add_condition(ValueCondition{id}, span);
        }
        if (const auto* half = as<ZAST::HalfCondition<ZOffsetType>>(node)) {
            return this->add_condition(
                ValueCondition{this->half_condition(*half, headers, next)},
                span);
        }
        if (const auto* function =
                as<ZAST::FunctionConditionNode<ZOffsetType>>(node)) {
            return this->add_condition(
                ValueCondition{this->function_condition(*function, headers)},
                span);
        }
        if (const auto* both =
                as<ZAST::ConditionCombinatorNode<ZOffsetType>>(node)) {
            if (both->get_operator() ==
                ZAST::ConditionCombinatorOperator::And) {
                const auto left =
                    this->condition(both->get_lhs(), headers, next);
                const auto right =
                    this->condition(both->get_rhs(), headers, next);
                return this->add_condition(AndCondition{left, right}, span);
            }
            // Both sides start at the same header (K4).
            auto       right_next = next;
            const auto left = this->condition(both->get_lhs(), headers, next);
            const auto right =
                this->condition(both->get_rhs(), headers, right_next);
            if (next != right_next) {
                m_context.report(DiagnosticCode::MismatchedAlternatives, "K4",
                                 span,
                                 "both sides of an `or` must test the same "
                                 "number of headers");
            }
            return this->add_condition(OrCondition{left, right}, span);
        }
        const auto* is = as<ZAST::PatternConditionNode<ZOffsetType>>(node);
        assert(is != nullptr);
        if (is->get_subject()) {
            return this->match(this->infer(is->get_subject()),
                               is->get_pattern(), span);
        }
        if (next < headers.size()) {
            return this->match(this->header(headers, next++), is->get_pattern(),
                               span);
        }
        m_context.report(DiagnosticCode::MissingHeader, "C-IsHalf", span,
                         "there is no header left to match");
        return this->match(this->add_error(span), is->get_pattern(), span);
    }

    ExpressionId BodyChecker::header(std::span<const ExpressionId> headers,
                                     std::size_t                   index) {
        const auto& value = m_body[headers[index]];
        return this->add(HeaderReference{static_cast<std::uint32_t>(index)},
                         value.type, value.span, value.place);
    }

    ExpressionId BodyChecker::compare(
        ExpressionId                                  left,
        const ZAST::ConditionComparison<ZOffsetType>& comparison, Span span) {
        return this->apply(operator_of(comparison.op), left,
                           this->infer(comparison.operand), span);
    }

    ExpressionId BodyChecker::half_condition(
        const ZAST::HalfCondition<ZOffsetType>& node,
        std::span<const ExpressionId> headers, std::size_t& next) {
        const auto  span       = m_module.span(node);
        const auto& comparison = node.get_comparison();
        if (next >= headers.size()) {
            m_context.report(DiagnosticCode::MissingHeader, "C-Half", span,
                             "there is no header left to compare");
            this->infer(comparison.operand);
            return this->add_error(span);
        }
        return this->compare(this->header(headers, next++), comparison, span);
    }

    ExpressionId BodyChecker::function_condition(
        const ZAST::FunctionConditionNode<ZOffsetType>& node,
        std::span<const ExpressionId>                   headers) {
        const auto  span     = m_module.span(node);
        const auto  function = this->name(node.get_id());
        const auto* exact =
            dynamic_cast<const ZAST::ExactConditionNode<ZOffsetType>*>(&node);

        const auto result =
            exact != nullptr
                ? this->call(function, exact->get_arguments(), span)
                : this->pass_headers(function, headers, span);
        if (const auto& comparison = node.get_comparison()) {
            return this->compare(result, *comparison, span);
        }
        return this->coerce(result, this->intern(BoolType{}),
                            exact != nullptr ? "C-Exact" : "C-PassAll");
    }

    ExpressionId BodyChecker::pass_headers(
        ExpressionId function, std::span<const ExpressionId> headers,
        Span span) {
        auto type = m_body[function].type;
        if (this->is_error(function)) return function;
        if (m_inference.kind_of(type) == VariableKind::Any) {
            // How many headers it takes depends on its type.
            this->report_unknown(function);
            return this->add_error(span);
        }

        std::vector<ExpressionId> arguments;
        while (const auto* callee =
                   std::get_if<FunctionType>(&this->get(type))) {
            if (arguments.size() == headers.size()) {
                m_context.report(DiagnosticCode::MissingHeader, "C-PassAll",
                                 span,
                                 "there is no header left for the parameter of "
                                 "type " +
                                     this->describe(callee->parameter));
                return this->add_error(span);
            }
            arguments.push_back(
                this->coerce(this->header(headers, arguments.size()),
                             callee->parameter, "C-PassAll"));
            type = callee->result;
        }
        if (arguments.empty()) {
            m_context.report(DiagnosticCode::InvalidOperand, "C-PassAll",
                             m_body[function].span,
                             this->describe(type) + " is not a function");
            return this->add_error(span);
        }
        return this->add(CallExpression{function, std::move(arguments)}, type,
                         span);
    }
}  // namespace Z::Mana::Check
