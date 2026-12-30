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
    enum class DiagnosticCode : std::uint16_t {
        /// Valid Z that Mana cannot check yet.
        Unsupported,

        // Names
        UnknownName,
        /// A local variable of an enclosing function or block, named where
        /// only module-level names are visible.
        HiddenLocal,
        NotAType,
        NotAValue,
        DuplicateDeclaration,
        /// One pattern, condition or parameter list binds a name twice.
        DuplicateBinding,
        /// The two sides of an `or` bind different names.
        MismatchedAlternatives,
        /// A case written without its type, such as `Red` for `Color::Red`.
        UnqualifiedCase,
        ReservedName,
        MisplacedPub,
        MisplacedSelf,

        // Types
        TypeMismatch,
        /// Nothing in the program decides a type.
        UnknownType,
        /// An alias or a constant that is defined through itself.
        CyclicDefinition,
        WrongTypeArguments,
        /// A generic function that is not the value of a `let`.
        MisplacedGeneric,
        /// An operator used on a type that does not have it.
        InvalidOperand,
        LiteralOutOfRange,
        InvalidLiteral,
        MissingInitializer,
        /// A constant is needed, and the expression is not one (K28).
        NotConstant,
        /// A constant expression that would panic at run time (EC2).
        ConstantPanics,
        /// A call with arguments that the function does not take.
        WrongArguments,
        MisplacedJump,
        /// A mistake in the tags of an enum or a vari, or in a list of type
        /// parameters.
        InvalidDeclaration,
        /// A type that contains itself by value.
        InfiniteType,
        /// A value of an opaque type, which has no known size.
        OpaqueValue,
        /// A field, case or member that the type does not have.
        UnknownMember,
        PrivateField,
        /// A literal with missing or repeated fields, or for a type or case
        /// that has none.
        WrongFields,
        /// More half-conditions or parameters than headers.
        MissingHeader,
        /// A warning.
        UnreachableCode,
        /// The operand has to name a memory location.
        NotAPlace,
        /// The place can only be read.
        ReadOnly,
    };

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
        /// "T-Assign". Empty for DiagnosticCode::Unsupported.
        std::string rule;
        Label       primary;
        /// Other places that explain the problem, such as "moved here".
        std::vector<Label> related;
    };
}  // namespace Z::Mana
