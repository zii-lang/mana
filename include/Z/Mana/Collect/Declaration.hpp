#pragma once

#include <Z/Mana/Diagnostic.hpp>
#include <Z/Mana/Ids.hpp>
#include <Z/Zaban/AST/Declaration.hpp>
#include <optional>

namespace Z::Mana::Collect {
    enum class DeclKind {
        Type,
        /// A module-level `let x = func…` (K7).
        Function,
        /// A module-level `let const` with a constant initializer (U22).
        Constant,
    };

    /// Something whose name does not depend on the order of statements. Other
    /// `let`s are locals, also at the top level of `main.z`.
    struct Declaration {
        DeclKind kind;
        NameId   name;
        /// Where the name is written. Empty for a built-in declaration.
        std::optional<Span> span;
        /// Owned by the parsed file. nullptr for a built-in declaration.
        const Zaban::AST::DeclarationNode<Zaban::Langs::ZLang::ZOffsetType>*
            syntax;
    };
}  // namespace Z::Mana::Collect
