#pragma once

#include <Z/Mana/Diagnostic.hpp>
#include <Z/Mana/Ids.hpp>
#include <Z/Mana/Names/NameTable.hpp>
#include <Z/Mana/Package.hpp>
#include <Z/Mana/Types/TypeTable.hpp>
#include <deque>
#include <span>
#include <vector>

namespace Z::Mana {
    /** @brief The entry point of Mana. Owns the tables that packages share.
     *
     * A session is used from one thread.
     */
    class Session {
       private:
        Names::NameTable m_names;
        Types::TypeTable m_types;
        /// A deque, so that a CheckedPackage does not move when another
        /// package is added.
        std::deque<CheckedPackage> m_packages;
        std::vector<Diagnostic>    m_diagnostics;

       public:
        /** @brief Checks one package and keeps it.
         *
         * No check exists yet, so this only stores the package.
         *
         * @param input Its dependencies must have been checked by this session
         * before.
         */
        PackageId check_package(PackageInput input);

        /// Valid for as long as the session is alive.
        [[nodiscard]]
        const CheckedPackage& package(PackageId id) const;

        /// The problems found in all packages so far. Valid until the next
        /// call of check_package.
        [[nodiscard]]
        std::span<const Diagnostic> diagnostics() const noexcept;

        [[nodiscard]]
        const Names::NameTable& names() const noexcept;

        [[nodiscard]]
        const Types::TypeTable& types() const noexcept;
    };
}  // namespace Z::Mana
