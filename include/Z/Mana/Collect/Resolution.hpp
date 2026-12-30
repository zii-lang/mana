#pragma once

#include <Z/Mana/Context.hpp>
#include <Z/Mana/Diagnostic.hpp>
#include <Z/Mana/Ids.hpp>
#include <Z/Zaban/AST/Atomic.hpp>
#include <Z/Zaban/AST/Expression.hpp>
#include <Z/Zaban/Langs/ZLang/AST/Expressions/FunctionExpression.hpp>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <variant>
#include <vector>

namespace Z::Mana::Collect {
    using NameNode = Zaban::AST::AtomicNode<Zaban::Langs::ZLang::ZOffsetType>;

    /// Stands in for a name that already has a diagnostic.
    struct Unresolved {
        bool operator==(const Unresolved&) const = default;
    };

    using FunctionNode = Zaban::AST::ZLang::Expressions::FunctionExpressionNode<
        Zaban::Langs::ZLang::ZOffsetType>;

    /// What a name refers to. A TypeId is a type of the prelude or a type
    /// parameter.
    using Entity =
        std::variant<Unresolved, DeclId, LocalId, TypeId, PreludeCase>;

    struct Local {
        NameId name;
        Span   span;
        /// Set for a binding on the right of an `or`. It is the same variable
        /// as this one on the left (K4), and the body refers to the left one.
        std::optional<LocalId> same_as;
    };

    /// What the names in one file refer to.
    struct Resolution {
        std::vector<Local> locals;
        /// Holds each name that declares something, and each name that refers
        /// to something by scope. Of a path such as `Color::Red` that is only
        /// the first segment. Members, fields and labels are not here, because
        /// scopes do not decide them.
        std::unordered_map<const NameNode*, Entity> names;
        /// The default values of struct fields that have the form of a constant
        /// expression (K28).
        std::unordered_set<
            const Zaban::AST::ExpressionNode<Zaban::Langs::ZLang::ZOffsetType>*>
            constant_defaults;
        /// The module-level functions that each module-level function names.
        /// Functions that name each other are checked together (K7).
        std::unordered_map<DeclId, std::vector<DeclId>> uses;
        /// The type parameters of each generic function. The ones of a type
        /// are in its Declaration.
        std::unordered_map<const FunctionNode*, std::vector<TypeId>>
            type_parameters;
    };
}  // namespace Z::Mana::Collect
