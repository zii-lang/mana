#include <Z/Mana/Context.hpp>
#include <cstddef>
#include <initializer_list>
#include <optional>
#include <type_traits>
#include <utility>
#include <vector>

namespace Z::Mana {
    namespace {
        std::string_view name_of(Types::IntKind kind) {
            using enum Types::IntKind;
            switch (kind) {
                case I8:
                    return "i8";
                case I16:
                    return "i16";
                case I32:
                    return "i32";
                case I64:
                    return "i64";
                case Isize:
                    return "isize";
                case U8:
                    return "u8";
                case U16:
                    return "u16";
                case U32:
                    return "u32";
                case U64:
                    return "u64";
                case Usize:
                    return "usize";
            }
            return "?";
        }
    }  // namespace

    Context::Context() {
        using namespace Types;

        const auto add = [this](std::string_view name, Type type) {
            prelude.emplace(names.intern(name), types.intern(std::move(type)));
        };
        add("i8", IntType{IntKind::I8});
        add("i16", IntType{IntKind::I16});
        add("i32", IntType{IntKind::I32});
        add("i64", IntType{IntKind::I64});
        add("isize", IntType{IntKind::Isize});
        add("u8", IntType{IntKind::U8});
        add("u16", IntType{IntKind::U16});
        add("u32", IntType{IntKind::U32});
        add("u64", IntType{IntKind::U64});
        add("usize", IntType{IntKind::Usize});
        add("f32", FloatType{FloatKind::F32});
        add("f64", FloatType{FloatKind::F64});
        add("bool", BoolType{});
        add("char", CharType{});

        // The type of string literals (S1). The prelude will declare it as a
        // struct with private fields (S8, S9).
        str = DeclId{static_cast<std::uint32_t>(declarations.size())};
        declarations.push_back({.kind   = Collect::DeclKind::Type,
                                .name   = names.intern("str"),
                                .span   = std::nullopt,
                                .syntax = nullptr});
        add("str", NamedType{str, {}});

        // `option` and `result` as the error handling page declares them.
        // Nothing reports a place in them, so their spans are empty.
        const Span nowhere{{}, {0, 0}};
        const auto add_vari =
            [&](std::string_view                        name,
                std::initializer_list<std::string_view> parameters,
                std::initializer_list<
                    std::pair<std::string_view, std::optional<std::size_t>>>
                    cases) {
                const auto id =
                    DeclId{static_cast<std::uint32_t>(declarations.size())};
                std::vector<TypeId> types_of_parameters;
                for (const auto parameter: parameters) {
                    types_of_parameters.push_back(this->add_type_parameter(
                        {names.intern(parameter), nullptr, false}));
                }
                declarations.push_back(
                    {.kind            = Collect::DeclKind::Type,
                     .name            = names.intern(name),
                     .span            = std::nullopt,
                     .syntax          = nullptr,
                     .type_parameters = types_of_parameters});
                add(name, NamedType{id, types_of_parameters});

                VariantDefinition definition{
                    types.intern(IntType{IntKind::U32}), {}};
                for (const auto& [text, payload]: cases) {
                    const auto index =
                        static_cast<std::uint32_t>(definition.cases.size());
                    VariantCase one{names.intern(text),
                                    nowhere,
                                    Check::Integer{index, false},
                                    PayloadKind::Unit,
                                    {}};
                    if (payload) {
                        one.kind = PayloadKind::Positional;
                        one.payload.push_back({std::nullopt,
                                               types_of_parameters[*payload],
                                               nowhere, false, false});
                    }
                    definition.cases.push_back(std::move(one));
                    prelude_cases.emplace(
                        names.intern(text),
                        PreludeCase{prelude.at(names.intern(name)), index});
                }
                definitions.emplace(id, std::move(definition));
                return id;
            };
        option = add_vari("option", {"T"}, {{"Some", 0}, {"None", {}}});
        result = add_vari("result", {"T", "E"}, {{"Ok", 0}, {"Err", 1}});
    }

    TypeId Context::add_type_parameter(Collect::TypeParameter parameter) {
        type_parameters.push_back(parameter);
        return types.intern(Types::ParameterType{
            static_cast<std::uint32_t>(type_parameters.size() - 1)});
    }

    void Context::report(DiagnosticCode code, std::string rule, Span where,
                         std::string message, std::vector<Label> related) {
        diagnostics.push_back({.code     = code,
                               .severity = Severity::Error,
                               .rule     = std::move(rule),
                               .primary  = {where, std::move(message)},
                               .related  = std::move(related)});
    }

    void Context::warn(DiagnosticCode code, std::string rule, Span where,
                       std::string message) {
        this->report(code, std::move(rule), where, std::move(message));
        diagnostics.back().severity = Severity::Warning;
    }

    std::string Context::describe(TypeId id) const {
        using namespace Types;
        return std::visit(
            [this]<typename T>(const T& type) -> std::string {
                if constexpr (std::is_same_v<T, IntType>) {
                    return std::string(name_of(type.kind));
                } else if constexpr (std::is_same_v<T, FloatType>) {
                    return type.kind == FloatKind::F32 ? "f32" : "f64";
                } else if constexpr (std::is_same_v<T, BoolType>) {
                    return "bool";
                } else if constexpr (std::is_same_v<T, CharType>) {
                    return "char";
                } else if constexpr (std::is_same_v<T, UnitType>) {
                    return "unit";
                } else if constexpr (std::is_same_v<T, NeverType>) {
                    return "never";
                } else if constexpr (std::is_same_v<T, PointerType>) {
                    auto pointee = this->describe(type.pointee);
                    if (std::holds_alternative<FunctionType>(
                            types.get(type.pointee))) {
                        pointee = "(" + pointee + ")";
                    }
                    if (std::holds_alternative<PointerType>(
                            types.get(type.pointee))) {
                        pointee = " " + pointee;  // `* *T`
                    }
                    return (type.mutability == Mutability::Const ? "const *"
                                                                 : "*") +
                           pointee;
                } else if constexpr (std::is_same_v<T, ArrayType>) {
                    // `*T[n]` is a pointer to an array, so an array of
                    // pointers needs parentheses.
                    auto        element = this->describe(type.element);
                    const auto& inner   = types.get(type.element);
                    if (std::holds_alternative<PointerType>(inner) ||
                        std::holds_alternative<FunctionType>(inner)) {
                        element = "(" + element + ")";
                    }
                    return element + "[" + std::to_string(type.size) + "]";
                } else if constexpr (std::is_same_v<T, FunctionType>) {
                    auto parameter = this->describe(type.parameter);
                    if (std::holds_alternative<FunctionType>(
                            types.get(type.parameter))) {
                        parameter = "(" + parameter + ")";
                    }
                    return parameter + " -> " + this->describe(type.result);
                } else if constexpr (std::is_same_v<T, NamedType>) {
                    auto out = std::string(
                        names.text(declarations[type.declaration.value].name));
                    if (type.arguments.empty()) return out;
                    out += "<";
                    for (std::size_t i = 0; i < type.arguments.size(); ++i) {
                        if (i > 0) out += ", ";
                        out += this->describe(type.arguments[i]);
                    }
                    return out + ">";
                } else if constexpr (std::is_same_v<T, ParameterType>) {
                    return std::string(
                        names.text(type_parameters[type.parameter].name));
                } else {
                    // An unknown, or a type that was already reported.
                    static_assert(std::is_same_v<T, InferenceType> ||
                                  std::is_same_v<T, ErrorType>);
                    return "_";
                }
            },
            types.get(id));
    }
}  // namespace Z::Mana
