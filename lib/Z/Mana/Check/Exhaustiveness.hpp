#pragma once

#include <Z/Mana/Check/TypedTree.hpp>
#include <Z/Mana/Context.hpp>
#include <vector>

namespace Z::Mana::Check {
    /// One clause: a pattern for each header, or nullptr for one that it does
    /// not test.
    using PatternRow = std::vector<const Pattern*>;

    /** @brief Whether every combination of values matches one of the rows.
     *
     * This is the usefulness check of Maranget, "Warnings for pattern
     * matching" (JFP 2007), asked of a row of wildcards. Every row has `width`
     * patterns, without mistakes in them.
     */
    [[nodiscard]]
    bool covers_everything(const std::vector<PatternRow>& rows,
                           std::size_t width, const TypedBody& body,
                           const Context& context);
}  // namespace Z::Mana::Check
