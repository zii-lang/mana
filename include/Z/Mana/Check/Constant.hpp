#pragma once

#include <cstdint>
#include <string>
#include <variant>
#include <vector>

namespace Z::Mana::Check {
    /// Any value of any integer type. Zero is not negative.
    struct Integer {
        std::uint64_t magnitude;
        bool          is_negative;
        bool          operator==(const Integer&) const = default;
    };

    struct ConstantValue;

    struct ArrayValue {
        std::vector<ConstantValue> elements;
    };

    struct EnumValue {
        /// An index into EnumDefinition::members.
        std::uint32_t member;
        bool          operator==(const EnumValue&) const = default;
    };

    struct StructValue {
        /// In the order of the declaration.
        std::vector<ConstantValue> fields;
    };

    struct VariantValue {
        /// An index into VariantDefinition::cases.
        std::uint32_t              item;
        std::vector<ConstantValue> payload;
    };

    /// The value of a constant expression (K28). An `f32` is held as the
    /// `double` with the same value, and a `str` as its bytes.
    struct ConstantValue {
        std::variant<Integer, double, bool, char, std::string, ArrayValue,
                     EnumValue, StructValue, VariantValue>
            value;
    };
}  // namespace Z::Mana::Check
