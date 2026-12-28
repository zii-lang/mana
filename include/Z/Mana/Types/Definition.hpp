#pragma once

#include <Z/Mana/Check/Constant.hpp>
#include <Z/Mana/Diagnostic.hpp>
#include <Z/Mana/Ids.hpp>
#include <optional>
#include <variant>
#include <vector>

namespace Z::Mana::Types {
    /// A field of a struct, or a part of the payload of a vari case.
    struct Field {
        /// Empty for a positional payload. Its label is not part of the type.
        std::optional<NameId> name;
        TypeId                type;
        Span                  span;
        bool                  is_private;
        /// The value is in TypedModule::defaults.
        bool has_default;
    };

    struct StructDefinition {
        std::vector<Field> fields;
    };

    struct EnumMember {
        NameId name;
        Span   span;
        /// Empty after a mistake.
        std::optional<Check::Integer> tag;
    };

    struct EnumDefinition {
        /// The type of the tags (K12).
        TypeId                  tag_type;
        std::vector<EnumMember> members;
    };

    enum class PayloadKind { Unit, Positional, Fields };

    struct VariantCase {
        NameId                        name;
        Span                          span;
        std::optional<Check::Integer> tag;
        PayloadKind                   kind;
        std::vector<Field>            payload;
    };

    struct VariantDefinition {
        TypeId                   tag_type;
        std::vector<VariantCase> cases;
    };

    /// `type N;`.
    struct OpaqueDefinition {};

    /// What a NamedType consists of.
    using Definition = std::variant<StructDefinition, EnumDefinition,
                                    VariantDefinition, OpaqueDefinition>;
}  // namespace Z::Mana::Types
