#include <cassert>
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
            if (const auto* type = dynamic_cast<const TypeDecl*>(declaration)) {
                // Reports a wrong alias also when nothing uses it.
                m_module.type_of(
                    std::get<DeclId>(m_module.entity(type->get_id())), *this);
            }
            this->require_unit(span, expected);
            return std::nullopt;
        }
        m_module.unsupported(*node, "a label");
        return std::nullopt;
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

    TypeId BodyChecker::sequence(std::span<const ZStatement> statements,
                                 std::optional<Expected>     expected,
                                 std::vector<StatementId>&   out,
                                 bool                        is_module) {
        auto type      = this->intern(UnitType{});
        bool is_dead   = false;
        bool is_warned = false;
        for (std::size_t i = 0; i < statements.size(); ++i) {
            const auto& node = statements[i];
            if (is_dead && !is_warned && declaration_in(node) == nullptr) {
                m_context.warn(DiagnosticCode::UnreachableCode, "K21",
                               m_module.span(*node),
                               "this statement is never reached");
                is_warned = true;
            }

            // The value of the block is that of its last statement (V2),
            // unless control does not get there (K21).
            const bool is_value = i + 1 == statements.size() && !is_dead;
            const auto id =
                this->statement(node, is_value ? expected : std::nullopt);
            type = id ? m_body[*id].type : this->intern(UnitType{});
            if (id) out.push_back(*id);
            if (this->is_never(type)) is_dead = true;
            if (is_module) this->settle();
        }
        return is_dead ? this->intern(NeverType{}) : type;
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
        if (node.get_type() != Stmt::FlowKind::Return) {
            m_module.unsupported(node, "a jump");
            return this->add_statement(BlockStatement{}, never, span);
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
