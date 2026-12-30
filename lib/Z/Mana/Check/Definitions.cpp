// The contents of struct, enum and vari declarations.

#include <algorithm>
#include <cassert>
#include <limits>
#include <string>
#include <unordered_map>
#include <utility>

#include "BodyChecker.hpp"
#include "Literals.hpp"
#include "ModuleChecker.hpp"

namespace Z::Mana::Check {
    namespace {
        /// The next implicit tag (K12). Nothing after the largest number.
        std::optional<Integer> successor(Integer tag) {
            if (tag.is_negative) {
                return Integer{tag.magnitude - 1, tag.magnitude != 1};
            }
            if (tag.magnitude == std::numeric_limits<std::uint64_t>::max()) {
                return std::nullopt;
            }
            return Integer{tag.magnitude + 1, false};
        }

        const Literal* integer_literal(const ZExpression& node) {
            const auto* primary = as<Primary>(node);
            if (primary == nullptr) return nullptr;
            const auto  value   = primary->get_value();
            const auto* literal = as<Literal>(value);
            return literal != nullptr &&
                           literal->get_kind() == LiteralKind::Numeric
                       ? literal
                       : nullptr;
        }
    }  // namespace

    /// Works out the tags of one enum or vari.
    class ModuleChecker::TagReader {
       private:
        ModuleChecker&         m_module;
        TypeId                 m_type;
        std::optional<IntKind> m_kind;
        /// Empty after a mistake, until a tag is written out again.
        std::optional<Integer>                m_next = Integer{0, false};
        std::vector<std::pair<Integer, Span>> m_used;

        std::optional<Integer> written(const ZExpression& node) {
            const auto  span   = m_module.span(*node);
            const auto* prefix = as<Prefix>(node);
            const bool  is_negative =
                prefix != nullptr &&
                prefix->get_operator() == Expr::PrefixOperator::Neg;
            const auto  number  = is_negative ? prefix->get_expr() : node;
            const auto* literal = integer_literal(number);
            const auto  text    = m_module.text(*number);
            if (literal == nullptr || is_float(text)) {
                m_module.m_context.report(
                    DiagnosticCode::InvalidDeclaration, "K12", span,
                    "a tag is written as an integer literal");
                return std::nullopt;
            }
            const auto magnitude = parse_integer(text);
            if (!magnitude) return this->out_of_range(span, is_negative);
            const Integer tag{*magnitude, is_negative && *magnitude != 0};
            if (m_kind && !fits(tag, *m_kind)) {
                return this->out_of_range(span, is_negative);
            }
            return tag;
        }

        std::optional<Integer> out_of_range(Span where, bool is_negative) {
            m_module.m_context.report(DiagnosticCode::LiteralOutOfRange,
                                      is_negative ? "L6" : "L2", where,
                                      "the tag does not fit `" +
                                          m_module.m_context.describe(m_type) +
                                          "`");
            return std::nullopt;
        }

       public:
        TagReader(ModuleChecker& module, const ZAnnotation& type,
                  BodyChecker& body) :
            m_module(module),
            m_type(module.m_context.types.intern(IntType{IntKind::U32})) {
            if (type) m_type = module.type_of(type, body);
            const auto& known = module.m_context.types.get(m_type);
            if (const auto* integer = std::get_if<IntType>(&known)) {
                m_kind = integer->kind;
            } else if (!std::holds_alternative<ErrorType>(known)) {
                module.m_context.report(
                    DiagnosticCode::InvalidDeclaration, "K12",
                    module.span(*type),
                    "the type of the tags must be an integer type, found `" +
                        module.m_context.describe(m_type) + "`");
                m_type = module.error();
            }
        }

        TypeId type() const {
            return m_type;
        }

        std::optional<Integer> read(const ZExpression& node, Span name) {
            std::optional<Integer> tag;
            if (node) {
                tag = this->written(node);
            } else if (m_next && m_kind && !fits(*m_next, *m_kind)) {
                tag = this->out_of_range(name, false);
            } else {
                tag = m_next;
            }
            m_next = tag ? successor(*tag) : std::nullopt;
            if (!tag) return tag;

            const auto same = std::ranges::find(
                m_used, *tag, &std::pair<Integer, Span>::first);
            if (same != m_used.end()) {
                m_module.m_context.report(
                    DiagnosticCode::DuplicateDeclaration, "K12", name,
                    "the tag " + std::string(tag->is_negative ? "-" : "") +
                        std::to_string(tag->magnitude) + " is already used",
                    {{same->second, "used here"}});
            }
            m_used.emplace_back(*tag, name);
            return tag;
        }
    };

    void ModuleChecker::require_distinct(std::span<const NameId> names,
                                         std::span<const Span>   spans) {
        std::unordered_map<NameId, Span> seen;
        for (std::size_t i = 0; i < names.size(); ++i) {
            const auto [first, inserted] = seen.emplace(names[i], spans[i]);
            if (inserted) continue;
            m_context.report(DiagnosticCode::DuplicateDeclaration, "T-TypeDecl",
                             spans[i],
                             "`" + std::string(m_context.names.text(names[i])) +
                                 "` is declared twice in this type",
                             {{first->second, "first declared here"}});
        }
    }

    Definition ModuleChecker::define(const TypeDecl& syntax,
                                     BodyChecker&    checker) {
        const auto body = syntax.get_annotation();

        std::vector<NameId> names;
        std::vector<Span>   spans;
        const auto          name = [&](const ZAtomic& node) {
            names.push_back(m_context.names.intern(this->text(*node)));
            spans.push_back(this->span(*node));
            return names.back();
        };

        if (const auto* structure =
                as<ZAnno::StructAnnotationNode<ZOffsetType>>(body)) {
            StructDefinition out;
            for (const auto& field: structure->get_fields()) {
                const auto id = name(field->get_name());
                out.fields.push_back(
                    {id, this->type_of(field->get_annotation(), checker),
                     spans.back(), field->is_private(),
                     field->get_initializer() != nullptr});
            }
            this->require_distinct(names, spans);
            return out;
        }
        if (const auto* enumeration =
                as<ZAnno::EnumAnnotationNode<ZOffsetType>>(body)) {
            TagReader      tags(*this, enumeration->get_tag_type(), checker);
            EnumDefinition out{tags.type(), {}};
            for (const auto& member: enumeration->get_members()) {
                const auto id = name(member->get_name());
                out.members.push_back(
                    {id, spans.back(),
                     tags.read(member->get_initializer(), spans.back())});
            }
            this->require_distinct(names, spans);
            return out;
        }
        if (const auto* variant =
                as<ZAnno::VariantAnnotationNode<ZOffsetType>>(body)) {
            using Kind = ZAnno::VariantPayloadKind;
            TagReader         tags(*this, variant->get_tag_type(), checker);
            VariantDefinition out{tags.type(), {}};
            for (const auto& item: variant->get_cases()) {
                VariantCase one{name(item->get_name()),
                                spans.back(),
                                tags.read(item->get_tag(), spans.back()),
                                PayloadKind::Unit,
                                {}};
                const bool  has_fields =
                    item->get_payload_kind() == Kind::Fields;
                if (has_fields) one.kind = PayloadKind::Fields;
                if (item->get_payload_kind() == Kind::Positional) {
                    one.kind = PayloadKind::Positional;
                }

                std::vector<NameId> field_names;
                std::vector<Span>   field_spans;
                for (const auto& slot: item->get_payload()) {
                    Field field{std::nullopt,
                                this->type_of(slot->get_annotation(), checker),
                                this->span(*slot->get_annotation()), false,
                                false};
                    if (has_fields) {
                        field.span = this->span(*slot->get_name());
                        field.name = m_context.names.intern(
                            this->text(*slot->get_name()));
                        field_names.push_back(*field.name);
                        field_spans.push_back(field.span);
                    }
                    one.payload.push_back(std::move(field));
                }
                this->require_distinct(field_names, field_spans);
                out.cases.push_back(std::move(one));
            }
            this->require_distinct(names, spans);
            return out;
        }
        return OpaqueDefinition{};
    }

    const Definition* ModuleChecker::definition(DeclId id, BodyChecker& body) {
        const auto known = m_context.definitions.find(id);
        if (known != m_context.definitions.end()) return &known->second;

        const auto& declaration = m_context.declarations[id.value];
        const auto* syntax = dynamic_cast<const TypeDecl*>(declaration.syntax);
        if (syntax == nullptr) return nullptr;  // `str`
        const auto [entry, inserted] = m_defining.emplace(id, false);
        if (!inserted) {
            // The size of an array in it needs a value of the type itself.
            if (!std::exchange(entry->second, true)) {
                m_context.report(
                    DiagnosticCode::CyclicDefinition, "K13", *declaration.span,
                    "the definition of `" +
                        std::string(m_context.names.text(declaration.name)) +
                        "` depends on itself");
            }
            return nullptr;
        }
        this->check_default_arguments(declaration.own_parameters(), body);
        auto definition = this->define(*syntax, body);
        m_defining.erase(id);
        if (const auto* structure =
                std::get_if<StructDefinition>(&definition)) {
            for (std::uint32_t i = 0; i < structure->fields.size(); ++i) {
                if (structure->fields[i].has_default) {
                    m_pending_defaults.emplace_back(id, i);
                }
            }
        }
        return &m_context.definitions.emplace(id, std::move(definition))
                    .first->second;
    }

    void ModuleChecker::declare_types(std::span<const ZStatement> statements,
                                      BodyChecker&                body) {
        std::vector<DeclId> nominal;
        for (const auto& statement: statements) {
            const auto* syntax =
                dynamic_cast<const TypeDecl*>(declaration_in(statement));
            if (syntax == nullptr) continue;
            const auto  id   = std::get<DeclId>(this->entity(syntax->get_id()));
            const auto  type = this->type_of(id, body);
            const auto* named =
                std::get_if<NamedType>(&m_context.types.get(type));
            if (named != nullptr && named->declaration == id) {
                this->definition(id, body);
                nominal.push_back(id);
            }
        }
        for (const auto id: nominal) this->check_size(id);
        this->check_written_types();
    }

    void ModuleChecker::check_size(DeclId id) {
        const auto [state, inserted] = m_has_size.emplace(id, false);
        if (!inserted) return;

        const auto found = m_context.definitions.find(id);
        if (found == m_context.definitions.end()) return;
        if (const auto* structure =
                std::get_if<StructDefinition>(&found->second)) {
            this->check_size(id, structure->fields);
        } else if (const auto* variant =
                       std::get_if<VariantDefinition>(&found->second)) {
            for (const auto& item: variant->cases) {
                this->check_size(id, item.payload);
            }
        }
        m_has_size.at(id) = true;
    }

    void ModuleChecker::check_size(DeclId                 container,
                                   std::span<const Field> fields) {
        for (const auto& field: fields) {
            std::vector<DeclId> stored;
            this->collect_stored(field.type, stored);
            const bool is_infinite =
                std::ranges::any_of(stored, [this](DeclId inner) {
                    this->check_size(inner);
                    // When the size of `inner` is still being worked out, it
                    // contains `container`. A mistake in one of its fields
                    // also gets here.
                    return !m_has_size.at(inner) &&
                           m_context.definitions.contains(inner);
                });
            if (!is_infinite) continue;
            m_context.report(
                DiagnosticCode::InfiniteType, "WF-Size", field.span,
                "`" +
                    std::string(m_context.names.text(
                        m_context.declarations[container.value].name)) +
                    "` contains itself by value, so it has no finite size: "
                    "use a pointer");
        }
    }

    void ModuleChecker::collect_stored(TypeId type, std::vector<DeclId>& out) {
        if (const auto* array =
                std::get_if<ArrayType>(&m_context.types.get(type))) {
            this->collect_stored(array->element, out);
            return;
        }
        const auto* named = std::get_if<NamedType>(&m_context.types.get(type));
        if (named == nullptr) return;
        out.push_back(named->declaration);
        // `box<list>` contains a `list` if a `box<T>` contains a T.
        const auto& parameters =
            m_context.declarations[named->declaration.value].type_parameters;
        for (std::size_t i = 0; i < named->arguments.size(); ++i) {
            if (this->has_demand(named->declaration, parameters[i],
                                 Demand::Size)) {
                this->collect_stored(named->arguments[i], out);
            }
        }
    }

    // ─────────────────────────────────────────────
    // Default values of fields
    // ─────────────────────────────────────────────

    const EvaluationResult& ModuleChecker::default_value(DeclId        type,
                                                         std::uint32_t field) {
        const auto [entry, inserted] =
            m_default_values[type].try_emplace(field, std::nullopt);
        auto& result = entry->second;
        if (result) return *result;

        const auto* syntax = dynamic_cast<const TypeDecl*>(
            m_context.declarations[type.value].syntax);
        const auto node  = as<ZAnno::StructAnnotationNode<ZOffsetType>>(
                               syntax->get_annotation())
                               ->get_fields()[field]
                               ->get_initializer();
        const auto where = this->span(*node);
        if (!inserted) {
            // It is being evaluated further out.
            result = std::unexpected(EvaluationError{
                EvaluationError::Kind::NotConstant, where,
                "this default value is defined through itself"});
            return *result;
        }
        if (!m_names.constant_defaults.contains(node.get())) {
            // It may name functions whose types are not known yet, so it is
            // left to check_defaults().
            result = std::unexpected(
                EvaluationError{EvaluationError::Kind::NotConstant, where,
                                "this default value is not a constant "
                                "expression"});
            return *result;
        }
        this->check_default(type, field, node, true);
        return *result;
    }

    void ModuleChecker::check_default(DeclId type, std::uint32_t field,
                                      const ZExpression& node,
                                      bool               is_constant) {
        const auto expected =
            std::get<StructDefinition>(m_context.definitions.at(type))
                .fields[field]
                .type;
        Inference   inference(m_context.types);
        BodyChecker checker(*this, inference);
        const auto  value = checker.field_default(node, expected);
        checker.settle();
        if (is_constant) {
            auto& result   = m_default_values.at(type).at(field);
            auto  computed = checker.compute(value);
            if (!result) result = std::move(computed);
        }
        m_result.defaults[type].emplace(field,
                                        TypedDefault{checker.take(), value});
    }

    void ModuleChecker::check_defaults() {
        // Checking one can declare more types.
        while (!m_pending_defaults.empty()) {
            const auto [type, field] = m_pending_defaults.back();
            m_pending_defaults.pop_back();
            if (m_result.defaults[type].contains(field)) continue;

            const auto* syntax = dynamic_cast<const TypeDecl*>(
                m_context.declarations[type.value].syntax);
            const auto node = as<ZAnno::StructAnnotationNode<ZOffsetType>>(
                                  syntax->get_annotation())
                                  ->get_fields()[field]
                                  ->get_initializer();
            if (m_names.constant_defaults.contains(node.get())) {
                this->default_value(type, field);
            } else {
                this->check_default(type, field, node, false);
            }
        }
    }
}  // namespace Z::Mana::Check
