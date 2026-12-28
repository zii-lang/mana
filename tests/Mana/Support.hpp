#pragma once

#include <gtest/gtest.h>

#include <Z/Mana/Package.hpp>
#include <Z/Zirsakht/Source/SourceManager.hpp>
#include <string>
#include <utility>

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
}  // namespace Z::Mana::Tests
