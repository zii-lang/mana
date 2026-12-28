#pragma once

#include <Z/Mana/Collect/Declaration.hpp>
#include <Z/Mana/Diagnostic.hpp>
#include <Z/Mana/Ids.hpp>
#include <Z/Mana/Names/NameTable.hpp>
#include <Z/Mana/Types/Definition.hpp>
#include <Z/Mana/Types/TypeTable.hpp>
#include <string>
#include <unordered_map>
#include <vector>

namespace Z::Mana {
    /// The tables that the packages of a session share. Every stage reads and
    /// extends them.
    struct Context {
        Names::NameTable names;
        Types::TypeTable types;
        /// The types that every file sees without a `use` (U10). They are
        /// built in until the prelude exists as Z source.
        std::unordered_map<NameId, TypeId> prelude;
        std::vector<Collect::Declaration>  declarations;
        /// What the struct, enum, vari and opaque types consist of.
        std::unordered_map<DeclId, Types::Definition> definitions;
        std::vector<Diagnostic>                       diagnostics;

        Context();

        /// Adds an error.
        void report(DiagnosticCode code, std::string rule, Span where,
                    std::string message, std::vector<Label> related = {});

        void warn(DiagnosticCode code, std::string rule, Span where,
                  std::string message);

        /// The type as it is written in source, for messages.
        [[nodiscard]]
        std::string describe(TypeId type) const;
    };
}  // namespace Z::Mana
