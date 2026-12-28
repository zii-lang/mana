#pragma once

#include <gtest/gtest.h>

#include <Z/Mana/Diagnostic.hpp>
#include <Z/Mana/Package.hpp>
#include <Z/Zirsakht/Source/SourceManager.hpp>
#include <algorithm>
#include <cstddef>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace Z::Mana::Tests {
    /// Parses Z source from a string. A syntax error fails the test, because
    /// the driver does not pass such files to Mana.
    inline ParsedFile parse(Zirsakht::Source::SourceManager& sources,
                            std::string                      text,
                            Zaban::Langs::ZLang::FileKind    kind =
                                Zaban::Langs::ZLang::FileKind::Source) {
        Zaban::Langs::ZLang::MapConfigSource config;

        const auto id   = sources.add_memory("test.z", std::move(text));
        auto       file = Zaban::Langs::ZLang::parse_file(
            id, *sources.get_contents(id), kind, config);
        for (const auto& diagnostic: file.diagnostics) {
            ADD_FAILURE() << "syntax error at " << diagnostic.range.begin
                          << ": " << diagnostic.message;
        }
        return file;
    }

    /// A place in the source as "line:text".
    inline std::string locate(const std::string& source, const Span& span) {
        const auto begin = static_cast<std::ptrdiff_t>(span.range.begin);
        const auto line =
            1 + std::count(source.begin(), source.begin() + begin, '\n');
        return std::to_string(line) + ":" +
               source.substr(span.range.begin,
                             span.range.end - span.range.begin);
    }

    /// Diagnostics as "rule line:text".
    using Errors = std::vector<std::string>;

    inline Errors list(const std::string&          source,
                       std::span<const Diagnostic> diagnostics) {
        Errors out;
        for (const auto& diagnostic: diagnostics) {
            out.push_back(diagnostic.rule + " " +
                          locate(source, diagnostic.primary.span));
        }
        return out;
    }
}  // namespace Z::Mana::Tests
