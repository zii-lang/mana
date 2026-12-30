#include <algorithm>
#include <cassert>
#include <ranges>
#include <string>
#include <utility>

#include "BodyChecker.hpp"
#include "Exhaustiveness.hpp"
#include "Literals.hpp"

namespace Z::Mana::Check {
    PatternId BodyChecker::add_pattern(decltype(Pattern::node) node,
                                       TypeId type, Span span) {
        m_body.patterns.push_back({std::move(node), type, span});
        return {static_cast<std::uint32_t>(m_body.patterns.size() - 1)};
    }

    ConditionId BodyChecker::match(ExpressionId subject, const ZPattern& node,
                                   Span span) {
        std::vector<Mutability> pointers;
        const auto              pattern =
            this->pattern(node, m_body[subject].type, pointers);
        return this->add_condition(MatchCondition{subject, pattern}, span);
    }

    PatternId BodyChecker::pattern(const ZPattern& node, TypeId type,
                                   std::vector<Mutability>& pointers) {
        const auto span = m_module.span(*node);
        if (const auto* literal =
                as<ZAST::LiteralPatternNode<ZOffsetType>>(node)) {
            return this->literal_pattern(*literal, type, span);
        }
        const auto* name = as<ZAST::NamePatternNode<ZOffsetType>>(node);
        assert(name != nullptr);
        if (name->get_path().size() > 1) {
            return this->case_pattern(*name, type, pointers, span);
        }

        const auto& first = name->get_path().front();
        if (name->get_arguments_kind() == ZAST::PatternArgumentsKind::None) {
            if (m_module.text(*first) == "_") {
                return this->add_pattern(WildcardPattern{}, type, span);
            }
            const auto entity = m_module.entity(first);
            if (std::holds_alternative<LocalId>(entity)) {
                return this->binding(first, type, pointers);
            }
        }
        if (std::holds_alternative<PreludeCase>(m_module.entity(first))) {
            return this->case_pattern(*name, type, pointers, span);
        }
        // A case without its type, which was reported (K15).
        this->arguments_of_mistake(*name);
        return this->add_pattern(ErrorPattern{}, type, span);
    }

    PatternId BodyChecker::binding(const ZAtomic& name, TypeId type,
                                   std::span<const Mutability> pointers) {
        const auto span  = m_module.span(*name);
        const auto local = std::get<LocalId>(m_module.entity(name));
        // One more pointer for each one that the match goes through (P-Ptr).
        for (const auto mutability: pointers | std::views::reverse) {
            type = this->intern(PointerType{type, mutability});
        }

        const auto [entry, inserted] =
            m_body.locals.emplace(local, TypedLocal{type, false});
        if (inserted) {
            m_new_locals.push_back(local);
        } else if (!m_inference.unify(entry->second.type, type)) {
            // The other side of an `or` binds the same variable.
            m_context.report(DiagnosticCode::MismatchedAlternatives, "K4", span,
                             "`" + std::string(m_module.text(*name)) + "` is " +
                                 this->describe(type) + " here, and " +
                                 this->describe(entry->second.type) +
                                 " on the other side of the `or`");
            return this->add_pattern(ErrorPattern{}, type, span);
        }
        return this->add_pattern(BindingPattern{local}, type, span);
    }

    PatternId BodyChecker::literal_pattern(
        const ZAST::LiteralPatternNode<ZOffsetType>& node, TypeId type,
        Span span) {
        const auto  atomic  = node.get_literal();
        const auto* literal = as<Literal>(atomic);
        assert(literal != nullptr);

        const bool is_integer = literal->get_kind() == LiteralKind::Numeric &&
                                !is_float(m_module.text(*atomic));
        auto       value = is_integer
                               ? this->integer(atomic, node.is_negative(), span)
                               : this->literal(atomic, *literal);
        if (node.is_negative() && !is_integer) {
            value = this->add(UnaryExpression{UnaryOperator::Negate, value},
                              m_body[value].type, span);
        }
        value = this->coerce(value, type, "P-Lit");
        if (this->is_error(value)) {
            return this->add_pattern(ErrorPattern{}, type, span);
        }
        return this->add_pattern(LiteralPattern{value}, type, span);
    }

    void BodyChecker::arguments_of_mistake(
        const ZAST::NamePatternNode<ZOffsetType>& node) {
        std::vector<Mutability> none;
        for (const auto& argument: node.get_positional()) {
            this->pattern(argument, m_module.error(), none);
        }
        for (const auto& field: node.get_fields()) {
            if (field.pattern) {
                this->pattern(field.pattern, m_module.error(), none);
            } else {
                this->binding(field.name, m_module.error(), none);
            }
        }
    }

    PatternId BodyChecker::case_pattern(
        const ZAST::NamePatternNode<ZOffsetType>& node, TypeId type,
        std::vector<Mutability>& pointers, Span span) {
        std::optional<TypeId> found;
        const auto            fail = [&] {
            if (found) m_inference.give_up(*found);
            this->arguments_of_mistake(node);
            return this->add_pattern(ErrorPattern{}, type, span);
        };

        const auto& path = node.get_path();
        if (path.size() > 2) {
            m_module.unsupported(node, "a path through a module");
            return fail();
        }
        const auto entity = m_module.entity(path.front());
        if (const auto* item = std::get_if<PreludeCase>(&entity)) {
            found = this->prelude_type(*item, span);
        } else if (const auto name = m_module.type_named(path.front(), *this)) {
            found = this->fresh_type(*name, span);
        }
        if (!found) return fail();
        const auto owner = *found;

        const Definition* definition = nullptr;
        if (const auto* named = this->named(owner)) {
            const auto declaration = named->declaration;
            definition             = m_module.definition(declaration, *this);
            if (definition == nullptr && declaration != m_context.str) {
                return fail();
            }
        }

        // Matching goes through any number of pointers (P-Ptr, K9).
        const auto outer = pointers.size();
        auto       inner = type;
        while (const auto* pointer = this->pointer(inner)) {
            pointers.push_back(pointer->mutability);
            inner = pointer->pointee;
        }
        if (!m_inference.unify(inner, owner)) {
            this->report_mismatch(owner, inner, "P-Ctor", span);
            pointers.resize(outer);
            return fail();
        }

        // From the inside to the outside.
        auto pattern = this->case_of(node, owner, definition, pointers, span);
        auto levels =
            std::vector(pointers.begin() + static_cast<std::ptrdiff_t>(outer),
                        pointers.end());
        pointers.resize(outer);
        auto level = owner;
        for (const auto mutability: levels | std::views::reverse) {
            level   = this->intern(PointerType{level, mutability});
            pattern = this->add_pattern(PointerPattern{pattern}, level, span);
        }
        return pattern;
    }

    PatternId BodyChecker::case_of(
        const ZAST::NamePatternNode<ZOffsetType>& node, TypeId owner,
        const Definition* definition, std::vector<Mutability>& pointers,
        Span span) {
        using Arguments = ZAST::PatternArgumentsKind;
        const auto fail = [&](DiagnosticCode code, std::string rule, Span where,
                              std::string message) {
            m_context.report(code, std::move(rule), where, std::move(message));
            this->arguments_of_mistake(node);
            return this->add_pattern(ErrorPattern{}, owner, span);
        };
        const auto  written = node.get_arguments_kind();
        const auto& name    = node.get_path().back();
        const auto  id      = m_context.names.intern(m_module.text(*name));

        if (const auto* enumeration =
                definition != nullptr ? std::get_if<EnumDefinition>(definition)
                                      : nullptr) {
            const auto& members = enumeration->members;
            const auto  member =
                std::ranges::find(members, id, &EnumMember::name);
            if (member != members.end()) {
                if (written != Arguments::None) {
                    return fail(DiagnosticCode::WrongArguments, "P-Enum", span,
                                "a member of an `enum` holds no values");
                }
                return this->add_pattern(EnumPattern{static_cast<std::uint32_t>(
                                             member - members.begin())},
                                         owner, span);
            }
        }

        const auto* variant = definition != nullptr
                                  ? std::get_if<VariantDefinition>(definition)
                                  : nullptr;
        const auto* item    = [&]() -> const VariantCase* {
            if (variant == nullptr) return nullptr;
            const auto found =
                std::ranges::find(variant->cases, id, &VariantCase::name);
            return found != variant->cases.end() ? &*found : nullptr;
        }();
        if (item == nullptr) {
            return fail(DiagnosticCode::UnknownMember, "P-Ctor",
                        m_module.span(*name),
                        this->describe(owner) + " has no case or member `" +
                            std::string(m_module.text(*name)) + "`");
        }

        const auto index =
            static_cast<std::uint32_t>(item - variant->cases.data());
        std::vector<PatternId> payload;
        switch (item->kind) {
            case PayloadKind::Unit:
                if (written != Arguments::None) {
                    return fail(DiagnosticCode::WrongArguments, "K20", span,
                                "this case holds no values");
                }
                break;
            case PayloadKind::Positional: {
                const auto& arguments = node.get_positional();
                if (written == Arguments::Fields) {
                    return fail(DiagnosticCode::WrongFields, "K20", span,
                                "this case has no fields: match its values "
                                "with parentheses");
                }
                if (arguments.size() != item->payload.size()) {
                    return fail(DiagnosticCode::WrongArguments, "P-Ctor", span,
                                "this case holds " +
                                    std::to_string(item->payload.size()) +
                                    " values, and the pattern has " +
                                    std::to_string(arguments.size()));
                }
                for (std::size_t i = 0; i < arguments.size(); ++i) {
                    payload.push_back(this->pattern(
                        arguments[i],
                        this->part_of(owner, item->payload[i].type), pointers));
                }
                break;
            }
            case PayloadKind::Fields:
                if (written != Arguments::Fields) {
                    return fail(DiagnosticCode::WrongFields, "K20", span,
                                "this case has fields: match them with braces");
                }
                return this->fields_pattern(node, owner, *item, index, pointers,
                                            span);
        }
        return this->add_pattern(CasePattern{index, std::move(payload)}, owner,
                                 span);
    }

    PatternId BodyChecker::fields_pattern(
        const ZAST::NamePatternNode<ZOffsetType>& node, TypeId owner,
        const VariantCase& item, std::uint32_t index,
        std::vector<Mutability>& pointers, Span span) {
        const auto&                           fields   = item.payload;
        bool                                  is_wrong = false;
        std::vector<std::optional<PatternId>> found(fields.size());
        for (const auto& written: node.get_fields()) {
            const auto text  = std::string(m_module.text(*written.name));
            const auto where = m_module.span(*written.name);
            const auto field = std::ranges::find(
                fields, std::optional(m_context.names.intern(text)),
                &Field::name);
            const bool is_known = field != fields.end();
            const auto type =
                is_known ? this->part_of(owner, field->type) : m_module.error();
            const auto pattern =
                written.pattern ? this->pattern(written.pattern, type, pointers)
                                : this->binding(written.name, type, pointers);
            if (!is_known) {
                m_context.report(DiagnosticCode::UnknownMember, "P-CtorFields",
                                 where, "there is no field `" + text + "`");
                is_wrong = true;
                continue;
            }
            auto& slot =
                found[static_cast<std::size_t>(field - fields.begin())];
            if (slot) {
                // `{ a, a }` binds a name twice, which was reported.
                if (written.pattern) {
                    m_context.report(
                        DiagnosticCode::WrongFields, "P-CtorFields", where,
                        "the field `" + text + "` is matched twice");
                }
                is_wrong = true;
                continue;
            }
            slot = pattern;
        }

        std::string            missing;
        std::vector<PatternId> payload;
        for (std::size_t i = 0; i < fields.size(); ++i) {
            if (found[i]) {
                payload.push_back(*found[i]);
                continue;
            }
            if (!missing.empty()) missing += ", ";
            missing +=
                "`" + std::string(m_context.names.text(*fields[i].name)) + "`";
        }
        if (!missing.empty() && !is_wrong) {
            m_context.report(DiagnosticCode::WrongFields, "P-CtorFields", span,
                             "the pattern must name every field, and these "
                             "are missing: " +
                                 missing);
        }
        if (!missing.empty() || is_wrong) {
            return this->add_pattern(ErrorPattern{}, owner, span);
        }
        return this->add_pattern(CasePattern{index, std::move(payload)}, owner,
                                 span);
    }

    // ─────────────────────────────────────────────
    // Exhaustiveness
    // ─────────────────────────────────────────────

    namespace {
        /// Whether the condition is built only from patterns and
        /// half-conditions joined by `and`. Any other form makes the whole `if`
        /// not exhaustive.
        bool can_be_exhaustive(const ZCondition& node) {
            if (const auto* group =
                    as<ZAST::GroupConditionNode<ZOffsetType>>(node)) {
                return can_be_exhaustive(group->get_inner());
            }
            if (const auto* both =
                    as<ZAST::ConditionCombinatorNode<ZOffsetType>>(node)) {
                return both->get_operator() ==
                           ZAST::ConditionCombinatorOperator::And &&
                       can_be_exhaustive(both->get_lhs()) &&
                       can_be_exhaustive(both->get_rhs());
            }
            return as<ZAST::HalfCondition<ZOffsetType>>(node) != nullptr ||
                   as<ZAST::PatternConditionNode<ZOffsetType>>(node) != nullptr;
        }

        bool has_mistake(const Pattern& pattern, const TypedBody& body) {
            if (const auto* item = std::get_if<CasePattern>(&pattern.node)) {
                return std::ranges::any_of(item->payload, [&](PatternId part) {
                    return has_mistake(body[part], body);
                });
            }
            if (const auto* pointer =
                    std::get_if<PointerPattern>(&pattern.node)) {
                return has_mistake(body[pointer->inner], body);
            }
            return std::holds_alternative<ErrorPattern>(pattern.node);
        }
    }  // namespace

    BodyChecker::Coverage BodyChecker::coverage(
        const Conditional& node, std::span<const Clause> clauses,
        std::size_t header_count) const {
        std::vector<PatternRow> rows;
        bool                    is_unknown = false;
        // `if e is p` is one clause that tests `e`, like a header.
        const bool        is_short = node.get_short_form().has_value();
        const std::size_t width    = is_short ? 1 : header_count;

        // Puts the patterns of the condition in the row. Returns false if it
        // tests something that is not a pattern of a header.
        const auto fill = [&](const auto& self, ConditionId id,
                              PatternRow& row) -> bool {
            const auto& condition = m_body[id].node;
            if (const auto* both = std::get_if<AndCondition>(&condition)) {
                const bool left  = self(self, both->left, row);
                const bool right = self(self, both->right, row);
                return left && right;
            }
            const auto* match = std::get_if<MatchCondition>(&condition);
            if (match == nullptr) return false;
            const auto& pattern = m_body[match->pattern];
            if (has_mistake(pattern, m_body)) is_unknown = true;
            if (is_short) {
                row.front() = &pattern;
                return true;
            }
            if (const auto* header = std::get_if<HeaderReference>(
                    &m_body[match->subject].node)) {
                row[header->index] = &pattern;
                return true;
            }
            // `e is p` says nothing about the headers, unless it always
            // matches.
            return std::holds_alternative<WildcardPattern>(pattern.node) ||
                   std::holds_alternative<BindingPattern>(pattern.node);
        };
        for (const auto& clause: clauses) {
            PatternRow row(width, nullptr);
            if (fill(fill, clause.condition, row)) rows.push_back(row);
        }
        if (is_unknown) return Coverage::Unknown;

        const bool is_possible =
            std::ranges::all_of(node.get_whens(), [](const auto& when) {
                return can_be_exhaustive(when->get_condition());
            });
        return is_possible && covers_everything(rows, width, m_body, m_context)
                   ? Coverage::Full
                   : Coverage::Partial;
    }
}  // namespace Z::Mana::Check
