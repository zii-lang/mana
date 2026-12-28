#include <Z/Mana/Names/NameTable.hpp>
#include <cassert>
#include <string>

namespace Z::Mana::Names {
    NameId NameTable::intern(std::string_view name) {
        const auto* string = m_strings.intern(std::string(name));
        const auto  next   = NameId{static_cast<std::uint32_t>(m_names.size())};

        const auto [entry, inserted] = m_ids.try_emplace(string, next);
        if (inserted) {
            m_names.push_back(string);
        }
        return entry->second;
    }

    std::string_view NameTable::text(NameId id) const {
        assert(id.value < m_names.size());
        return *m_names[id.value];
    }
}  // namespace Z::Mana::Names
