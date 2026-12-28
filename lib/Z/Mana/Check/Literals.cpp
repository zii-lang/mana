#include "Literals.hpp"

#include <Z/Mana/Types/Inference.hpp>
#include <algorithm>
#include <cassert>
#include <charconv>
#include <limits>
#include <system_error>

namespace Z::Mana::Check {
    using Types::IntKind;

    namespace {
        /// 16, 8 or 2 for a literal with a prefix, and otherwise 10.
        int base_of(std::string_view text) {
            if (text.size() < 2 || text[0] != '0') return 10;
            switch (text[1]) {
                case 'x':
                case 'X':
                    return 16;
                case 'o':
                case 'O':
                    return 8;
                case 'b':
                case 'B':
                    return 2;
                default:
                    return 10;
            }
        }
    }  // namespace

    /// Mana is not told the target yet, so `isize` and `usize` are checked
    /// as if a pointer had 64 bits.
    constexpr int POINTER_BITS = 64;

    int bits_of(IntKind kind) {
        switch (kind) {
            case IntKind::I8:
            case IntKind::U8:
                return 8;
            case IntKind::I16:
            case IntKind::U16:
                return 16;
            case IntKind::I32:
            case IntKind::U32:
                return 32;
            case IntKind::I64:
            case IntKind::U64:
                return 64;
            case IntKind::Isize:
            case IntKind::Usize:
                return POINTER_BITS;
        }
        return 0;
    }

    bool fits(const Integer& value, IntKind kind) {
        const int  bits = bits_of(kind);
        const auto max =
            std::numeric_limits<std::uint64_t>::max() >> (64 - bits);
        if (!is_signed(kind)) {
            return !value.is_negative && value.magnitude <= max;
        }
        // The most negative value is one further from zero (L6).
        return value.magnitude <= max / 2 + (value.is_negative ? 1 : 0);
    }

    bool is_float(std::string_view text) {
        return base_of(text) == 10 &&
               text.find_first_of(".eE") != std::string_view::npos;
    }

    std::optional<std::uint64_t> parse_integer(std::string_view text) {
        const int base = base_of(text);
        if (base != 10) text.remove_prefix(2);

        std::uint64_t value = 0;
        const auto*   end   = text.data() + text.size();
        const auto [parsed, error] =
            std::from_chars(text.data(), end, value, base);
        if (error == std::errc::result_out_of_range) return std::nullopt;
        assert(error == std::errc{} && parsed == end &&
               "the lexer checks the digits");
        return value;
    }

    namespace {
        /// Whether a literal that is outside the range of its type is too
        /// large, and not too close to zero.
        bool is_huge(std::string_view text) {
            const auto mantissa = text.substr(0, text.find_first_of("eE"));
            const auto first    = mantissa.find_first_of("123456789");
            const auto point    = std::min(mantissa.find('.'), mantissa.size());
            assert(first != std::string_view::npos);

            // The exponent of the first digit that is not zero.
            auto exponent =
                static_cast<long long>(point) - static_cast<long long>(first);
            if (mantissa.size() == text.size()) return exponent > 0;

            auto written = text.substr(mantissa.size() + 1);
            if (written.front() == '-') return false;
            if (written.front() == '+') written.remove_prefix(1);
            long long value       = 0;
            const auto [_, error] = std::from_chars(
                written.data(), written.data() + written.size(), value);
            return error != std::errc{} || value > -exponent;
        }

        template<typename T>
        double parse_as(std::string_view text) {
            T value = 0;
            const auto [_, error] =
                std::from_chars(text.data(), text.data() + text.size(), value);
            if (error == std::errc::result_out_of_range) {
                return is_huge(text) ? std::numeric_limits<double>::infinity()
                                     : 0.0;
            }
            assert(error == std::errc{});
            return value;
        }
    }  // namespace

    double parse_float(std::string_view text, Types::FloatKind kind) {
        return kind == Types::FloatKind::F32 ? parse_as<float>(text)
                                             : parse_as<double>(text);
    }

    std::string unescape(std::string_view token) {
        assert(token.size() >= 2);
        token = token.substr(1, token.size() - 2);

        std::string out;
        out.reserve(token.size());
        for (std::size_t i = 0; i < token.size(); ++i) {
            if (token[i] != '\\') {
                out += token[i];
                continue;
            }
            ++i;
            assert(i < token.size());
            switch (token[i]) {
                case 'n':
                    out += '\n';
                    break;
                case 'r':
                    out += '\r';
                    break;
                case 't':
                    out += '\t';
                    break;
                case '0':
                    out += '\0';
                    break;
                case '\\':
                case '\'':
                case '"':
                    out += token[i];
                    break;
                default:
                    assert(false && "the lexer checks the escapes");
            }
        }
        return out;
    }
}  // namespace Z::Mana::Check
