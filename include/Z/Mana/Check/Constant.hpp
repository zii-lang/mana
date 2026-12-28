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

    /// The value of a constant expression (K28). An `f32` is held as the
    /// `double` with the same value, and a `str` as its bytes.
    struct ConstantValue {
        std::variant<Integer, double, bool, char, std::string, ArrayValue>
            value;
    };
}  // namespace Z::Mana::Check
