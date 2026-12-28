#pragma once

#include <cstdint>

namespace Z::Mana {
    // An id is an index into a table of the Session that made it. Ids of
    // different sessions must not be mixed.

    /// An interned name. See Names::NameTable.
    struct NameId {
        std::uint32_t value;
        bool          operator==(const NameId&) const = default;
    };

    /// An interned type. See Types::TypeTable.
    struct TypeId {
        std::uint32_t value;
        bool          operator==(const TypeId&) const = default;
    };

    /// A declaration of a type, trait, enforce, function or constant.
    struct DeclId {
        std::uint32_t value;
        bool          operator==(const DeclId&) const = default;
    };

    struct PackageId {
        std::uint32_t value;
        bool          operator==(const PackageId&) const = default;
    };
}  // namespace Z::Mana
