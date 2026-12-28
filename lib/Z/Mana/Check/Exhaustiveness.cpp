#include "Exhaustiveness.hpp"

#include <algorithm>
#include <cassert>
#include <optional>

namespace Z::Mana::Check {
    namespace {
        /// What a pattern tests first: a member of an enum, a case of a vari,
        /// or a `bool`.
        struct Head {
            std::uint32_t index;
            /// How many patterns are inside it.
            std::size_t size;
            /// How many heads there are for values of this type.
            std::size_t count;
        };

        /// A pattern through a pointer covers what the pattern in it covers:
        /// `null` panics (EC2).
        const Pattern* without_pointers(const Pattern*   pattern,
                                        const TypedBody& body) {
            while (pattern != nullptr) {
                const auto* pointer =
                    std::get_if<PointerPattern>(&pattern->node);
                if (pointer == nullptr) break;
                pattern = &body[pointer->inner];
            }
            return pattern;
        }

        bool matches_everything(const Pattern* pattern) {
            return pattern == nullptr ||
                   std::holds_alternative<WildcardPattern>(pattern->node) ||
                   std::holds_alternative<BindingPattern>(pattern->node);
        }

        /// Nothing for a wildcard, and for a literal of a type with more
        /// values than anyone lists.
        std::optional<Head> head_of(const Pattern*   pattern,
                                    const TypedBody& body,
                                    const Context&   context) {
            if (pattern == nullptr) return std::nullopt;
            const auto definition = [&]() -> const Types::Definition& {
                const auto& type = context.types.get(pattern->type);
                return context.definitions.at(
                    std::get<Types::NamedType>(type).declaration);
            };
            if (const auto* member = std::get_if<EnumPattern>(&pattern->node)) {
                return Head{member->member, 0,
                            std::get<Types::EnumDefinition>(definition())
                                .members.size()};
            }
            if (const auto* item = std::get_if<CasePattern>(&pattern->node)) {
                return Head{item->item, item->payload.size(),
                            std::get<Types::VariantDefinition>(definition())
                                .cases.size()};
            }
            if (const auto* literal =
                    std::get_if<LiteralPattern>(&pattern->node)) {
                if (const auto* value =
                        std::get_if<BoolLiteral>(&body[literal->value].node)) {
                    return Head{value->value ? 1U : 0U, 0, 2};
                }
            }
            return std::nullopt;
        }
    }  // namespace

    bool covers_everything(const std::vector<PatternRow>& rows,
                           std::size_t width, const TypedBody& body,
                           const Context& context) {
        if (rows.empty()) return false;
        if (width == 0) return true;

        std::vector<Head> heads;
        std::size_t       count = 0;
        for (const auto& row: rows) {
            const auto* first = without_pointers(row.front(), body);
            const auto  head  = head_of(first, body, context);
            if (!head) continue;
            count = head->count;
            if (std::ranges::find(heads, head->index, &Head::index) ==
                heads.end()) {
                heads.push_back(*head);
            }
        }

        /// The rows that match a value with this head, with the patterns for
        /// its payload in place of the first one.
        const auto specialize = [&](const Head& head) {
            std::vector<PatternRow> out;
            for (const auto& row: rows) {
                const auto* first = without_pointers(row.front(), body);
                PatternRow  rest;
                if (matches_everything(first)) {
                    rest.assign(head.size, nullptr);
                } else {
                    const auto own = head_of(first, body, context);
                    if (!own || own->index != head.index) continue;
                    if (const auto* item =
                            std::get_if<CasePattern>(&first->node)) {
                        for (const auto part: item->payload) {
                            rest.push_back(&body[part]);
                        }
                    }
                }
                rest.insert(rest.end(), row.begin() + 1, row.end());
                out.push_back(std::move(rest));
            }
            return out;
        };
        if (!heads.empty() && heads.size() == count) {
            return std::ranges::all_of(heads, [&](const Head& head) {
                return covers_everything(specialize(head),
                                         head.size + width - 1, body, context);
            });
        }

        // Some value has none of the heads, and only a wildcard matches it.
        std::vector<PatternRow> others;
        for (const auto& row: rows) {
            if (matches_everything(without_pointers(row.front(), body))) {
                others.emplace_back(row.begin() + 1, row.end());
            }
        }
        return covers_everything(others, width - 1, body, context);
    }
}  // namespace Z::Mana::Check
