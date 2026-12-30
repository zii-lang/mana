#pragma once

#include <Z/Mana/Ids.hpp>
#include <cstdint>
#include <variant>
#include <vector>

namespace Z::Mana::Types {
    enum class IntKind { I8, I16, I32, I64, Isize, U8, U16, U32, U64, Usize };
    enum class FloatKind { F32, F64 };
    enum class Mutability { Mut, Const };

    struct IntType {
        IntKind kind;
        bool    operator==(const IntType&) const = default;
    };

    struct FloatType {
        FloatKind kind;
        bool      operator==(const FloatType&) const = default;
    };

    struct BoolType {
        bool operator==(const BoolType&) const = default;
    };

    struct CharType {
        bool operator==(const CharType&) const = default;
    };

    struct UnitType {
        bool operator==(const UnitType&) const = default;
    };

    struct NeverType {
        bool operator==(const NeverType&) const = default;
    };

    /// `*T` or `const *T`.
    struct PointerType {
        TypeId     pointee;
        Mutability mutability;
        bool       operator==(const PointerType&) const = default;
    };

    /// `T[n]`, with `n` already evaluated (K13).
    struct ArrayType {
        TypeId        element;
        std::uint64_t size;
        bool          operator==(const ArrayType&) const = default;
    };

    /// `A -> B`. A function of several parameters is curried (K1).
    struct FunctionType {
        TypeId parameter;
        TypeId result;
        bool   operator==(const FunctionType&) const = default;
    };

    /// A struct, enum, vari or opaque type. An alias is expanded before it
    /// gets here (K6).
    struct NamedType {
        DeclId declaration;
        /// One for each of Collect::Declaration::type_parameters.
        std::vector<TypeId> arguments;
        bool                operator==(const NamedType&) const = default;
    };

    /// A type parameter, such as `T` in `func<T>(a: T)`. It is equal only to
    /// itself. An index into Context::type_parameters.
    struct ParameterType {
        std::uint32_t parameter;
        bool          operator==(const ParameterType&) const = default;
    };

    /// A type that is not known yet. Exists only while a body is checked, and
    /// has a meaning only for the Types::Inference that made it.
    struct InferenceType {
        std::uint32_t variable;
        bool          operator==(const InferenceType&) const = default;
    };

    /// Stands in for a type that already has a diagnostic.
    struct ErrorType {
        bool operator==(const ErrorType&) const = default;
    };

    using Type =
        std::variant<IntType, FloatType, BoolType, CharType, UnitType,
                     NeverType, PointerType, ArrayType, FunctionType, NamedType,
                     ParameterType, InferenceType, ErrorType>;
}  // namespace Z::Mana::Types
