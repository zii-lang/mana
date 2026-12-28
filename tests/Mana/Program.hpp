#pragma once

#include <Z/Mana/Session.hpp>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

#include "Support.hpp"

namespace Z::Mana::Tests {
    /// Checks `text` as a `main.z`.
    class Program {
       private:
        Zirsakht::Source::SourceManager m_sources;
        std::string                     m_text;
        Session                         m_session;
        PackageId                       m_id{};

       public:
        explicit Program(std::string text) : m_text(std::move(text)) {
            PackageInput input;
            input.name = "app";
            input.main = parse(m_sources, m_text);
            m_id       = m_session.check_package(std::move(input));
        }

        Errors errors() const {
            return list(m_text, m_session.diagnostics());
        }

        const Check::TypedModule& tree() const {
            return m_session.package(m_id).main;
        }

        /// The type of the last variable or constant with this name.
        std::string type(std::string_view name) const {
            const auto& package = m_session.package(m_id);
            std::string out     = "<no such name>";
            for (std::uint32_t i = 0; i < package.main_names.locals.size();
                 ++i) {
                const auto& local = package.main_names.locals[i];
                if (m_session.names().text(local.name) == name) {
                    out = m_session.describe(
                        package.main.main.locals.at(LocalId{i}).type);
                }
            }
            for (const auto& [id, constant]: package.main.constants) {
                if (m_session.names().text(m_session.declaration(id).name) ==
                    name) {
                    out = m_session.describe(constant.type);
                }
            }
            return out;
        }
    };
}  // namespace Z::Mana::Tests
