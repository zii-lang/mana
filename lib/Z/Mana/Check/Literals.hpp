#pragma once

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

    /// The bytes of a STRING or CHAR token, without quotes and with escapes
    /// replaced. The lexer has already rejected unknown escapes.
    [[nodiscard]]
    std::string unescape(std::string_view token);
}  // namespace Z::Mana::Check
