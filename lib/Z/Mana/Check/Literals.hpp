#pragma once

#include <Z/Mana/Check/Constant.hpp>
#include <Z/Mana/Types/Type.hpp>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace Z::Mana::Check {
    /// Whether a NUMERIC token is a float.
    [[nodiscard]]
    bool is_float(std::string_view text);

    /// The value of a decimal, hex, octal or binary literal. Nothing if it
    /// does not fit 64 bits, the widest integer type.
    [[nodiscard]]
    std::optional<std::uint64_t> parse_integer(std::string_view text);

    /// The nearest value of the type. Too large a number is infinity.
    [[nodiscard]]
    double parse_float(std::string_view text, Types::FloatKind kind);

    /// The bytes of a STRING or CHAR token, without quotes and with escapes
    /// replaced. The lexer has already rejected unknown escapes.
    [[nodiscard]]
    std::string unescape(std::string_view token);

    /// The width of the type. `isize` and `usize` count as 64 bits, because
    /// Mana is not told the target yet.
    [[nodiscard]]
    int bits_of(Types::IntKind kind);

    /// Whether the type can represent the number (L2, L6).
    [[nodiscard]]
    bool fits(const Integer& value, Types::IntKind kind);
}  // namespace Z::Mana::Check
