#include <Z/Mana/Session.hpp>
#include <algorithm>
#include <cassert>
#include <utility>

namespace Z::Mana {
    PackageId Session::check_package(PackageInput input) {
        assert(std::ranges::all_of(
            input.dependencies, [this](const Dependency& dependency) {
                return dependency.package.value < m_packages.size();
            }));

        const auto id =
            PackageId{static_cast<std::uint32_t>(m_packages.size())};
        m_packages.push_back(CheckedPackage{std::move(input)});
        return id;
    }

    const CheckedPackage& Session::package(PackageId id) const {
        assert(id.value < m_packages.size());
        return m_packages[id.value];
    }

    std::span<const Diagnostic> Session::diagnostics() const noexcept {
        return m_diagnostics;
    }

    const Names::NameTable& Session::names() const noexcept {
        return m_names;
    }

    const Types::TypeTable& Session::types() const noexcept {
        return m_types;
    }
}  // namespace Z::Mana
