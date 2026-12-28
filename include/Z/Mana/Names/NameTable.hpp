#pragma once

#include <Z/Mana/Ids.hpp>
#include <Z/Zirsakht/Memory/StringInterner.hpp>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace Z::Mana::Names {
    /// Gives each distinct name one id, so comparing names compares integers.
    class NameTable {
       private:
        Zirsakht::Memory::StringInterner<>             m_strings;
        std::unordered_map<const std::string*, NameId> m_ids;
        std::vector<const std::string*>                m_names;

       public:
        NameTable() = default;

        // A copy would point into the strings of the original.
        NameTable(const NameTable&)            = delete;
        NameTable& operator=(const NameTable&) = delete;

        NameId intern(std::string_view name);

        /// Valid for as long as the table is alive.
        [[nodiscard]]
        std::string_view text(NameId id) const;
    };
}  // namespace Z::Mana::Names
