#include <Z/Mana/Check/Checker.hpp>
#include <Z/Mana/Types/Inference.hpp>
#include <algorithm>
#include <cassert>
#include <cstddef>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "../Syntax.hpp"
#include "Literals.hpp"

namespace Z::Mana::Check {
    namespace {
        using namespace Syntax;
        using namespace Types;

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

        bool fits(const IntegerLiteral& literal, IntKind kind) {
            const int  bits = bits_of(kind);
            const auto max =
                std::numeric_limits<std::uint64_t>::max() >> (64 - bits);
            if (!is_signed(kind)) {
                return !literal.is_negative && literal.magnitude <= max;
            }
            // The most negative value is one further from zero (L6).
            return literal.magnitude <= max / 2 + (literal.is_negative ? 1 : 0);
        }

        /// The types that an operator is defined for.
        enum class OperandClass { Number, Signed, Integer, Bits, Eq, Ord };

        struct OperatorRule {
            std::string_view rule;
            OperandClass     operands;
            /// The result is a `bool`, and not the type of the operands.
            bool is_comparison;
        };

        /// For every operator except `&&`, `||` and `??`.
        OperatorRule rule_of(BinaryOperator op) {
            switch (op) {
                case BinaryOperator::Add:
                case BinaryOperator::Sub:
                case BinaryOperator::Mul:
                case BinaryOperator::Div:
                case BinaryOperator::Mod:
                    return {"T-Arith", OperandClass::Number, false};
                case BinaryOperator::And:
                case BinaryOperator::Or:
                case BinaryOperator::Xor:
                    return {"T-Bit", OperandClass::Bits, false};
                case BinaryOperator::Shl:
                case BinaryOperator::Shr:
                    return {"T-Shift", OperandClass::Integer, false};
                case BinaryOperator::Eq:
                case BinaryOperator::Neq:
                    return {"T-Eq", OperandClass::Eq, true};
                case BinaryOperator::Lt:
                case BinaryOperator::Gt:
                case BinaryOperator::Lte:
                case BinaryOperator::Gte:
                    return {"T-Ord", OperandClass::Ord, true};
                case BinaryOperator::Land:
                case BinaryOperator::Lor:
                case BinaryOperator::Coalesce:
                    break;
            }
            assert(false && "this operator has a rule of its own");
            return {};
        }

        std::optional<BinaryOperator> operation_of(
            Expr::AssignmentOperator op) {
            using enum Expr::AssignmentOperator;
            switch (op) {
                case None:
                    return std::nullopt;
                case Add:
                    return BinaryOperator::Add;
                case Sub:
                    return BinaryOperator::Sub;
                case Mul:
                    return BinaryOperator::Mul;
                case Div:
                    return BinaryOperator::Div;
                case Mod:
                    return BinaryOperator::Mod;
                case Or:
                    return BinaryOperator::Or;
                case And:
                    return BinaryOperator::And;
                case Xor:
                    return BinaryOperator::Xor;
                case Shl:
                    return BinaryOperator::Shl;
                case Shr:
                    return BinaryOperator::Shr;
            }
            return std::nullopt;
        }

        /// What the bodies of one module share.
        class ModuleChecker {
           private:
            const ParsedFile&          m_file;
            const Collect::Resolution& m_names;
            Context&                   m_context;
            TypedModule                m_result;

            /// Empty while the type is being worked out.
            std::unordered_map<DeclId, std::optional<TypeId>> m_types;
            std::unordered_map<DeclId, std::optional<TypeId>> m_constant_types;

            TypeId alias_or_nominal(DeclId id, const TypeDecl& syntax);
            TypeId named_type(
                const ZAnno::NamedAnnotationNode<ZOffsetType>& node);
            std::optional<std::uint64_t> array_size(const ZExpression& node);

           public:
            ModuleChecker(const ParsedFile&          file,
                          const Collect::Resolution& names, Context& context) :
                m_file(file), m_names(names), m_context(context) {
            }

            TypedModule run();

            Context& context() {
                return m_context;
            }

            std::string_view text(const AST::Node<ZOffsetType>& node) const {
                return m_file.text_of(node);
            }

            Span span(const AST::Node<ZOffsetType>& node) const {
                return {m_file.source, node.location()};
            }

            /// What a name refers to. The same variable has one id, also when
            /// both sides of an `or` bind it.
            Collect::Entity entity(const ZAtomic& name) const {
                const auto entity = m_names.names.at(name.get());
                if (const auto* local = std::get_if<LocalId>(&entity)) {
                    if (const auto& same =
                            m_names.locals[local->value].same_as) {
                        return *same;
                    }
                }
                return entity;
            }

            TypeId error() {
                return m_context.types.intern(ErrorType{});
            }

            void unsupported(const AST::Node<ZOffsetType>& node,
                             std::string_view              what) {
                m_context.report(DiagnosticCode::Unsupported, "",
                                 this->span(node),
                                 std::string(what) + " cannot be checked yet");
            }

            /// The type that an annotation stands for. Aliases are expanded
            /// (K6).
            TypeId type_of(const ZAnnotation& node);

            /// The type that a `type` declaration gives its name to.
            TypeId type_of(DeclId type);

            /// Checks the constant if that did not happen yet. `use` is the
            /// place that needs it.
            TypeId type_of_constant(DeclId constant, Span use);
        };

        /// Checks code whose types are inferred together.
        class BodyChecker {
           private:
            /// An operator's demand on the type of its operands. It is checked
            /// when that type is final, and never decides it (K22).
            struct Requirement {
                OperandClass     operands;
                TypeId           type;
                Span             where;
                std::string_view rule;
                std::string_view operation;
            };

            /// A `let` without an initializer.
            struct Uninitialized {
                LocalId local;
                Span    where;
            };

            ModuleChecker&             m_module;
            Context&                   m_context;
            Inference                  m_inference;
            TypedBody                  m_body;
            std::vector<Requirement>   m_requirements;
            std::vector<Uninitialized> m_uninitialized;
            std::vector<LocalId>       m_new_locals;
            /// How many expressions have their final type.
            std::size_t m_settled = 0;

            // ─────────────────────────────────────────────
            // Helpers
            // ─────────────────────────────────────────────

            TypeId intern(Type type) {
                return m_context.types.intern(std::move(type));
            }

            /// The type as far as it is known now.
            const Type& get(TypeId type) const {
                return m_context.types.get(m_inference.resolve(type));
            }

            bool is_error(ExpressionId id) const {
                return std::holds_alternative<ErrorType>(
                    this->get(m_body[id].type));
            }

            ExpressionId add(decltype(Expression::node) node, TypeId type,
                             Span                      span,
                             std::optional<Mutability> place = std::nullopt) {
                m_body.expressions.push_back(
                    {std::move(node), type, place, span});
                return {
                    static_cast<std::uint32_t>(m_body.expressions.size() - 1)};
            }

            ExpressionId add_error(Span span) {
                return this->add(ErrorExpression{}, m_module.error(), span);
            }

            ExpressionId unsupported(const ZExpression& node,
                                     std::string_view   what) {
                m_module.unsupported(*node, what);
                return this->add_error(m_module.span(*node));
            }

            StatementId add_statement(decltype(Statement::node) node,
                                      Span                      span) {
                m_body.statements.push_back({std::move(node), span});
                return {
                    static_cast<std::uint32_t>(m_body.statements.size() - 1)};
            }

            std::string describe(TypeId type) const {
                if (const auto kind = m_inference.kind_of(type)) {
                    switch (*kind) {
                        case VariableKind::Integer:
                            return "an integer";
                        case VariableKind::SignedInteger:
                            return "a signed integer";
                        case VariableKind::Float:
                            return "a float";
                        case VariableKind::Any:
                            return "an unknown type";
                    }
                }
                return "`" + m_context.describe(m_inference.resolve_all(type)) +
                       "`";
            }

            /// Reports that the type has to be known at this point. Inference
            /// does not guess it from the way it is used.
            void report_unknown(ExpressionId id) {
                m_context.report(DiagnosticCode::UnknownType, "T-Let",
                                 m_body[id].span,
                                 "the type must be known here: write a type "
                                 "annotation on the variable");
                // Not a second time when the body is finished.
                m_inference.unify(m_body[id].type, m_module.error());
            }

            void report_mismatch(TypeId actual, TypeId expected,
                                 std::string_view rule, Span where) {
                const auto is_unsigned = [this](TypeId type) {
                    const auto* integer =
                        std::get_if<IntType>(&this->get(type));
                    return integer != nullptr && !is_signed(integer->kind);
                };
                const auto is_negative = [this](TypeId type) {
                    return m_inference.kind_of(type) ==
                           VariableKind::SignedInteger;
                };
                if ((is_negative(actual) && is_unsigned(expected)) ||
                    (is_negative(expected) && is_unsigned(actual))) {
                    m_context.report(
                        DiagnosticCode::TypeMismatch, "L7", where,
                        "a negative number does not fit the unsigned type " +
                            this->describe(is_unsigned(actual) ? actual
                                                               : expected));
                    return;
                }
                m_context.report(DiagnosticCode::TypeMismatch,
                                 std::string(rule), where,
                                 "expected " + this->describe(expected) +
                                     ", found " + this->describe(actual));
            }

            // ─────────────────────────────────────────────
            // Conversions
            // ─────────────────────────────────────────────

            const PointerType* pointer(TypeId type) const {
                return std::get_if<PointerType>(&this->get(type));
            }

            /// Makes the expression have the expected type. Applies T-Const.
            ExpressionId coerce(ExpressionId id, TypeId expected,
                                std::string_view rule) {
                const auto  actual = m_body[id].type;
                const auto  span   = m_body[id].span;
                const auto* from   = this->pointer(actual);
                const auto* to     = this->pointer(expected);
                if (from != nullptr && to != nullptr &&
                    from->mutability == Mutability::Mut &&
                    to->mutability == Mutability::Const) {
                    // Only the outermost pointer converts (M6).
                    if (m_inference.unify(from->pointee, to->pointee)) {
                        return this->add(ConstConversion{id}, expected, span);
                    }
                } else if (m_inference.unify(actual, expected)) {
                    return id;
                }
                this->report_mismatch(actual, expected, rule, span);
                m_inference.give_up(actual);
                m_inference.give_up(expected);
                return this->add_error(span);
            }

            /// Gives all expressions one type, and returns it. If one of them
            /// is a `const *T`, the others can convert to it.
            TypeId join(std::span<ExpressionId> ids, std::string_view rule) {
                assert(!ids.empty());
                const auto read_only =
                    std::ranges::find_if(ids, [this](ExpressionId id) {
                        const auto* type = this->pointer(m_body[id].type);
                        return type != nullptr &&
                               type->mutability == Mutability::Const;
                    });
                const auto type =
                    m_body[read_only != ids.end() ? *read_only : ids.front()]
                        .type;
                for (auto& id: ids) id = this->coerce(id, type, rule);
                return type;
            }

            // ─────────────────────────────────────────────
            // Literals
            // ─────────────────────────────────────────────

            ExpressionId integer(const ZAtomic& literal, bool is_negative,
                                 Span span) {
                const auto magnitude = parse_integer(m_module.text(*literal));
                if (!magnitude) {
                    m_context.report(
                        DiagnosticCode::LiteralOutOfRange,
                        is_negative ? "L6" : "L2", span,
                        "the number does not fit any integer type");
                    return this->add_error(span);
                }
                return this->add(
                    IntegerLiteral{*magnitude, is_negative},
                    m_inference.fresh(is_negative ? VariableKind::SignedInteger
                                                  : VariableKind::Integer,
                                      "L1", span),
                    span);
            }

            ExpressionId literal(const ZAtomic& atomic, const Literal& node) {
                const auto span = m_module.span(*atomic);
                const auto text = m_module.text(*atomic);
                switch (node.get_kind()) {
                    case LiteralKind::Numeric:
                        if (!is_float(text)) {
                            return this->integer(atomic, false, span);
                        }
                        return this->add(
                            FloatLiteral{},
                            m_inference.fresh(VariableKind::Float, "L3", span),
                            span);
                    case LiteralKind::Boolean:
                        return this->add(BoolLiteral{node.get_bool()},
                                         this->intern(BoolType{}), span);
                    case LiteralKind::Char:
                    case LiteralKind::String:
                        return this->text_literal(node.get_kind(), text, span);
                    case LiteralKind::Null: {
                        const auto pointee =
                            m_inference.fresh(VariableKind::Any, "N1", span);
                        return this->add(
                            NullLiteral{},
                            this->intern(PointerType{pointee, Mutability::Mut}),
                            span);
                    }
                    case LiteralKind::Array: {
                        std::vector<ExpressionId> elements;
                        for (const auto& element:
                             node.get<std::vector<ZExpression>>()) {
                            elements.push_back(this->infer(element));
                        }
                        const auto type =
                            elements.empty()
                                ? m_inference.fresh(VariableKind::Any,
                                                    "T-Array", span)
                                : this->join(elements, "T-Array");
                        return this->array(std::move(elements), type, span);
                    }
                    default:
                        assert(false && "Z has no such literal");
                        return this->add_error(span);
                }
            }

            ExpressionId array(std::vector<ExpressionId> elements,
                               TypeId element, Span span) {
                const auto size = elements.size();
                return this->add(ArrayLiteral{std::move(elements)},
                                 this->intern(ArrayType{element, size}), span);
            }

            ExpressionId text_literal(LiteralKind kind, std::string_view text,
                                      Span span) {
                const bool is_char = kind == LiteralKind::Char;
                auto       value   = unescape(text);
                if (!is_char) {
                    const auto str = m_context.names.intern("str");
                    return this->add(StringLiteral{std::move(value)},
                                     m_context.prelude.at(str), span);
                }
                if (value.size() > 1) {
                    m_context.report(
                        DiagnosticCode::InvalidLiteral, "S2", span,
                        "a `char` holds one byte, and this takes " +
                            std::to_string(value.size()));
                    return this->add_error(span);
                }
                return this->add(
                    CharLiteral{value.empty() ? '\0' : value.front()},
                    this->intern(CharType{}), span);
            }

            // ─────────────────────────────────────────────
            // Places
            // ─────────────────────────────────────────────

            ExpressionId name(const ZAtomic& atomic) {
                const auto span   = m_module.span(*atomic);
                const auto entity = m_module.entity(atomic);
                if (const auto* local = std::get_if<LocalId>(&entity)) {
                    const auto& variable = m_body.locals.at(*local);
                    return this->add(LocalReference{*local}, variable.type,
                                     span,
                                     variable.is_const ? Mutability::Const
                                                       : Mutability::Mut);
                }
                if (const auto* id = std::get_if<DeclId>(&entity);
                    id != nullptr && m_context.declarations[id->value].kind ==
                                         Collect::DeclKind::Constant) {
                    return this->add(DeclarationReference{*id},
                                     m_module.type_of_constant(*id, span), span,
                                     Mutability::Const);
                }
                // An unknown name, or a function. Both have a diagnostic.
                return this->add_error(span);
            }

            ExpressionId dereference(ExpressionId pointer, Span span) {
                const auto* type = this->pointer(m_body[pointer].type);
                assert(type != nullptr);
                return this->add(Dereference{pointer}, type->pointee, span,
                                 type->mutability);
            }

            ExpressionId dereference(const Prefix& node, Span span) {
                const auto operand = this->infer(node.get_expr());
                const auto type    = m_body[operand].type;
                if (this->is_error(operand)) return operand;
                if (this->pointer(type) != nullptr) {
                    return this->dereference(operand, span);
                }
                if (m_inference.kind_of(type) == VariableKind::Any) {
                    this->report_unknown(operand);
                } else {
                    m_context.report(
                        DiagnosticCode::InvalidOperand, "P-Deref",
                        m_body[operand].span,
                        "`*>` needs a pointer, found " + this->describe(type));
                }
                return this->add_error(span);
            }

            ExpressionId index(const Index& node, Span span) {
                auto       base  = this->infer(node.expr());
                const auto index = this->check(
                    node.access(), this->intern(IntType{IntKind::Usize}),
                    "P-Index");
                if (this->is_error(base)) return base;

                const auto type = m_body[base].type;
                if (const auto* pointer = this->pointer(type)) {
                    // `[]` sees through one pointer (K8).
                    if (std::holds_alternative<ArrayType>(
                            this->get(pointer->pointee))) {
                        base = this->dereference(base, m_body[base].span);
                    }
                }
                if (const auto* array =
                        std::get_if<ArrayType>(&this->get(m_body[base].type))) {
                    return this->add(IndexExpression{base, index},
                                     array->element, span, m_body[base].place);
                }
                if (m_inference.kind_of(type) == VariableKind::Any) {
                    this->report_unknown(base);
                } else {
                    m_context.report(DiagnosticCode::InvalidOperand, "P-Index",
                                     m_body[base].span,
                                     this->describe(type) +
                                         " cannot be indexed: it is not an "
                                         "array");
                }
                return this->add_error(span);
            }

            ExpressionId address_of(const Prefix& node, Span span) {
                const auto place = this->infer(node.get_expr());
                if (this->is_error(place)) return place;

                const auto mutability = m_body[place].place;
                if (!mutability) {
                    m_context.report(DiagnosticCode::NotAPlace, "K17",
                                     m_body[place].span,
                                     "`&>` needs a variable, or a part of one: "
                                     "a temporary value has no owner to borrow "
                                     "from");
                    return this->add_error(span);
                }
                const bool is_const =
                    node.get_operator() == Expr::PrefixOperator::ConstAddrOf;
                return this->add(
                    AddressOf{place},
                    this->intern(PointerType{
                        m_body[place].type,
                        is_const ? Mutability::Const : *mutability}),
                    span);
            }

            /// Reports a place that cannot be written. `rule` is for an
            /// expression that is no place at all.
            bool require_writable(ExpressionId id, std::string_view rule) {
                const auto& place = m_body[id];
                if (this->is_error(id)) return false;
                if (place.place == Mutability::Mut) return true;
                if (!place.place) {
                    m_context.report(DiagnosticCode::NotAPlace,
                                     std::string(rule), place.span,
                                     "this is a value, not a place that can be "
                                     "written");
                    return false;
                }

                // What makes it read-only is the variable at the root, or the
                // last pointer on the way (M7).
                auto root = id;
                while (const auto* index =
                           std::get_if<IndexExpression>(&m_body[root].node)) {
                    root = index->array;
                }
                const bool through_pointer =
                    std::holds_alternative<Dereference>(m_body[root].node);
                m_context.report(
                    DiagnosticCode::ReadOnly, through_pointer ? "M2" : "M1",
                    place.span,
                    through_pointer
                        ? "nothing can be written through a `const *` pointer"
                        : "this is part of a `let const`, which cannot be "
                          "written");
                return false;
            }

            // ─────────────────────────────────────────────
            // Operators
            // ─────────────────────────────────────────────

            void require(OperandClass operands, TypeId type, Span where,
                         std::string_view rule, std::string_view operation) {
                m_requirements.push_back(
                    {operands, type, where, rule, operation});
            }

            ExpressionId binary(const Binary& node, Span span) {
                const auto op = node.get_op();
                if (op == BinaryOperator::Coalesce) {
                    m_module.unsupported(node, "`??`");
                    return this->add_error(span);
                }
                if (op == BinaryOperator::Land || op == BinaryOperator::Lor) {
                    const auto boolean = this->intern(BoolType{});
                    const auto left =
                        this->check(node.get_left(), boolean, "T-Logic");
                    const auto right =
                        this->check(node.get_right(), boolean, "T-Logic");
                    return this->add(BinaryExpression{op, left, right}, boolean,
                                     span);
                }

                const auto   rule = rule_of(op);
                ExpressionId operands[]{this->infer(node.get_left()),
                                        this->infer(node.get_right())};
                const bool   failed =
                    this->is_error(operands[0]) || this->is_error(operands[1]);
                const auto type = this->join(operands, rule.rule);
                if (!failed && (this->is_error(operands[0]) ||
                                this->is_error(operands[1]))) {
                    // The operands do not agree, so the type is in doubt.
                    return this->add_error(span);
                }
                this->require(rule.operands, type, span, rule.rule,
                              operator_text(op));
                return this->add(
                    BinaryExpression{op, operands[0], operands[1]},
                    rule.is_comparison ? this->intern(BoolType{}) : type, span);
            }

            /// The operator as it is written, for messages.
            static std::string_view operator_text(BinaryOperator op) {
                static constexpr std::string_view names[] = {
                    "*",  "/",  "%",  "+", "-", "<<", ">>", "<",  ">", "<=",
                    ">=", "==", "!=", "&", "^", "|",  "&&", "||", "??"};
                return names[static_cast<int>(op)];
            }

            ExpressionId prefix(const Prefix& node, Span span) {
                using Op = Expr::PrefixOperator;
                switch (node.get_operator()) {
                    case Op::Neg:
                        return this->negate(node, span);
                    case Op::BNeg: {
                        const auto operand = this->infer(node.get_expr());
                        const auto type    = m_body[operand].type;
                        this->require(OperandClass::Integer, type, span,
                                      "T-BitNot", "~");
                        return this->add(
                            UnaryExpression{UnaryOperator::BitNot, operand},
                            type, span);
                    }
                    case Op::LNeg: {
                        const auto boolean = this->intern(BoolType{});
                        const auto operand =
                            this->check(node.get_expr(), boolean, "T-Not");
                        return this->add(
                            UnaryExpression{UnaryOperator::Not, operand},
                            boolean, span);
                    }
                    case Op::AddAdd:
                    case Op::SubSub:
                        return this->increment(
                            node.get_expr(), node.get_operator() == Op::SubSub,
                            true, span);
                    case Op::Deref:
                        return this->dereference(node, span);
                    case Op::AddrOf:
                    case Op::ConstAddrOf:
                        return this->address_of(node, span);
                    case Op::Pos:
                        break;
                }
                assert(false && "Z has no prefix `+`");
                return this->add_error(span);
            }

            ExpressionId negate(const Prefix& node, Span span) {
                // `-` directly before an integer is part of the number (L5).
                if (const auto* primary = as<Primary>(node.get_expr())) {
                    const auto  value   = primary->get_value();
                    const auto* literal = as<Literal>(value);
                    if (literal != nullptr &&
                        literal->get_kind() == LiteralKind::Numeric &&
                        !is_float(m_module.text(*value))) {
                        return this->integer(value, true, span);
                    }
                }
                const auto operand = this->infer(node.get_expr());
                const auto type    = m_body[operand].type;
                this->require(OperandClass::Signed, type, span, "T-Neg", "-");
                return this->add(
                    UnaryExpression{UnaryOperator::Negate, operand}, type,
                    span);
            }

            ExpressionId increment(const ZExpression& operand,
                                   bool is_decrement, bool is_prefix,
                                   Span span) {
                const auto place = this->infer(operand);
                if (!this->require_writable(place, "T-Incr")) {
                    return this->add_error(span);
                }
                const auto type = m_body[place].type;
                this->require(OperandClass::Integer, type, span, "T-Incr",
                              is_decrement ? "--" : "++");
                return this->add(
                    IncrementExpression{place, is_decrement, is_prefix}, type,
                    span);
            }

            ExpressionId assignment(const Assignment& node, Span span) {
                const auto target    = this->infer(node.get_left());
                const auto operation = operation_of(node.get_operation());
                const auto writable  = this->require_writable(
                    target, operation ? "T-CompAssign" : "T-Assign");

                // Only C has assignments with a type on the right.
                const auto right = std::get<ZExpression>(node.get_right());
                const auto type  = m_body[target].type;
                const auto rule =
                    operation ? rule_of(*operation).rule : "T-Assign";
                const auto value = this->check(right, type, rule);
                if (!writable) return this->add_error(span);

                if (operation && !this->is_error(value)) {
                    this->require(rule_of(*operation).operands, type, span,
                                  rule, operator_text(*operation));
                }
                return this->add(AssignmentExpression{target, value, operation},
                                 this->intern(UnitType{}), span);
            }

            // ─────────────────────────────────────────────
            // Expressions
            // ─────────────────────────────────────────────

            ExpressionId infer(const ZExpression& node) {
                const auto span = m_module.span(*node);
                if (const auto* primary = as<Primary>(node)) {
                    const auto value = primary->get_value();
                    if (const auto* literal = as<Literal>(value)) {
                        return this->literal(value, *literal);
                    }
                    return this->name(value);
                }
                if (const auto* group = as<Group>(node)) {
                    return this->infer(group->inner());
                }
                if (const auto* binary = as<Binary>(node)) {
                    return this->binary(*binary, span);
                }
                if (const auto* prefix = as<Prefix>(node)) {
                    return this->prefix(*prefix, span);
                }
                if (const auto* suffix = as<Suffix>(node)) {
                    using Op = Expr::SuffixOperator;
                    switch (suffix->get_operator()) {
                        case Op::AddAdd:
                        case Op::SubSub:
                            return this->increment(
                                suffix->get_expr(),
                                suffix->get_operator() == Op::SubSub, false,
                                span);
                        case Op::Propagate:
                            return this->unsupported(node, "`?`");
                        case Op::Unwrap:
                            return this->unsupported(node, "`!!`");
                    }
                }
                if (const auto* index = as<Index>(node)) {
                    return this->index(*index, span);
                }
                if (const auto* assignment = as<Assignment>(node)) {
                    return this->assignment(*assignment, span);
                }
                if (const auto* function = as<Function>(node)) {
                    // Generics were reported when names were resolved.
                    if (!function->get_generics().empty()) {
                        return this->add_error(span);
                    }
                    return this->unsupported(node, "a function");
                }
                if (as<Call>(node) != nullptr) {
                    return this->unsupported(node, "a call");
                }
                if (as<Member>(node) != nullptr) {
                    return this->unsupported(node, "a field");
                }
                if (as<StructLiteral>(node) != nullptr) {
                    return this->unsupported(node, "a struct literal");
                }
                if (as<Conditional>(node) != nullptr) {
                    return this->unsupported(node, "an `if` or `loop`");
                }
                return this->unsupported(node, "a path");
            }

            /// Checks an expression where its type is known from the outside.
            ExpressionId check(const ZExpression& node, TypeId expected,
                               std::string_view rule) {
                if (const auto* group = as<Group>(node)) {
                    return this->check(group->inner(), expected, rule);
                }
                // Each element is checked against the expected element type, so
                // that T-Const can apply to it.
                if (const auto* primary = as<Primary>(node)) {
                    const auto  value   = primary->get_value();
                    const auto* literal = as<Literal>(value);
                    const auto* array =
                        std::get_if<ArrayType>(&this->get(expected));
                    if (literal != nullptr && array != nullptr &&
                        literal->get_kind() == LiteralKind::Array) {
                        std::vector<ExpressionId> elements;
                        for (const auto& element:
                             literal->get<std::vector<ZExpression>>()) {
                            elements.push_back(this->check(
                                element, array->element, "T-Array"));
                        }
                        return this->coerce(
                            this->array(std::move(elements), array->element,
                                        m_module.span(*node)),
                            expected, rule);
                    }
                }
                return this->coerce(this->infer(node), expected, rule);
            }

            // ─────────────────────────────────────────────
            // Statements
            // ─────────────────────────────────────────────

            std::optional<StatementId> let(const Let& node) {
                const auto name       = node.get_identifier();
                const auto span       = m_module.span(node);
                const bool is_discard = m_module.text(*name) == "_";

                std::optional<TypeId> type;
                if (node.get_annotation()) {
                    type = m_module.type_of(node.get_annotation());
                }

                std::optional<ExpressionId> value;
                if (const auto initializer = node.get_initializer()) {
                    value = type ? this->check(initializer, *type, "T-Let")
                                 : this->infer(initializer);
                    if (!type) type = m_body[*value].type;
                } else if (node.is_const()) {
                    m_context.report(DiagnosticCode::MissingInitializer, "M1",
                                     m_module.span(*name),
                                     "a `let const` needs a value");
                    if (!type) type = m_module.error();
                }

                if (is_discard) {
                    return this->add_statement(LetStatement{{}, value}, span);
                }
                if (!type) {
                    // A later assignment decides it (L8).
                    type = m_inference.fresh(VariableKind::Any, "T-Let",
                                             m_module.span(*name));
                }
                const auto local = std::get<LocalId>(m_module.entity(name));
                m_body.locals.emplace(local,
                                      TypedLocal{*type, node.is_const()});
                m_new_locals.push_back(local);
                if (!value && !node.is_const()) {
                    m_uninitialized.push_back({local, m_module.span(*name)});
                }
                return this->add_statement(LetStatement{local, value}, span);
            }

            // ─────────────────────────────────────────────
            // Checks on final types
            // ─────────────────────────────────────────────

            bool satisfies(const Type& type, OperandClass operands) const {
                const auto* integer   = std::get_if<IntType>(&type);
                const bool  is_float  = std::holds_alternative<FloatType>(type);
                const bool  is_number = integer != nullptr || is_float;
                const bool  is_boolean = std::holds_alternative<BoolType>(type);
                const bool  is_char    = std::holds_alternative<CharType>(type);
                switch (operands) {
                    case OperandClass::Number:
                        return is_number;
                    case OperandClass::Signed:
                        return is_float ||
                               (integer != nullptr && is_signed(integer->kind));
                    case OperandClass::Integer:
                        return integer != nullptr;
                    case OperandClass::Bits:
                        return integer != nullptr || is_boolean;
                    case OperandClass::Ord:
                        return is_number || is_char;
                    case OperandClass::Eq:
                        return is_number || is_char || is_boolean ||
                               std::holds_alternative<PointerType>(type) ||
                               this->is_enum(type);
                }
                return false;
            }

            bool is_enum(const Type& type) const {
                const auto* named = std::get_if<NamedType>(&type);
                if (named == nullptr) return false;
                const auto* syntax = dynamic_cast<const TypeDecl*>(
                    m_context.declarations[named->declaration.value].syntax);
                return syntax != nullptr &&
                       as<ZAnno::EnumAnnotationNode<ZOffsetType>>(
                           syntax->get_annotation()) != nullptr;
            }

            /// Whether a `let` can leave out the value of an array element
            /// (S5).
            bool has_empty_value(TypeId id) const {
                const auto& type = m_context.types.get(id);
                if (const auto* array = std::get_if<ArrayType>(&type)) {
                    return this->has_empty_value(array->element);
                }
                return std::holds_alternative<IntType>(type) ||
                       std::holds_alternative<FloatType>(type) ||
                       std::holds_alternative<CharType>(type) ||
                       std::holds_alternative<BoolType>(type) ||
                       std::holds_alternative<ErrorType>(type);
            }

            void check_requirement(const Requirement& requirement) {
                const auto& type = this->get(requirement.type);
                if (std::holds_alternative<ErrorType>(type) ||
                    this->satisfies(type, requirement.operands)) {
                    return;
                }
                auto message = "`" + std::string(requirement.operation) +
                               "` cannot be used on " +
                               this->describe(requirement.type);
                if (requirement.operands == OperandClass::Signed &&
                    std::holds_alternative<IntType>(type)) {
                    message += ", which is unsigned";
                }
                m_context.report(DiagnosticCode::InvalidOperand,
                                 std::string(requirement.rule),
                                 requirement.where, std::move(message));
            }

            void check_empty(const Uninitialized& let) {
                const auto  type = m_body.locals.at(let.local).type;
                const auto* array =
                    std::get_if<ArrayType>(&m_context.types.get(type));
                if (array == nullptr || this->has_empty_value(array->element)) {
                    return;
                }
                m_context.report(
                    DiagnosticCode::MissingInitializer, "S5", let.where,
                    "this array needs a value, because " +
                        this->describe(array->element) + " has no empty value");
            }

            void check_range(const Expression& expression) {
                const auto* literal =
                    std::get_if<IntegerLiteral>(&expression.node);
                if (literal == nullptr) return;
                const auto* type =
                    std::get_if<IntType>(&this->get(expression.type));
                if (type == nullptr || fits(*literal, type->kind)) return;
                m_context.report(DiagnosticCode::LiteralOutOfRange,
                                 literal->is_negative ? "L6" : "L2",
                                 expression.span,
                                 "the number does not fit " +
                                     this->describe(expression.type));
            }

           public:
            explicit BodyChecker(ModuleChecker& module) :
                m_module(module), m_context(module.context()),
                m_inference(m_context.types) {
            }

            /// Checks the value of a constant.
            ExpressionId constant(const Let& node) {
                if (!node.get_annotation()) {
                    return this->infer(node.get_initializer());
                }
                return this->check(node.get_initializer(),
                                   m_module.type_of(node.get_annotation()),
                                   "T-Let");
            }

            /// Returns nothing for a declaration, which runs nothing.
            std::optional<StatementId> statement(const ZStatement& node) {
                const auto span = m_module.span(*node);
                if (const auto* expression =
                        as<Stmt::ExpressionStatement<ZOffsetType>>(node)) {
                    const auto id = this->infer(expression->get());
                    return this->add_statement(ExpressionStatement{id}, span);
                }
                if (const auto* block =
                        as<Stmt::BlockStatement<ZOffsetType>>(node)) {
                    std::vector<StatementId> statements;
                    std::for_each(
                        block->stmt_begin(), block->stmt_end(),
                        [&](const ZStatement& inner) {
                            if (const auto id = this->statement(inner)) {
                                statements.push_back(*id);
                            }
                        });
                    return this->add_statement(
                        BlockStatement{std::move(statements)}, span);
                }
                if (const auto* declaration = declaration_in(node)) {
                    if (const auto* let =
                            dynamic_cast<const Let*>(declaration)) {
                        return this->let(*let);
                    }
                    if (const auto* type =
                            dynamic_cast<const TypeDecl*>(declaration)) {
                        // Reports a wrong alias also when nothing uses it.
                        m_module.type_of(
                            std::get<DeclId>(m_module.entity(type->get_id())));
                    }
                    return std::nullopt;
                }
                m_module.unsupported(*node, "a jump or a label");
                return std::nullopt;
            }

            /// Decides every type in what was checked since the last call:
            /// applies defaults, runs the checks that need final types, and
            /// removes the unknowns from the tree. Later code cannot change
            /// these types any more.
            void settle() {
                for (const auto& unknown: m_inference.finish()) {
                    m_context.report(DiagnosticCode::UnknownType, unknown.rule,
                                     unknown.origin,
                                     "nothing decides this type: write a type "
                                     "annotation");
                }
                for (const auto& requirement: m_requirements) {
                    this->check_requirement(requirement);
                }
                for (auto& expression:
                     std::span(m_body.expressions).subspan(m_settled)) {
                    expression.type = m_inference.resolve_all(expression.type);
                    this->check_range(expression);
                }
                for (const auto id: m_new_locals) {
                    auto& type = m_body.locals.at(id).type;
                    type       = m_inference.resolve_all(type);
                }
                for (const auto& let: m_uninitialized) this->check_empty(let);

                m_settled = m_body.expressions.size();
                m_requirements.clear();
                m_new_locals.clear();
                m_uninitialized.clear();
                m_inference.clear();
            }

            /// Ends the body. Everything in it must be settled.
            TypedBody take() {
                assert(m_settled == m_body.expressions.size() &&
                       m_new_locals.empty());
                return std::move(m_body);
            }
        };

        // ─────────────────────────────────────────────
        // ModuleChecker
        // ─────────────────────────────────────────────

        TypeId ModuleChecker::type_of(DeclId id) {
            const auto [entry, inserted] = m_types.try_emplace(id);
            if (!inserted) {
                if (entry->second) return *entry->second;
                const auto& declaration = m_context.declarations[id.value];
                m_context.report(
                    DiagnosticCode::CyclicDefinition, "K6", *declaration.span,
                    "the alias `" +
                        std::string(m_context.names.text(declaration.name)) +
                        "` stands for itself");
                entry->second = this->error();
                return *entry->second;
            }
            const auto* syntax = dynamic_cast<const TypeDecl*>(
                m_context.declarations[id.value].syntax);
            assert(syntax != nullptr);
            const auto type = this->alias_or_nominal(id, *syntax);
            // A cycle was reported meanwhile. Keep its error.
            auto& result = m_types.at(id);
            if (!result) result = type;
            return *result;
        }

        TypeId ModuleChecker::alias_or_nominal(DeclId          id,
                                               const TypeDecl& syntax) {
            const auto  body    = syntax.get_annotation();
            const auto  nominal = m_context.types.intern(NamedType{id, {}});
            const auto* structure =
                as<ZAnno::StructAnnotationNode<ZOffsetType>>(body);
            const auto* variant =
                as<ZAnno::VariantAnnotationNode<ZOffsetType>>(body);
            if ((structure != nullptr && !structure->get_generics().empty()) ||
                (variant != nullptr && !variant->get_generics().empty())) {
                return this->error();  // Reported when names were resolved.
            }
            if (body == nullptr || structure != nullptr || variant != nullptr ||
                as<ZAnno::EnumAnnotationNode<ZOffsetType>>(body) != nullptr) {
                return nominal;
            }
            return this->type_of(body);
        }

        TypeId ModuleChecker::type_of(const ZAnnotation& node) {
            auto& types = m_context.types;
            if (const auto* named =
                    as<ZAnno::NamedAnnotationNode<ZOffsetType>>(node)) {
                return this->named_type(*named);
            }
            if (const auto* pointer =
                    as<Anno::PointerAnnotation<ZOffsetType>>(node)) {
                const auto pointee = this->type_of(pointer->get_pointee());
                return types.intern(PointerType{
                    pointee,
                    pointer->is_const() ? Mutability::Const : Mutability::Mut});
            }
            if (const auto* array =
                    as<Anno::ArrayAnnotation<ZOffsetType>>(node)) {
                const auto element = this->type_of(array->get_element());
                const auto size = this->array_size(array->get_num_elements());
                if (!size) return this->error();
                return types.intern(ArrayType{element, *size});
            }
            if (const auto* chain =
                    as<Anno::ChainAnnotation<ZOffsetType>>(node)) {
                const auto parameter = this->type_of(chain->get_from());
                const auto result    = this->type_of(chain->get_to());
                return types.intern(FunctionType{parameter, result});
            }
            this->unsupported(*node, "`..`");
            return this->error();
        }

        TypeId ModuleChecker::named_type(
            const ZAnno::NamedAnnotationNode<ZOffsetType>& node) {
            const auto& first  = node.get_segments().front();
            const auto  entity = this->entity(first.name);
            if (std::holds_alternative<Collect::Unresolved>(entity)) {
                return this->error();
            }
            if (node.get_segments().size() > 1) {
                this->unsupported(node, "a path to a type");
                return this->error();
            }

            const auto* prelude = std::get_if<TypeId>(&entity);
            const auto  type    = prelude != nullptr
                                      ? *prelude
                                      : this->type_of(std::get<DeclId>(entity));
            if (!first.arguments.empty() && type != this->error()) {
                m_context.report(DiagnosticCode::WrongTypeArguments, "WF-Named",
                                 this->span(node),
                                 "`" + std::string(this->text(*first.name)) +
                                     "` has no type parameters");
                return this->error();
            }
            return type;
        }

        std::optional<std::uint64_t> ModuleChecker::array_size(
            const ZExpression& node) {
            const auto* primary = as<Primary>(node);
            if (primary != nullptr) {
                const auto  value   = primary->get_value();
                const auto* literal = as<Literal>(value);
                if (literal != nullptr &&
                    literal->get_kind() == LiteralKind::Numeric &&
                    !is_float(this->text(*value))) {
                    const auto size = parse_integer(this->text(*value));
                    if (size && fits({*size, false}, IntKind::Usize)) {
                        return size;
                    }
                    m_context.report(DiagnosticCode::LiteralOutOfRange, "L2",
                                     this->span(*node),
                                     "the number does not fit `usize`");
                    return std::nullopt;
                }
            }
            this->unsupported(*node, "an array size that is not a number");
            return std::nullopt;
        }

        TypeId ModuleChecker::type_of_constant(DeclId id, Span use) {
            const auto [entry, inserted] = m_constant_types.try_emplace(id);
            if (!inserted) {
                if (!entry->second) {
                    m_context.report(DiagnosticCode::CyclicDefinition, "K28",
                                     use,
                                     "this constant is defined through itself, "
                                     "so it has no value");
                    entry->second = this->error();
                }
                return *entry->second;
            }

            const auto* syntax = dynamic_cast<const Let*>(
                m_context.declarations[id.value].syntax);
            assert(syntax != nullptr);
            BodyChecker checker(*this);
            const auto  value = checker.constant(*syntax);
            checker.settle();
            auto body = checker.take();

            auto& type = m_constant_types.at(id);
            if (!type) type = body[value].type;
            m_result.constants.emplace(
                id, TypedConstant{*type, std::move(body), value});
            return *type;
        }

        TypedModule ModuleChecker::run() {
            BodyChecker main(*this);
            for (const auto& statement: statements_of(m_file)) {
                const auto* let =
                    dynamic_cast<const Let*>(declaration_in(statement));
                if (let != nullptr &&
                    this->text(*let->get_identifier()) != "_") {
                    // A `let` that declares a function or a constant does not
                    // run with the statements.
                    const auto name   = let->get_identifier();
                    const auto entity = this->entity(name);
                    if (const auto* id = std::get_if<DeclId>(&entity)) {
                        if (m_context.declarations[id->value].kind ==
                            Collect::DeclKind::Constant) {
                            this->type_of_constant(*id, this->span(*name));
                        } else if (as<Function>(let->get_initializer())
                                       ->get_generics()
                                       .empty()) {
                            this->unsupported(*name, "a function");
                        }
                        continue;
                    }
                }
                if (const auto id = main.statement(statement)) {
                    m_result.main_statements.push_back(*id);
                }
                // Each statement at the top level decides its own types. Only
                // the code inside a function or a block is solved together.
                main.settle();
            }
            m_result.main = main.take();
            return std::move(m_result);
        }
    }  // namespace

    TypedModule check_main(const ParsedFile&          file,
                           const Collect::Resolution& names, Context& context) {
        return ModuleChecker(file, names, context).run();
    }
}  // namespace Z::Mana::Check
