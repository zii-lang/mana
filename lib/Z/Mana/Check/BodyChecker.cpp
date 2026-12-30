#include "BodyChecker.hpp"

#include <algorithm>
#include <cassert>
#include <utility>

#include "Evaluator.hpp"
#include "Literals.hpp"

namespace Z::Mana::Check {
    namespace {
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
    }  // namespace

    TypeId BodyChecker::intern(Type type) {
        return m_context.types.intern(std::move(type));
    }

    const Type& BodyChecker::get(TypeId type) const {
        return m_context.types.get(m_inference.resolve(type));
    }

    bool BodyChecker::is_error(ExpressionId id) const {
        return std::holds_alternative<ErrorType>(this->get(m_body[id].type));
    }

    ExpressionId BodyChecker::add(decltype(Expression::node) node, TypeId type,
                                  Span span, std::optional<Mutability> place) {
        m_body.expressions.push_back({std::move(node), type, place, span});
        return {static_cast<std::uint32_t>(m_body.expressions.size() - 1)};
    }

    ExpressionId BodyChecker::add_error(Span span) {
        return this->add(ErrorExpression{}, m_module.error(), span);
    }

    ExpressionId BodyChecker::unsupported(const ZExpression& node,
                                          std::string_view   what) {
        m_module.unsupported(*node, what);
        return this->add_error(m_module.span(*node));
    }

    StatementId BodyChecker::add_statement(decltype(Statement::node) node,
                                           TypeId type, Span span) {
        m_body.statements.push_back({std::move(node), span, type});
        return {static_cast<std::uint32_t>(m_body.statements.size() - 1)};
    }

    bool BodyChecker::is_never(TypeId type) const {
        return std::holds_alternative<NeverType>(this->get(type));
    }

    std::string BodyChecker::describe(TypeId type) const {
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
        return "`" + m_context.describe(m_inference.resolve_all(type)) + "`";
    }

    void BodyChecker::report_unknown(ExpressionId id) {
        m_context.report(DiagnosticCode::UnknownType, "T-Let", m_body[id].span,
                         "the type must be known here: write a type "
                         "annotation on the variable");
        // Not a second time when the body is finished.
        m_inference.unify(m_body[id].type, m_module.error());
    }

    void BodyChecker::report_mismatch(TypeId actual, TypeId expected,
                                      std::string_view rule, Span where) {
        const auto is_unsigned = [this](TypeId type) {
            const auto* integer = std::get_if<IntType>(&this->get(type));
            return integer != nullptr && !is_signed(integer->kind);
        };
        const auto is_negative = [this](TypeId type) {
            return m_inference.kind_of(type) == VariableKind::SignedInteger;
        };
        if ((is_negative(actual) && is_unsigned(expected)) ||
            (is_negative(expected) && is_unsigned(actual))) {
            m_context.report(
                DiagnosticCode::TypeMismatch, "L7", where,
                "a negative number does not fit the unsigned type " +
                    this->describe(is_unsigned(actual) ? actual : expected));
            return;
        }
        m_context.report(DiagnosticCode::TypeMismatch, std::string(rule), where,
                         "expected " + this->describe(expected) + ", found " +
                             this->describe(actual));
    }

    const PointerType* BodyChecker::pointer(TypeId type) const {
        return std::get_if<PointerType>(&this->get(type));
    }

    ExpressionId BodyChecker::coerce(ExpressionId id, TypeId expected,
                                     std::string_view rule) {
        const auto actual = m_body[id].type;
        const auto span   = m_body[id].span;
        if (this->is_never(actual)) return id;  // T-Never

        const auto* from = this->pointer(actual);
        const auto* to   = this->pointer(expected);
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

    TypeId BodyChecker::join(std::span<ExpressionId> ids,
                             std::string_view        rule) {
        assert(!ids.empty());
        const auto read_only =
            std::ranges::find_if(ids, [this](ExpressionId id) {
                const auto* type = this->pointer(m_body[id].type);
                return type != nullptr && type->mutability == Mutability::Const;
            });
        auto chosen = read_only;
        if (chosen == ids.end()) {
            chosen = std::ranges::find_if(ids, [this](ExpressionId id) {
                return !this->is_never(m_body[id].type);
            });
        }
        const auto type =
            m_body[chosen != ids.end() ? *chosen : ids.front()].type;
        for (auto& id: ids) id = this->coerce(id, type, rule);
        return type;
    }

    ExpressionId BodyChecker::integer(const ZAtomic& literal, bool is_negative,
                                      Span span) {
        const auto magnitude = parse_integer(m_module.text(*literal));
        if (!magnitude) {
            m_context.report(DiagnosticCode::LiteralOutOfRange,
                             is_negative ? "L6" : "L2", span,
                             "the number does not fit any integer type");
            return this->add_error(span);
        }
        return this->add(
            IntegerLiteral{{*magnitude, is_negative}},
            m_inference.fresh(is_negative ? VariableKind::SignedInteger
                                          : VariableKind::Integer,
                              "L1", span),
            span);
    }

    ExpressionId BodyChecker::literal(const ZAtomic& atomic,
                                      const Literal& node) {
        const auto span = m_module.span(*atomic);
        const auto text = m_module.text(*atomic);
        switch (node.get_kind()) {
            case LiteralKind::Numeric:
                if (!is_float(text)) {
                    return this->integer(atomic, false, span);
                }
                return this->add(
                    FloatLiteral{0},
                    m_inference.fresh(VariableKind::Float, "L3", span), span);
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
                    this->intern(PointerType{pointee, Mutability::Mut}), span);
            }
            case LiteralKind::Array: {
                std::vector<ExpressionId> elements;
                for (const auto& element:
                     node.get<std::vector<ZExpression>>()) {
                    elements.push_back(this->infer(element));
                }
                const auto type =
                    elements.empty()
                        ? m_inference.fresh(VariableKind::Any, "T-Array", span)
                        : this->join(elements, "T-Array");
                return this->array(std::move(elements), type, span);
            }
            default:
                assert(false && "Z has no such literal");
                return this->add_error(span);
        }
    }

    ExpressionId BodyChecker::array(std::vector<ExpressionId> elements,
                                    TypeId element, Span span) {
        const auto size = elements.size();
        return this->add(ArrayLiteral{std::move(elements)},
                         this->intern(ArrayType{element, size}), span);
    }

    ExpressionId BodyChecker::text_literal(LiteralKind      kind,
                                           std::string_view text, Span span) {
        const bool is_char = kind == LiteralKind::Char;
        auto       value   = unescape(text);
        if (!is_char) {
            const auto str = m_context.names.intern("str");
            return this->add(StringLiteral{std::move(value)},
                             m_context.prelude.at(str), span);
        }
        if (value.size() > 1) {
            m_context.report(DiagnosticCode::InvalidLiteral, "S2", span,
                             "a `char` holds one byte, and this takes " +
                                 std::to_string(value.size()));
            return this->add_error(span);
        }
        return this->add(CharLiteral{value.empty() ? '\0' : value.front()},
                         this->intern(CharType{}), span);
    }

    ExpressionId BodyChecker::name(const ZAtomic&   atomic,
                                   const Turbofish* turbofish) {
        const auto span   = m_module.span(*atomic);
        const auto entity = m_module.entity(atomic);
        if (const auto* item = std::get_if<PreludeCase>(&entity)) {
            const auto type = this->prelude_type(*item, span);
            if (turbofish != nullptr) {
                m_inference.give_up(type);
                this->arguments_of({}, turbofish, span);
                return this->add_error(span);
            }
            const auto& variant = std::get<VariantDefinition>(
                *m_module.definition(this->named(type)->declaration, *this));
            return this->constructor(type, variant.cases[item->item],
                                     item->item, span);
        }
        if (const auto* id = std::get_if<DeclId>(&entity);
            id != nullptr && m_context.declarations[id->value].kind ==
                                 Collect::DeclKind::Function) {
            return this->function_name(*id, turbofish, span);
        }

        ExpressionId out{};
        if (const auto* local = std::get_if<LocalId>(&entity)) {
            const auto known = m_body.locals.find(*local);
            if (known == m_body.locals.end()) {
                // A mistake left it without a type.
                return this->add_error(span);
            }
            const auto& variable = known->second;
            if (!variable.type_parameters.empty()) {
                auto arguments = this->arguments_of(variable.type_parameters,
                                                    turbofish, span);
                if (!arguments) return this->add_error(span);
                const auto type = this->instantiate(
                    variable.type, variable.type_parameters, *arguments, span);
                // A generic function is no place (P-Var).
                return this->add(LocalReference{*local, std::move(*arguments)},
                                 type, span);
            }
            out = this->add(
                LocalReference{*local, {}}, variable.type, span,
                variable.is_const ? Mutability::Const : Mutability::Mut);
        } else if (const auto* id = std::get_if<DeclId>(&entity)) {
            assert(m_context.declarations[id->value].kind ==
                   Collect::DeclKind::Constant);
            out = this->add(DeclarationReference{*id, {}},
                            m_module.type_of_constant(*id, span), span,
                            Mutability::Const);
        } else {
            return this->add_error(span);  // Has a diagnostic.
        }
        if (turbofish != nullptr && !this->is_error(out)) {
            this->arguments_of({}, turbofish, span);
            return this->add_error(span);
        }
        return out;
    }

    TypeId BodyChecker::prelude_type(const PreludeCase& item, Span span) {
        const auto& named = std::get<NamedType>(m_context.types.get(item.type));
        return this->fresh_type(
            {item.type,
             m_context.declarations[named.declaration.value].own_parameters()},
            span);
    }

    ExpressionId BodyChecker::dereference(ExpressionId pointer, Span span) {
        const auto* type = this->pointer(m_body[pointer].type);
        assert(type != nullptr);
        return this->add(Dereference{pointer}, type->pointee, span,
                         type->mutability);
    }

    ExpressionId BodyChecker::dereference(const Prefix& node, Span span) {
        const auto operand = this->infer(node.get_expr());
        const auto type    = m_body[operand].type;
        if (this->is_error(operand) || this->is_never(type)) return operand;
        if (this->pointer(type) != nullptr) {
            return this->dereference(operand, span);
        }
        if (m_inference.kind_of(type) == VariableKind::Any) {
            this->report_unknown(operand);
        } else {
            m_context.report(
                DiagnosticCode::InvalidOperand, "P-Deref", m_body[operand].span,
                "`*>` needs a pointer, found " + this->describe(type));
        }
        return this->add_error(span);
    }

    ExpressionId BodyChecker::index(const Index& node, Span span) {
        auto       base  = this->infer(node.expr());
        const auto index = this->check(
            node.access(), this->intern(IntType{IntKind::Usize}), "P-Index");
        const auto type = m_body[base].type;
        if (this->is_error(base) || this->is_never(type)) return base;

        if (const auto* pointer = this->pointer(type)) {
            // `[]` sees through one pointer (K8).
            if (std::holds_alternative<ArrayType>(
                    this->get(pointer->pointee))) {
                base = this->dereference(base, m_body[base].span);
            }
        }
        if (const auto* array =
                std::get_if<ArrayType>(&this->get(m_body[base].type))) {
            return this->add(IndexExpression{base, index}, array->element, span,
                             m_body[base].place);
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

    ExpressionId BodyChecker::address_of(const Prefix& node, Span span) {
        const auto place = this->infer(node.get_expr());
        if (this->is_error(place)) return place;

        const auto mutability = m_body[place].place;
        if (!mutability) {
            m_context.report(DiagnosticCode::NotAPlace, "K17",
                             m_body[place].span,
                             "`&>` needs a variable, or a part of one: "
                             "a temporary value has no owner to borrow "
                             "from");
            m_inference.give_up(m_body[place].type);
            return this->add_error(span);
        }
        const bool is_const =
            node.get_operator() == Expr::PrefixOperator::ConstAddrOf;
        return this->add(AddressOf{place},
                         this->intern(PointerType{
                             m_body[place].type,
                             is_const ? Mutability::Const : *mutability}),
                         span);
    }

    bool BodyChecker::require_writable(ExpressionId id, std::string_view rule) {
        const auto& place = m_body[id];
        if (this->is_error(id)) return false;
        if (place.place == Mutability::Mut) return true;
        if (!place.place) {
            m_context.report(DiagnosticCode::NotAPlace, std::string(rule),
                             place.span,
                             "this is a value, not a place that can be "
                             "written");
            return false;
        }

        // What makes it read-only is the variable at the root, or the
        // last pointer on the way (M7).
        auto root = id;
        while (true) {
            const auto& node = m_body[root].node;
            if (const auto* index = std::get_if<IndexExpression>(&node)) {
                root = index->array;
            } else if (const auto* field =
                           std::get_if<FieldExpression>(&node)) {
                root = field->object;
            } else {
                break;
            }
        }
        const bool through_pointer =
            std::holds_alternative<Dereference>(m_body[root].node);
        m_context.report(
            DiagnosticCode::ReadOnly, through_pointer ? "M2" : "M1", place.span,
            through_pointer
                ? "nothing can be written through a `const *` pointer"
                : "this is part of a `let const`, which cannot be "
                  "written");
        return false;
    }

    void BodyChecker::require(OperandClass operands, TypeId type, Span where,
                              std::string_view rule,
                              std::string_view operation) {
        m_requirements.push_back({operands, type, where, rule, operation});
    }

    ExpressionId BodyChecker::binary(const Binary& node, Span span) {
        const auto op = node.get_op();
        if (op == BinaryOperator::Coalesce) {
            return this->coalesce(node, span);
        }
        if (op == BinaryOperator::Land || op == BinaryOperator::Lor) {
            const auto boolean = this->intern(BoolType{});
            const auto left = this->check(node.get_left(), boolean, "T-Logic");
            const auto right =
                this->check(node.get_right(), boolean, "T-Logic");
            return this->add(BinaryExpression{op, left, right}, boolean, span);
        }

        const auto left = this->infer(node.get_left());
        return this->apply(op, left, this->infer(node.get_right()), span);
    }

    ExpressionId BodyChecker::apply(BinaryOperator op, ExpressionId left,
                                    ExpressionId right, Span span) {
        const auto   rule = rule_of(op);
        ExpressionId operands[]{left, right};
        const bool   failed =
            this->is_error(operands[0]) || this->is_error(operands[1]);
        const auto type = this->join(operands, rule.rule);
        if (!failed &&
            (this->is_error(operands[0]) || this->is_error(operands[1]))) {
            // The operands do not agree, so the type is in doubt.
            return this->add_error(span);
        }
        this->require(rule.operands, type, span, rule.rule, operator_text(op));
        return this->add(BinaryExpression{op, operands[0], operands[1]},
                         rule.is_comparison ? this->intern(BoolType{}) : type,
                         span);
    }

    std::string_view BodyChecker::operator_text(BinaryOperator op) {
        static constexpr std::string_view names[] = {
            "*",  "/",  "%",  "+", "-", "<<", ">>", "<",  ">", "<=",
            ">=", "==", "!=", "&", "^", "|",  "&&", "||", "??"};
        return names[static_cast<int>(op)];
    }

    ExpressionId BodyChecker::prefix(const Prefix& node, Span span) {
        using Op = Expr::PrefixOperator;
        switch (node.get_operator()) {
            case Op::Neg:
                return this->negate(node, span);
            case Op::BNeg: {
                const auto operand = this->infer(node.get_expr());
                const auto type    = m_body[operand].type;
                this->require(OperandClass::Integer, type, span, "T-BitNot",
                              "~");
                return this->add(
                    UnaryExpression{UnaryOperator::BitNot, operand}, type,
                    span);
            }
            case Op::LNeg: {
                const auto boolean = this->intern(BoolType{});
                const auto operand =
                    this->check(node.get_expr(), boolean, "T-Not");
                return this->add(UnaryExpression{UnaryOperator::Not, operand},
                                 boolean, span);
            }
            case Op::AddAdd:
            case Op::SubSub:
                return this->increment(node.get_expr(),
                                       node.get_operator() == Op::SubSub, true,
                                       span);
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

    ExpressionId BodyChecker::negate(const Prefix& node, Span span) {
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
        return this->add(UnaryExpression{UnaryOperator::Negate, operand}, type,
                         span);
    }

    ExpressionId BodyChecker::increment(const ZExpression& operand,
                                        bool is_decrement, bool is_prefix,
                                        Span span) {
        const auto place = this->infer(operand);
        if (!this->require_writable(place, "T-Incr")) {
            return this->add_error(span);
        }
        const auto type = m_body[place].type;
        this->require(OperandClass::Integer, type, span, "T-Incr",
                      is_decrement ? "--" : "++");
        return this->add(IncrementExpression{place, is_decrement, is_prefix},
                         type, span);
    }

    ExpressionId BodyChecker::assignment(const Assignment& node, Span span) {
        const auto target    = this->infer(node.get_left());
        const auto operation = operation_of(node.get_operation());
        const auto writable  = this->require_writable(
            target, operation ? "T-CompAssign" : "T-Assign");

        // Only C has assignments with a type on the right.
        const auto right = std::get<ZExpression>(node.get_right());
        const auto type  = m_body[target].type;
        const auto rule  = operation ? rule_of(*operation).rule : "T-Assign";
        const auto value = this->check(right, type, rule);
        if (!writable) return this->add_error(span);

        if (operation && !this->is_error(value)) {
            this->require(rule_of(*operation).operands, type, span, rule,
                          operator_text(*operation));
        }
        return this->add(AssignmentExpression{target, value, operation},
                         this->intern(UnitType{}), span);
    }

    ExpressionId BodyChecker::infer(const ZExpression& node) {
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
                    return this->increment(suffix->get_expr(),
                                           suffix->get_operator() == Op::SubSub,
                                           false, span);
                case Op::Propagate:
                    return this->propagate(*suffix, span);
                case Op::Unwrap:
                    return this->unwrap(*suffix, span);
            }
        }
        if (const auto* index = as<Index>(node)) {
            return this->index(*index, span);
        }
        if (const auto* assignment = as<Assignment>(node)) {
            return this->assignment(*assignment, span);
        }
        if (const auto* function = as<Function>(node)) {
            if (!m_module.type_parameters(*function).empty()) {
                return this->misplaced_generic(*function);
            }
            return this->function(*function,
                                  this->signature(*function, std::nullopt));
        }
        if (const auto* call = as<Call>(node)) {
            const auto function = this->callee(call->get_callee());
            return this->call(
                function, std::span(call->arg_begin(), call->arg_end()), span);
        }
        if (const auto* member = as<Member>(node)) {
            return this->member(*member, span, false);
        }
        if (const auto* literal = as<StructLiteral>(node)) {
            return this->struct_literal(*literal, span, std::nullopt);
        }
        if (const auto* conditional = as<Conditional>(node)) {
            return this->conditional(*conditional, span, std::nullopt);
        }
        if (const auto* turbofish = as<Turbofish>(node)) {
            return this->turbofish(*turbofish, span);
        }
        const auto* path = as<Path>(node);
        assert(path != nullptr);
        return this->path(*path, span, false);
    }

    ExpressionId BodyChecker::check(const ZExpression& node, TypeId expected,
                                    std::string_view rule) {
        if (const auto* group = as<Group>(node)) {
            return this->check(group->inner(), expected, rule);
        }
        if (const auto* conditional = as<Conditional>(node)) {
            return this->coerce(
                this->conditional(*conditional, m_module.span(*node),
                                  Expected{expected, rule}),
                expected, rule);
        }
        if (const auto* function = as<Function>(node);
            function != nullptr &&
            m_module.type_parameters(*function).empty()) {
            return this->coerce(
                this->function(*function, this->signature(*function, expected)),
                expected, rule);
        }
        if (const auto* call = as<Call>(node)) {
            const auto callee = this->callee(call->get_callee());
            return this->coerce(
                this->call(callee,
                           std::span(call->arg_begin(), call->arg_end()),
                           m_module.span(*node), Expected{expected, rule}),
                expected, rule);
        }
        if (const auto* literal = as<StructLiteral>(node)) {
            return this->coerce(
                this->struct_literal(*literal, m_module.span(*node),
                                     Expected{expected, rule}),
                expected, rule);
        }
        // Each element is checked against the expected element type, so
        // that T-Const can apply to it.
        if (const auto* primary = as<Primary>(node)) {
            const auto  value   = primary->get_value();
            const auto* literal = as<Literal>(value);
            const auto* array   = std::get_if<ArrayType>(&this->get(expected));
            if (literal != nullptr && array != nullptr &&
                literal->get_kind() == LiteralKind::Array) {
                std::vector<ExpressionId> elements;
                for (const auto& element:
                     literal->get<std::vector<ZExpression>>()) {
                    elements.push_back(
                        this->check(element, array->element, "T-Array"));
                }
                return this->coerce(
                    this->array(std::move(elements), array->element,
                                m_module.span(*node)),
                    expected, rule);
            }
        }
        return this->coerce(this->infer(node), expected, rule);
    }

    bool BodyChecker::satisfies(const Type& type, OperandClass operands) const {
        if (std::holds_alternative<NeverType>(type)) return true;  // T-Never
        const auto* integer    = std::get_if<IntType>(&type);
        const bool  is_float   = std::holds_alternative<FloatType>(type);
        const bool  is_number  = integer != nullptr || is_float;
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

    bool BodyChecker::is_enum(const Type& type) const {
        const auto* named = std::get_if<NamedType>(&type);
        if (named == nullptr) return false;
        const auto definition = m_context.definitions.find(named->declaration);
        return definition != m_context.definitions.end() &&
               std::holds_alternative<EnumDefinition>(definition->second);
    }

    bool BodyChecker::has_empty_value(TypeId id) const {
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

    void BodyChecker::check_requirement(const Requirement& requirement) {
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
                         std::string(requirement.rule), requirement.where,
                         std::move(message));
    }

    void BodyChecker::check_empty(const Uninitialized& let) {
        const auto  type  = m_body.locals.at(let.local).type;
        const auto* array = std::get_if<ArrayType>(&m_context.types.get(type));
        if (array == nullptr || this->has_empty_value(array->element)) {
            return;
        }
        m_context.report(DiagnosticCode::MissingInitializer, "S5", let.where,
                         "this array needs a value, because " +
                             this->describe(array->element) +
                             " has no empty value");
    }

    void BodyChecker::finish_literal(Expression& expression) {
        const auto& type = this->get(expression.type);
        if (auto* real = std::get_if<FloatLiteral>(&expression.node)) {
            if (const auto* kind = std::get_if<FloatType>(&type)) {
                real->value =
                    parse_float(m_module.text(expression.span), kind->kind);
            }
            return;
        }
        const auto* literal = std::get_if<IntegerLiteral>(&expression.node);
        const auto* integer = std::get_if<IntType>(&type);
        if (literal == nullptr || integer == nullptr ||
            fits(literal->value, integer->kind)) {
            return;
        }
        m_context.report(
            DiagnosticCode::LiteralOutOfRange,
            literal->value.is_negative ? "L6" : "L2", expression.span,
            "the number does not fit " + this->describe(expression.type));
    }

    EvaluationResult BodyChecker::compute(ExpressionId id) {
        const auto type_of = [this](TypeId type) -> const Type& {
            // Sizes are computed before the types of the body are final, but
            // a literal can only have its default when nothing decided it yet.
            switch (m_inference.kind_of(type).value_or(VariableKind::Any)) {
                case VariableKind::Integer:
                    return this->get(this->intern(IntType{IntKind::U32}));
                case VariableKind::SignedInteger:
                    return this->get(this->intern(IntType{IntKind::I32}));
                case VariableKind::Float:
                    return this->get(this->intern(FloatType{FloatKind::F64}));
                case VariableKind::Any:
                    break;
            }
            return this->get(type);
        };
        const auto initializer =
            [this](LocalId local) -> std::optional<ExpressionId> {
            const auto found = m_const_initializers.find(local);
            if (found == m_const_initializers.end()) return std::nullopt;
            return found->second;
        };

        Evaluator evaluator(
            {m_body, type_of,
             [this](DeclId constant) { return m_module.value_of(constant); },
             initializer,
             [this](DeclId type) { return m_module.definition(type, *this); },
             [this](DeclId type, std::uint32_t field) {
                 return m_module.default_value(type, field);
             }});
        return evaluator.evaluate(id);
    }

    std::optional<ConstantValue> BodyChecker::evaluate(ExpressionId     id,
                                                       std::string_view rule) {
        auto result = this->compute(id);
        if (result) return std::move(*result);

        const auto& error = result.error();
        switch (error.kind) {
            case EvaluationError::Kind::NotConstant:
                m_context.report(DiagnosticCode::NotConstant, std::string(rule),
                                 error.where, error.message);
                break;
            case EvaluationError::Kind::Panics:
                m_context.report(DiagnosticCode::ConstantPanics, "K28",
                                 error.where, error.message);
                break;
            case EvaluationError::Kind::Reported:
                break;
        }
        return std::nullopt;
    }

    std::optional<std::uint64_t> BodyChecker::array_size(
        const ZExpression& node) {
        const auto id =
            this->check(node, this->intern(IntType{IntKind::Usize}), "K13");
        const auto value = this->evaluate(id, "K13");
        if (!value) return std::nullopt;
        return std::get<Integer>(value->value).magnitude;
    }

    BodyChecker::BodyChecker(ModuleChecker& module, Inference& inference,
                             std::optional<DeclId> function) :
        m_module(module), m_context(module.context()), m_inference(inference),
        m_function(function) {
    }

    ExpressionId BodyChecker::constant(const Let&            node,
                                       std::optional<TypeId> annotation) {
        return annotation
                   ? this->check(node.get_initializer(), *annotation, "T-Let")
                   : this->infer(node.get_initializer());
    }

    const Inference& BodyChecker::inference() const {
        return m_inference;
    }

    void BodyChecker::settle() {
        BodyChecker* self = this;
        settle(m_inference, std::span(&self, 1));
    }

    void BodyChecker::settle(Inference&                    inference,
                             std::span<BodyChecker* const> bodies) {
        while (finish_copies(inference, bodies, false)) {
        }
        for (auto* body: bodies) {
            for (const auto result: body->m_diverging) {
                // Nothing is returned, so nothing can decide the type.
                if (inference.kind_of(result) == VariableKind::Any) {
                    inference.unify(result, body->intern(NeverType{}));
                }
            }
            body->m_diverging.clear();
        }
        while (finish_copies(inference, bodies, false)) {
        }
        // What is left depends on literals, or on other copies. Each round
        // decides at least one more of them.
        std::size_t rounds = 0;
        for (const auto* body: bodies) rounds += body->m_copies.size();
        for (; rounds > 0; --rounds) finish_copies(inference, bodies, true);
        for (auto* body: bodies) body->m_copies.clear();

        std::optional<Span> last;
        for (const auto& unknown: inference.finish()) {
            // Several type arguments of one name are one mistake.
            if (last && last->range.begin == unknown.origin.range.begin &&
                last->range.end == unknown.origin.range.end) {
                continue;
            }
            last = unknown.origin;
            bodies.front()->m_context.report(
                DiagnosticCode::UnknownType, unknown.rule, unknown.origin,
                "nothing decides this type: write a type annotation");
        }
        for (auto* body: bodies) body->finish_types();
        inference.clear();
    }

    void BodyChecker::finish_types() {
        m_module.check_written_types();
        const auto finish_arguments = [this](std::vector<TypeId>& arguments,
                                             Span                 where) {
            for (auto& argument: arguments) {
                argument = m_inference.resolve_all(argument);
                // The body is checked once, for every type that has a size.
                if (m_module.is_opaque(argument)) {
                    m_module.report_opaque(argument, where);
                }
            }
        };
        for (const auto& requirement: m_requirements) {
            this->check_requirement(requirement);
        }
        for (auto& expression:
             std::span(m_body.expressions).subspan(m_settled)) {
            expression.type = m_inference.resolve_all(expression.type);
            // Annotations cannot give a value an opaque type, so `*>` is the
            // only other way to get one.
            if (std::holds_alternative<Dereference>(expression.node) &&
                m_module.is_opaque(expression.type)) {
                m_module.report_opaque(expression.type, expression.span);
                expression.type = m_module.error();
            }
            if (auto* function =
                    std::get_if<FunctionExpression>(&expression.node)) {
                function->result = m_inference.resolve_all(function->result);
            } else if (auto* local =
                           std::get_if<LocalReference>(&expression.node)) {
                finish_arguments(local->type_arguments, expression.span);
            } else if (auto* declared = std::get_if<DeclarationReference>(
                           &expression.node)) {
                finish_arguments(declared->type_arguments, expression.span);
            } else if (auto* constructor = std::get_if<ConstructorReference>(
                           &expression.node)) {
                constructor->type = m_inference.resolve_all(constructor->type);
                m_module.check_inferred_type(constructor->type,
                                             expression.span);
            } else if (std::holds_alternative<StructExpression>(
                           expression.node) ||
                       std::holds_alternative<VariantLiteral>(
                           expression.node)) {
                m_module.check_inferred_type(expression.type, expression.span);
            }
            this->finish_literal(expression);
        }
        for (auto& statement:
             std::span(m_body.statements).subspan(m_settled_statements)) {
            statement.type = m_inference.resolve_all(statement.type);
        }
        for (auto& pattern:
             std::span(m_body.patterns).subspan(m_settled_patterns)) {
            pattern.type = m_inference.resolve_all(pattern.type);
        }
        for (const auto id: m_new_locals) {
            auto& type = m_body.locals.at(id).type;
            type       = m_inference.resolve_all(type);
        }
        for (const auto& let: m_uninitialized) this->check_empty(let);

        m_settled            = m_body.expressions.size();
        m_settled_statements = m_body.statements.size();
        m_settled_patterns   = m_body.patterns.size();
        m_requirements.clear();
        m_new_locals.clear();
        m_uninitialized.clear();
    }

    TypedBody BodyChecker::take() {
        assert(m_settled == m_body.expressions.size() && m_new_locals.empty());
        return std::move(m_body);
    }
}  // namespace Z::Mana::Check
