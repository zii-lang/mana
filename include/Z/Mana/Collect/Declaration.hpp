#pragma once

#include <Z/Mana/Diagnostic.hpp>
#include <Z/Mana/Ids.hpp>
#include <Z/Zaban/AST/Declaration.hpp>
#include <Z/Zaban/Langs/ZLang/AST/GenericParameter.hpp>
#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace Z::Mana::Collect {
    enum class DeclKind {
        Type,
        /// A module-level `let x = func…` (K7).
        Function,
        /// A module-level `let const` with a constant initializer (U22).
        Constant,
    };

    struct TypeParameter {
        NameId name;
        /// Owned by the parsed file. nullptr for a built-in declaration.
        const Zaban::AST::ZLang::GenericParameterNode<
            Zaban::Langs::ZLang::ZOffsetType>* syntax;
        /// It has a bound, which cannot be checked yet and was reported. Its
        /// name stands for an ErrorType.
        bool is_error;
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
        /// The type parameters of a struct or a vari, as types. A type inside
        /// a generic function starts with the ones of that function, because
        /// its fields can name them.
        std::vector<TypeId> type_parameters = {};
        /// How many of them belong to the code around the declaration.
        std::size_t outer_parameters = 0;

        /// The ones that are written in the declaration.
        [[nodiscard]]
        std::span<const TypeId> own_parameters() const {
            return std::span(type_parameters).subspan(outer_parameters);
        }
    };
}  // namespace Z::Mana::Collect
