#include "Literals.hpp"

#include <cassert>
#include <charconv>
#include <system_error>

namespace Z::Mana::Check {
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
