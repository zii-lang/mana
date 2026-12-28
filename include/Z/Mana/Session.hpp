#pragma once

#include <Z/Mana/Context.hpp>
#include <Z/Mana/Diagnostic.hpp>
#include <Z/Mana/Ids.hpp>
#include <Z/Mana/Package.hpp>
#include <deque>
#include <span>
#include <string>

namespace Z::Mana {
    /** @brief The entry point of Mana. Owns the tables that packages share.
     *
     * A session is used from one thread.
     */
    class Session {
       private:
        Context m_context;
        /// A deque, so that a CheckedPackage does not move when another
        /// package is added.
        std::deque<CheckedPackage> m_packages;

       public:
        /** @brief Checks one package and keeps it.
         *
         * So far this checks only `main.z`, and only a part of the language.
         * The files of `modules` are stored and not checked.
         *
         * @param input Its dependencies must have been checked by this session
         * before.
         */
        PackageId check_package(PackageInput input);

        /// Valid for as long as the session is alive.
        [[nodiscard]]
        const CheckedPackage& package(PackageId id) const;

        /// Valid until the next call of check_package.
        [[nodiscard]]
        const Collect::Declaration& declaration(DeclId id) const;

        /// The type as it is written in source.
        [[nodiscard]]
        std::string describe(TypeId type) const;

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
