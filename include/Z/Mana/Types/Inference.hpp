#pragma once

#include <Z/Mana/Diagnostic.hpp>
#include <Z/Mana/Ids.hpp>
#include <Z/Mana/Types/TypeTable.hpp>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace Z::Mana::Types {
    /// What an unknown type can turn out to be.
    enum class VariableKind {
        Any,
        /// An integer literal. Defaults to `u32` (L1).
        Integer,
        /// A negative integer literal. Defaults to `i32` (L5).
        SignedInteger,
        /// A float literal. Defaults to `f64` (L3).
        Float,
    };

    [[nodiscard]]
    bool is_signed(IntKind kind) noexcept;

    /// The unknown types of one body, and what is known about them so far.
    class Inference {
       public:
        struct Variable {
            VariableKind          kind;
            std::optional<TypeId> solution;
            /// What to report when nothing decides the type.
            std::string rule;
            Span        origin;
        };

       private:
        TypeTable&            m_types;
        std::vector<Variable> m_variables;

        bool solve(std::uint32_t variable, TypeId type);
        bool occurs(std::uint32_t variable, TypeId type) const;

       public:
        explicit Inference(TypeTable& types);

        TypeId fresh(VariableKind kind, std::string rule, Span origin);

        /// Follows solved variables at the top of the type only.
        [[nodiscard]]
        TypeId resolve(TypeId type) const;

        /// Replaces solved variables everywhere in the type.
        [[nodiscard]]
        TypeId resolve_all(TypeId type) const;

        /// The kind of an unsolved variable, or nothing for any other type.
        [[nodiscard]]
        std::optional<VariableKind> kind_of(TypeId type) const;

        /** @brief Makes two types equal, by solving variables in them.
         *
         * No conversion is applied. An ErrorType is equal to everything.
         * @return false if they cannot be equal.
         */
        bool unify(TypeId a, TypeId b);

        /// Makes every undecided part of the type an ErrorType, because the
        /// type is part of a mistake that has a diagnostic. Literals keep
        /// their defaults.
        void give_up(TypeId type);

        /// Gives literals their default types. Any other variable without a
        /// solution becomes an ErrorType, and is returned to be reported.
        std::vector<Variable> finish();

        /// Forgets all variables. Types that still contain one become invalid.
        void clear();
    };
}  // namespace Z::Mana::Types
