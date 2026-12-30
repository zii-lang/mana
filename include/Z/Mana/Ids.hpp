#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>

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

    /// A variable, a parameter or a name bound by a pattern. Unlike the other
    /// ids, it is an index into the Collect::Resolution of one file.
    struct LocalId {
        std::uint32_t value;
        bool          operator==(const LocalId&) const = default;
    };

    struct PackageId {
        std::uint32_t value;
        bool          operator==(const PackageId&) const = default;
    };
}  // namespace Z::Mana

template<>
struct std::hash<Z::Mana::DeclId> {
    std::size_t operator()(Z::Mana::DeclId id) const noexcept {
        return std::hash<std::uint32_t>{}(id.value);
    }
};

template<>
struct std::hash<Z::Mana::LocalId> {
    std::size_t operator()(Z::Mana::LocalId id) const noexcept {
        return std::hash<std::uint32_t>{}(id.value);
    }
};

template<>
struct std::hash<Z::Mana::NameId> {
    std::size_t operator()(Z::Mana::NameId id) const noexcept {
        return std::hash<std::uint32_t>{}(id.value);
    }
};

template<>
struct std::hash<Z::Mana::TypeId> {
    std::size_t operator()(Z::Mana::TypeId id) const noexcept {
        return std::hash<std::uint32_t>{}(id.value);
    }
};
