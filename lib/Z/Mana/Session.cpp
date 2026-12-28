#include <Z/Mana/Check/Checker.hpp>
#include <Z/Mana/Collect/Resolver.hpp>
#include <Z/Mana/Session.hpp>
#include <algorithm>
#include <cassert>
#include <cstddef>
#include <utility>

namespace Z::Mana {
    PackageId Session::check_package(PackageInput input) {
        assert(std::ranges::all_of(
            input.dependencies, [this](const Dependency& dependency) {
                return dependency.package.value < m_packages.size();
            }));

        const auto id =
            PackageId{static_cast<std::uint32_t>(m_packages.size())};
        auto& package = m_packages.emplace_back(std::move(input));
        if (package.input.main) {
            const auto& file  = *package.input.main;
            const auto  first = m_context.diagnostics.size();

            package.main_names = Collect::resolve_main(file, m_context);
            package.main =
                Check::check_main(file, package.main_names, m_context);

            // Each stage reports in its own order, but a reader expects the
            // order of the source.
            std::ranges::stable_sort(
                m_context.diagnostics.begin() +
                    static_cast<std::ptrdiff_t>(first),
                m_context.diagnostics.end(), {},
                [](const Diagnostic& diagnostic) {
                    return diagnostic.primary.span.range.begin;
                });
        }
        return id;
    }

    const CheckedPackage& Session::package(PackageId id) const {
        assert(id.value < m_packages.size());
        return m_packages[id.value];
    }

    const Collect::Declaration& Session::declaration(DeclId id) const {
        assert(id.value < m_context.declarations.size());
        return m_context.declarations[id.value];
    }

    std::string Session::describe(TypeId type) const {
        return m_context.describe(type);
    }

    std::span<const Diagnostic> Session::diagnostics() const noexcept {
        return m_context.diagnostics;
    }

    const Names::NameTable& Session::names() const noexcept {
        return m_context.names;
    }

    const Types::TypeTable& Session::types() const noexcept {
        return m_context.types;
    }
}  // namespace Z::Mana
