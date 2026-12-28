// Fields, enum members, vari cases and struct literals.

#include <algorithm>
#include <cassert>
#include <ranges>
#include <string>
#include <utility>

#include "BodyChecker.hpp"

namespace Z::Mana::Check {
    ExpressionId BodyChecker::callee(const ZExpression& node) {
        const auto span = m_module.span(*node);
        if (const auto* member = as<Member>(node)) {
            return this->member(*member, span, true);
        }
        if (const auto* path = as<Path>(node)) {
            return this->path(*path, span, true);
        }
        return this->infer(node);
    }

    const NamedType* BodyChecker::named(TypeId type) const {
        return std::get_if<NamedType>(&this->get(type));
    }

    ExpressionId BodyChecker::member(const Member& node, Span span,
                                     bool is_called) {
        auto       object = this->infer(node.get_base());
        const auto type   = m_body[object].type;
        if (this->is_error(object) || this->is_never(type)) return object;

        if (const auto* pointer = this->pointer(type)) {
            // `.` sees through one pointer (K8).
            if (m_inference.kind_of(pointer->pointee) == VariableKind::Any) {
                this->report_unknown(object);
                return this->add_error(span);
            }
            if (this->named(pointer->pointee) != nullptr) {
                object = this->dereference(object, m_body[object].span);
            }
        }
        if (m_inference.kind_of(type) == VariableKind::Any) {
            this->report_unknown(object);
            return this->add_error(span);
        }

        const auto name  = node.get_member();
        const auto text  = std::string(m_module.text(*name));
        const auto where = m_module.span(*name);
        const auto id    = m_context.names.intern(text);
        if (const auto* named = this->named(m_body[object].type)) {
            const auto declaration = named->declaration;
            if (m_context.declarations[declaration.value].syntax == nullptr) {
                if (text == "data" || text == "len") {
                    m_context.report(DiagnosticCode::PrivateField, "S9", where,
                                     "the fields of `str` are private");
                    return this->add_error(span);
                }
            } else {
                const auto* definition =
                    m_module.definition(declaration, *this);
                if (definition == nullptr) return this->add_error(span);
                if (const auto* structure =
                        std::get_if<StructDefinition>(definition)) {
                    const auto& fields = structure->fields;
                    const auto  field  = std::ranges::find(
                        fields, std::optional(id), &Field::name);
                    if (field != fields.end()) {
                        return this->add(
                            FieldExpression{object,
                                            static_cast<std::uint32_t>(
                                                field - fields.begin())},
                            field->type, span, m_body[object].place);
                    }
                }
            }
        }

        const auto what = this->describe(m_body[object].type) +
                          " has no field `" + text + "`";
        if (is_called) {
            m_context.report(DiagnosticCode::Unsupported, "", where,
                             what + ", and methods cannot be checked yet");
        } else {
            m_context.report(DiagnosticCode::UnknownMember, "T-Field", where,
                             what);
        }
        return this->add_error(span);
    }

    std::optional<TypeId> BodyChecker::type_path(const ZExpression& node) {
        if (const auto* primary = as<Primary>(node)) {
            const auto name = primary->get_value();
            if (as<Literal>(name) != nullptr) return std::nullopt;
            const auto  entity = m_module.entity(name);
            const auto* type   = std::get_if<TypeId>(&entity);
            const auto* id     = std::get_if<DeclId>(&entity);
            if (type == nullptr && id == nullptr) return std::nullopt;
            const auto found =
                type != nullptr ? *type : m_module.type_of(*id, *this);
            if (found == m_module.error()) return std::nullopt;
            return found;
        }
        if (const auto* turbofish = as<Turbofish>(node)) {
            if (this->type_path(turbofish->get_base())) {
                this->report_turbofish(*turbofish);
            }
            return std::nullopt;
        }
        if (as<Path>(node) != nullptr) {
            m_module.unsupported(*node, "a path through a module");
        }
        // Anything else was reported when names were resolved.
        return std::nullopt;
    }

    void BodyChecker::report_turbofish(const Turbofish& node) {
        m_context.report(DiagnosticCode::WrongTypeArguments, "T-Turbofish",
                         m_module.span(node),
                         "`" + std::string(m_module.text(*node.get_base())) +
                             "` has no type parameters");
    }

    ExpressionId BodyChecker::turbofish(const Turbofish& node, Span span) {
        if (!this->is_error(this->infer(node.get_base()))) {
            this->report_turbofish(node);
        }
        return this->add_error(span);
    }

    ExpressionId BodyChecker::path(const Path& node, Span span,
                                   bool is_called) {
        const auto type = this->type_path(node.get_base());
        if (!type) return this->add_error(span);

        const auto  name  = node.get_member();
        const auto  text  = std::string(m_module.text(*name));
        const auto  id    = m_context.names.intern(text);
        const auto* named = this->named(*type);
        const bool  is_declared =
            named != nullptr &&
            m_context.declarations[named->declaration.value].syntax != nullptr;
        if (is_declared) {
            const auto  declaration = named->declaration;
            const auto* definition  = m_module.definition(declaration, *this);
            if (definition == nullptr) return this->add_error(span);
            if (const auto* enumeration =
                    std::get_if<EnumDefinition>(definition)) {
                const auto& members = enumeration->members;
                const auto  member =
                    std::ranges::find(members, id, &EnumMember::name);
                if (member != members.end()) {
                    return this->add(
                        EnumMemberExpression{static_cast<std::uint32_t>(
                            member - members.begin())},
                        *type, span);
                }
            }
            if (const auto* variant =
                    std::get_if<VariantDefinition>(definition)) {
                const auto& cases = variant->cases;
                const auto  item =
                    std::ranges::find(cases, id, &VariantCase::name);
                if (item != cases.end()) {
                    return this->constructor(
                        *type, *item,
                        static_cast<std::uint32_t>(item - cases.begin()), span);
                }
            }
        }

        if (is_declared && !is_called) {
            m_context.report(DiagnosticCode::UnknownMember, "T-Ctor",
                             m_module.span(*name),
                             this->describe(*type) +
                                 " has no case or member `" + text + "`");
        } else {
            m_context.report(DiagnosticCode::Unsupported, "", span,
                             "`" + text + "` is not a case of " +
                                 this->describe(*type) +
                                 ", and functions of traits cannot be checked "
                                 "yet");
        }
        return this->add_error(span);
    }

    ExpressionId BodyChecker::constructor(TypeId type, const VariantCase& item,
                                          std::uint32_t index, Span span) {
        switch (item.kind) {
            case PayloadKind::Unit:
                return this->add(VariantLiteral{index, {}}, type, span);
            case PayloadKind::Positional: {
                auto function = type;
                for (const auto& slot: item.payload | std::views::reverse) {
                    function = this->intern(FunctionType{slot.type, function});
                }
                return this->add(ConstructorReference{type, index}, function,
                                 span);
            }
            case PayloadKind::Fields:
                break;
        }
        m_context.report(DiagnosticCode::WrongFields, "K20", span,
                         "this case has fields, so it is built with braces");
        return this->add_error(span);
    }

    std::vector<FieldValue> BodyChecker::field_values(
        const StructLiteral& node, std::span<const Field> fields,
        std::string_view rule) {
        std::vector<FieldValue>          out;
        std::vector<std::optional<Span>> given(fields.size());
        for (const auto& written: node.get_fields()) {
            const auto name  = written->get_name();
            const auto text  = std::string(m_module.text(*name));
            const auto where = m_module.span(*name);
            const auto field = std::ranges::find(
                fields, std::optional(m_context.names.intern(text)),
                &Field::name);
            if (field == fields.end()) {
                m_context.report(DiagnosticCode::UnknownMember,
                                 std::string(rule), where,
                                 "there is no field `" + text + "`");
                this->infer(written->get_value());
                continue;
            }
            const auto index =
                static_cast<std::uint32_t>(field - fields.begin());
            const auto value =
                this->check(written->get_value(), field->type, rule);
            if (given[index]) {
                m_context.report(DiagnosticCode::WrongFields, std::string(rule),
                                 where,
                                 "the field `" + text + "` is given twice",
                                 {{*given[index], "first given here"}});
                continue;
            }
            given[index] = where;
            out.push_back({index, value});
        }

        std::string missing;
        for (std::size_t i = 0; i < fields.size(); ++i) {
            if (given[i] || fields[i].has_default) continue;
            // A field that is declared twice is reported there.
            if (std::ranges::find(fields, fields[i].name, &Field::name) !=
                fields.begin() + static_cast<std::ptrdiff_t>(i)) {
                continue;
            }
            if (!missing.empty()) missing += ", ";
            missing +=
                "`" + std::string(m_context.names.text(*fields[i].name)) + "`";
        }
        if (!missing.empty()) {
            m_context.report(DiagnosticCode::WrongFields, std::string(rule),
                             m_module.span(*node.get_type()),
                             "these fields need a value: " + missing);
        }
        return out;
    }

    ExpressionId BodyChecker::struct_literal(const StructLiteral& node,
                                             Span                 span) {
        // Checks the values also when there is nothing to compare them with.
        const auto fail = [&] {
            for (const auto& field: node.get_fields()) {
                this->infer(field->get_value());
            }
            return this->add_error(span);
        };

        const auto  written = node.get_type();
        const auto* path    = as<Path>(written);
        const auto  type =
            this->type_path(path != nullptr ? path->get_base() : written);
        if (!type) return fail();

        const auto*       named      = this->named(*type);
        const Definition* definition = nullptr;
        if (named != nullptr) {
            const auto declaration = named->declaration;
            if (m_context.declarations[declaration.value].syntax == nullptr &&
                path == nullptr) {
                m_context.report(DiagnosticCode::PrivateField, "S9",
                                 m_module.span(*written),
                                 "the fields of `str` are private, so it "
                                 "cannot be built with a literal");
                return fail();
            }
            definition = m_module.definition(declaration, *this);
            if (definition == nullptr &&
                m_context.declarations[declaration.value].syntax != nullptr) {
                return fail();
            }
        }

        if (path == nullptr) {
            const auto* structure =
                definition != nullptr
                    ? std::get_if<StructDefinition>(definition)
                    : nullptr;
            if (structure == nullptr) {
                m_context.report(DiagnosticCode::WrongFields, "T-Struct",
                                 m_module.span(*written),
                                 this->describe(*type) + " is not a struct");
                return fail();
            }
            auto values =
                this->field_values(node, structure->fields, "T-Struct");
            return this->add(StructExpression{std::move(values)}, *type, span);
        }

        const auto  name    = path->get_member();
        const auto* variant = definition != nullptr
                                  ? std::get_if<VariantDefinition>(definition)
                                  : nullptr;
        if (variant != nullptr) {
            const auto item = std::ranges::find(
                variant->cases, m_context.names.intern(m_module.text(*name)),
                &VariantCase::name);
            if (item != variant->cases.end()) {
                if (item->kind != PayloadKind::Fields) {
                    m_context.report(DiagnosticCode::WrongFields, "K20",
                                     m_module.span(*written),
                                     "this case has no fields");
                    return fail();
                }
                auto values =
                    this->field_values(node, item->payload, "T-VariLit");
                return this->add(
                    VariantLiteral{static_cast<std::uint32_t>(
                                       item - variant->cases.begin()),
                                   std::move(values)},
                    *type, span);
            }
        }
        m_context.report(DiagnosticCode::UnknownMember, "T-VariLit",
                         m_module.span(*name),
                         this->describe(*type) + " has no case `" +
                             std::string(m_module.text(*name)) + "`");
        return fail();
    }

    ExpressionId BodyChecker::field_default(const ZExpression& node,
                                            TypeId             expected) {
        return this->check(node, expected, "T-TypeDecl");
    }
}  // namespace Z::Mana::Check
