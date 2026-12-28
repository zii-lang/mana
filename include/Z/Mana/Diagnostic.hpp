#pragma once

#include <Z/Zaban/Langs/ZLang/Parser.hpp>
#include <Z/Zaban/SourcePosition.hpp>
#include <Z/Zirsakht/Source/SourceId.hpp>
#include <cstdint>
#include <string>
#include <vector>

namespace Z::Mana {
    /// A piece of one source file.
    struct Span {
        Zirsakht::Source::SourceId                           source;
        Zaban::OffsetRange<Zaban::Langs::ZLang::ZOffsetType> range;
    };

    /// Identifies a kind of problem. Each check adds its own codes here.
    enum class DiagnosticCode : std::uint16_t {};

    enum class Severity {
        Error,
        Warning,
    };

    struct Label {
        Span        span;
        std::string message;
    };

    struct Diagnostic {
        DiagnosticCode code;
        Severity       severity;
        /// The name of the rule that the program breaks, such as "O2" or
        /// "T-Assign".
        std::string rule;
        Label       primary;
        /// Other places that explain the problem, such as "moved here".
        std::vector<Label> related;
    };
}  // namespace Z::Mana
