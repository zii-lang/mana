#pragma once

#include <Z/Mana/Ids.hpp>
#include <Z/Mana/Types/TypeTable.hpp>
#include <span>
#include <vector>

namespace Z::Mana::Types {
    /** @brief Replaces types without parts, such as type parameters.
     *
     * Each part of `type` that is `from[i]` becomes `to[i]`. All of them are
     * replaced at once, so `to` is not searched again.
     */
    [[nodiscard]]
    TypeId substitute(TypeTable& types, TypeId type,
                      std::span<const TypeId> from, std::span<const TypeId> to);

    /// Adds the parts of the type that have no parts themselves, each one once.
    void collect_leaves(const TypeTable& types, TypeId type,
                        std::vector<TypeId>& out);
}  // namespace Z::Mana::Types
