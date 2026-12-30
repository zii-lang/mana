#include <algorithm>
#include <cassert>
#include <ranges>
#include <string>
#include <utility>

#include "BodyChecker.hpp"

namespace Z::Mana::Check {
    std::optional<StatementId> BodyChecker::statement(
        const ZStatement& node, std::optional<Expected> expected) {
        const auto span = m_module.span(*node);
        if (const auto* expression =
                as<Stmt::ExpressionStatement<ZOffsetType>>(node)) {
            const auto id = expected
                                ? this->check(expression->get(), expected->type,
                                              expected->rule)
                                : this->infer(expression->get());
            return this->add_statement(ExpressionStatement{id}, m_body[id].type,
                                       span);
        }
        if (const auto* block = as<Stmt::BlockStatement<ZOffsetType>>(node)) {
            return this->block(
                std::span(block->stmt_begin(), block->stmt_end()), span,
                expected);
        }
        if (const auto* flow = as<Stmt::FlowStatement<ZOffsetType>>(node)) {
            return this->flow(*flow, span);
        }
        if (const auto* declaration = declaration_in(node)) {
            if (const auto* let = dynamic_cast<const Let*>(declaration)) {
                return this->let(*let, expected);
            }
            this->require_unit(span, expected);
            return std::nullopt;
        }
        assert(as<Stmt::LabelStatement<ZOffsetType>>(node) != nullptr);
        const auto& block = *m_enclosing.blocks.back();
        const auto  label = std::ranges::find_if(
            block.labels, [&](const LabelContext& candidate) {
                return candidate.position == block.current;
            });
        assert(label != block.labels.end());
        return this->unit_statement(LabelStatement{label->id}, span, expected);
    }

    StatementId BodyChecker::unit_statement(decltype(Statement::node) node,
                                            Span                      span,
                                            std::optional<Expected> expected) {
        this->require_unit(span, expected);
        return this->add_statement(std::move(node), this->intern(UnitType{}),
                                   span);
    }

    void BodyChecker::require_unit(Span                    span,
                                   std::optional<Expected> expected) {
        const auto unit = this->intern(UnitType{});
        if (expected && !m_inference.unify(unit, expected->type)) {
            this->report_mismatch(unit, expected->type, expected->rule, span);
        }
    }

    StatementId BodyChecker::block(std::span<const ZStatement> statements,
                                   Span                        span,
                                   std::optional<Expected>     expected) {
        if (statements.empty()) {
            return this->unit_statement(BlockStatement{}, span, expected);
        }
        std::vector<StatementId> out;
        const auto type = this->sequence(statements, expected, out, false);
        return this->add_statement(BlockStatement{std::move(out)}, type, span);
    }

    std::vector<BodyChecker::LabelContext> BodyChecker::labels_of(
        std::span<const ZStatement> statements) {
        std::vector<LabelContext> labels;
        for (std::size_t i = 0; i < statements.size(); ++i) {
            const auto* label =
                as<Stmt::LabelStatement<ZOffsetType>>(statements[i]);
            if (label == nullptr) continue;

            const auto text = m_module.text(*label->get_id());
            const auto name = m_context.names.intern(text);
            const auto span = m_module.span(*label->get_id());
            const auto same =
                std::ranges::find(labels, name, &LabelContext::name);
            if (same != labels.end()) {
                m_context.report(DiagnosticCode::DuplicateDeclaration,
                                 "T-Label", span,
                                 "this block already has a label `" +
                                     std::string(text) + "`",
                                 {{same->span, "first label"}});
            }
            labels.push_back({LabelId{m_label_count++}, name, span, i});
        }
        return labels;
    }

    TypeId BodyChecker::sequence(std::span<const ZStatement> statements,
                                 std::optional<Expected>     expected,
                                 std::vector<StatementId>&   out,
                                 bool                        is_module) {
        BlockContext block{statements, 0, this->labels_of(statements)};
        m_enclosing.blocks.push_back(&block);
        if (!is_module) m_module.declare_types(statements, *this);
        const bool is_dead_outside = m_enclosing.is_dead;

        auto type      = this->intern(UnitType{});
        bool is_dead   = false;
        bool is_warned = false;
        for (std::size_t i = 0; i < statements.size(); ++i) {
            const auto& node = statements[i];
            block.current    = i;

            const auto label =
                std::ranges::find(block.labels, i, &LabelContext::position);
            const bool is_label = label != block.labels.end();
            if (is_label && label->is_reached) {
                // A `goto` leads here, also after a `return` (K21).
                is_dead             = false;
                is_warned           = false;
                m_enclosing.is_dead = is_dead_outside;
            }
            if (is_dead && !is_warned && !is_dead_outside && !is_label &&
                declaration_in(node) == nullptr) {
                m_context.warn(DiagnosticCode::UnreachableCode, "K21",
                               m_module.span(*node),
                               "this statement is never reached");
                is_warned = true;
            }

            m_loop_label.reset();
            if (i > 0 && !block.labels.empty()) {
                const auto  before = std::ranges::find(block.labels, i - 1,
                                                       &LabelContext::position);
                const auto* expression =
                    as<Stmt::ExpressionStatement<ZOffsetType>>(node);
                const auto* loop = expression != nullptr
                                       ? as<Conditional>(expression->get())
                                       : nullptr;
                if (before != block.labels.end() && loop != nullptr &&
                    loop->condition_kind() ==
                        ZExpr::ConditionalExpressionKind::Loop) {
                    m_loop_label = before->name;
                }
            }

            // The value of the block is that of its last statement (V2),
            // unless control does not get there (K21).
            const bool is_value = i + 1 == statements.size() && !is_dead;
            const auto id =
                this->statement(node, is_value ? expected : std::nullopt);
            type = id ? m_body[*id].type : this->intern(UnitType{});
            if (id) out.push_back(*id);
            if (this->is_never(type)) {
                is_dead             = true;
                m_enclosing.is_dead = true;
            }
            if (is_module) this->settle();
        }

        m_enclosing.is_dead = is_dead_outside;
        m_enclosing.blocks.pop_back();
        return is_dead ? this->intern(NeverType{}) : type;
    }

    StatementId BodyChecker::jump_to_label(const ZAtomic& name, Span span) {
        const auto never = this->intern(NeverType{});
        const auto text  = m_module.text(*name);
        const auto id    = m_context.names.intern(text);
        for (auto* block: m_enclosing.blocks | std::views::reverse) {
            const auto label =
                std::ranges::find(block->labels, id, &LabelContext::name);
            if (label == block->labels.end()) continue;

            // Starts at the statement that contains the `goto`: the
            // initializer of a `let` can jump out before it has a value.
            for (auto i = block->current; i < label->position; ++i) {
                const auto* let = dynamic_cast<const Let*>(
                    declaration_in(block->statements[i]));
                if (let == nullptr) continue;
                const auto let_name = let->get_identifier();
                if (m_module.text(*let_name) != "_" &&
                    std::holds_alternative<DeclId>(m_module.entity(let_name))) {
                    continue;  // It exists before the first statement.
                }
                m_context.report(DiagnosticCode::MisplacedJump, "K10", span,
                                 "this `goto` skips a `let`, whose variable "
                                 "would have no value",
                                 {{m_module.span(*let), "the skipped `let`"}});
                break;
            }
            if (!m_enclosing.is_dead) label->is_reached = true;
            return this->add_statement(GotoStatement{label->id}, never, span);
        }
        m_context.report(DiagnosticCode::MisplacedJump, "K10",
                         m_module.span(*name),
                         "there is no label `" + std::string(text) +
                             "` in this block or one around it");
        return this->add_statement(BlockStatement{}, never, span);
    }

    StatementId BodyChecker::leave_loop(
        const Stmt::FlowStatement<ZOffsetType>& node, Span span) {
        const auto        never    = this->intern(NeverType{});
        const bool        is_break = node.get_type() == Stmt::FlowKind::Break;
        const std::string rule     = is_break ? "T-Break" : "T-Continue";
        const std::string word     = is_break ? "`break`" : "`continue`";

        auto& loops = m_enclosing.loops;
        auto  loop  = loops.rbegin();
        if (node.has_label()) {
            const auto name =
                m_context.names.intern(m_module.text(*node.get_label()));
            loop = std::find_if(loops.rbegin(), loops.rend(),
                                [&](const LoopContext& candidate) {
                                    return candidate.label == name;
                                });
        }
        if (loop == loops.rend()) {
            m_context.report(
                DiagnosticCode::MisplacedJump, rule, span,
                node.has_label() && !loops.empty()
                    ? "no loop around this " + word + " has the label `" +
                          std::string(m_module.text(*node.get_label())) + "`"
                    : word + " is allowed only in the body of a loop");
            return this->add_statement(BlockStatement{}, never, span);
        }
        if (is_break) {
            loop->has_break = true;
            return this->add_statement(BreakStatement{loop->id}, never, span);
        }
        return this->add_statement(ContinueStatement{loop->id}, never, span);
    }

    std::vector<StatementId> BodyChecker::main(
        std::span<const ZStatement> statements) {
        std::vector<StatementId> out;
        this->sequence(statements, std::nullopt, out, true);
        return out;
    }

    StatementId BodyChecker::flow(const Stmt::FlowStatement<ZOffsetType>& node,
                                  Span span) {
        const auto never = this->intern(NeverType{});
        switch (node.get_type()) {
            case Stmt::FlowKind::Goto:
                return this->jump_to_label(node.get_label(), span);
            case Stmt::FlowKind::Break:
            case Stmt::FlowKind::Continue:
                return this->leave_loop(node, span);
            case Stmt::FlowKind::Return:
                break;
        }

        std::optional<ExpressionId> value;
        if (!m_enclosing.result) {
            m_context.report(DiagnosticCode::MisplacedJump, "T-Return", span,
                             "`return` is allowed only in a function");
            if (node.has_return_expr()) value = this->infer(node.get_expr());
        } else if (node.has_return_expr()) {
            m_enclosing.returns_a_value = true;
            value =
                this->check(node.get_expr(), *m_enclosing.result, "T-Return");
        } else {
            const auto unit = this->intern(UnitType{});
            if (!m_inference.unify(unit, *m_enclosing.result)) {
                this->report_mismatch(unit, *m_enclosing.result, "T-ReturnUnit",
                                      span);
            }
        }
        return this->add_statement(ReturnStatement{value}, never, span);
    }

    std::optional<StatementId> BodyChecker::let(
        const Let& node, std::optional<Expected> expected) {
        const auto name       = node.get_identifier();
        const auto span       = m_module.span(node);
        const bool is_discard = m_module.text(*name) == "_";

        if (!is_discard &&
            std::holds_alternative<DeclId>(m_module.entity(name))) {
            // A function or a constant of the module, which is checked on its
            // own and exists before the first statement.
            return std::nullopt;
        }

        const auto* function = as<Function>(node.get_initializer());
        if (!is_discard && function != nullptr &&
            !m_module.type_parameters(*function).empty()) {
            const auto value = this->function(
                *function, this->signature(*function, std::nullopt));
            const auto parameters = m_module.type_parameters(*function);
            const auto local      = std::get<LocalId>(m_module.entity(name));
            m_body.locals.emplace(
                local, TypedLocal{m_body[value].type,
                                  true,
                                  {parameters.begin(), parameters.end()}});
            m_new_locals.push_back(local);
            return this->unit_statement(LetStatement{local, value}, span,
                                        expected);
        }

        std::optional<TypeId> type;
        if (node.get_annotation()) {
            type = m_module.type_of(node.get_annotation(), *this);
        }

        std::optional<ExpressionId> value;
        if (const auto initializer = node.get_initializer()) {
            value = type ? this->check(initializer, *type, "T-Let")
                         : this->infer(initializer);
            if (!type) type = m_body[*value].type;
        } else if (node.is_const()) {
            m_context.report(DiagnosticCode::MissingInitializer, "M1",
                             m_module.span(*name),
                             "a `let const` needs a value");
            if (!type) type = m_module.error();
        }

        if (is_discard) {
            return this->unit_statement(LetStatement{{}, value}, span,
                                        expected);
        }
        if (!type) {
            // A later assignment decides it (L8).
            type = m_inference.fresh(VariableKind::Any, "T-Let",
                                     m_module.span(*name));
        }
        const auto local = std::get<LocalId>(m_module.entity(name));
        m_body.locals.emplace(local, TypedLocal{*type, node.is_const()});
        m_new_locals.push_back(local);
        if (value && node.is_const()) {
            m_const_initializers.emplace(local, *value);
        }
        if (!value && !node.is_const()) {
            m_uninitialized.push_back({local, m_module.span(*name)});
        }
        return this->unit_statement(LetStatement{local, value}, span, expected);
    }

}  // namespace Z::Mana::Check
