#pragma once

#include <Z/Mana/Collect/Declaration.hpp>
#include <Z/Mana/Diagnostic.hpp>
#include <Z/Mana/Ids.hpp>
#include <Z/Mana/Names/NameTable.hpp>
#include <Z/Mana/Types/Definition.hpp>
#include <Z/Mana/Types/TypeTable.hpp>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace Z::Mana {
    /// A case of a prelude type, which can be written without its type (K15).
    struct PreludeCase {
        /// The type in terms of its own parameters, such as `option<T>`.
        TypeId type;
        /// The index of the case.
        std::uint32_t item;
        bool          operator==(const PreludeCase&) const = default;
    };

    /// The tables that the packages of a session share. Every stage reads and
    /// extends them.
    struct Context {
        Names::NameTable names;
        Types::TypeTable types;
        /// The types that every file sees without a `use` (U10). They are
        /// built in until the prelude exists as Z source.
        /// A generic one is in terms of its own parameters: `option<T>`.
        std::unordered_map<NameId, TypeId>      prelude;
        std::unordered_map<NameId, PreludeCase> prelude_cases;
        std::vector<Collect::Declaration>       declarations;
        std::vector<Collect::TypeParameter>     type_parameters;
        /// What the struct, enum, vari and opaque types consist of.
        std::unordered_map<DeclId, Types::Definition> definitions;
        std::vector<Diagnostic>                       diagnostics;

        // Types with rules of their own.
        DeclId str{};
        DeclId option{};
        DeclId result{};

        Context();

        /// Adds a type parameter, and returns it as a type.
        TypeId add_type_parameter(Collect::TypeParameter parameter);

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
