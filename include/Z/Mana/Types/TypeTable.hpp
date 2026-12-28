#pragma once

#include <Z/Mana/Ids.hpp>
#include <Z/Mana/Types/Type.hpp>
#include <cstddef>
#include <unordered_map>
#include <vector>

namespace Z::Mana::Types {
    /// Gives each distinct type one id, so two types are the same exactly when
    /// their ids are equal.
    class TypeTable {
       private:
        struct Hash {
            std::size_t operator()(const Type& type) const noexcept;
        };

        std::unordered_map<Type, TypeId, Hash> m_ids;
        /// Points to the keys of m_ids, which do not move when it grows.
        std::vector<const Type*> m_types;

       public:
        TypeTable() = default;

        // A copy would point into the types of the original.
        TypeTable(const TypeTable&)            = delete;
        TypeTable& operator=(const TypeTable&) = delete;

        /// The ids inside `type` must come from this table.
        TypeId intern(Type type);

        /// Valid for as long as the table is alive, also after more types are
        /// added.
        [[nodiscard]]
        const Type& get(TypeId id) const;
    };
}  // namespace Z::Mana::Types
