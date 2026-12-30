#pragma once

#include <Z/Mana/Check/Constant.hpp>
#include <Z/Mana/Diagnostic.hpp>
#include <Z/Mana/Ids.hpp>
#include <Z/Mana/Types/Type.hpp>
#include <Z/Zaban/AST/Expressions/BinaryExpression.hpp>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <variant>
#include <vector>

namespace Z::Mana::Check {
    using BinaryOperator = Zaban::AST::Expressions::BinaryOperator;

    /// An index into the TypedBody that holds the expression.
    struct ExpressionId {
        std::uint32_t value;
        bool          operator==(const ExpressionId&) const = default;
    };

    /// An index into the TypedBody that holds the statement.
    struct StatementId {
        std::uint32_t value;
        bool          operator==(const StatementId&) const = default;
    };

    /// An index into the TypedBody that holds the condition.
    struct ConditionId {
        std::uint32_t value;
        bool          operator==(const ConditionId&) const = default;
    };

    /// An index into the TypedBody that holds the pattern.
    struct PatternId {
        std::uint32_t value;
        bool          operator==(const PatternId&) const = default;
    };

    /// A `label` of one body.
    struct LabelId {
        std::uint32_t value;
        bool          operator==(const LabelId&) const = default;
    };

    /// A `loop` of one body.
    struct LoopId {
        std::uint32_t value;
        bool          operator==(const LoopId&) const = default;
    };

    /// Already has a diagnostic.
    struct ErrorExpression {};

    struct IntegerLiteral {
        /// Negative when a `-` is written directly in front (L5).
        Integer value;
    };

    struct FloatLiteral {
        /// Rounded to the type of the literal.
        double value;
    };

    struct BoolLiteral {
        bool value;
    };

    /// `''` holds 0, as `'\0'` does (S2).
    struct CharLiteral {
        char value;
    };

    struct StringLiteral {
        std::string value;  // after escapes
    };

    struct NullLiteral {};

    struct ArrayLiteral {
        std::vector<ExpressionId> elements;
    };

    struct LocalReference {
        LocalId local;
        /// One for each type parameter of a generic function.
        std::vector<TypeId> type_arguments;
    };

    /// A function or a constant of the module.
    struct DeclarationReference {
        DeclId declaration;
        /// One for each type parameter of a generic function.
        std::vector<TypeId> type_arguments;
    };

    struct BinaryExpression {
        BinaryOperator operation;
        ExpressionId   left;
        ExpressionId   right;
    };

    enum class UnaryOperator { Negate, BitNot, Not };

    struct UnaryExpression {
        UnaryOperator operation;
        ExpressionId  operand;
    };

    struct IncrementExpression {
        ExpressionId place;
        bool         is_decrement;
        /// Yields the new value, and otherwise the old one (V9).
        bool is_prefix;
    };

    struct AddressOf {
        ExpressionId place;
    };

    struct Dereference {
        ExpressionId pointer;
    };

    struct IndexExpression {
        /// Always an array. Indexing through a pointer (K8) has a Dereference
        /// here.
        ExpressionId array;
        ExpressionId index;
    };

    struct FieldExpression {
        /// Always a struct. A field through a pointer (K8) has a Dereference
        /// here.
        ExpressionId  object;
        std::uint32_t field;
    };

    struct EnumMemberExpression {
        std::uint32_t member;
    };

    /// A positional case of a vari, as a function of its payload (T-Ctor).
    struct ConstructorReference {
        TypeId        type;
        std::uint32_t item;
    };

    struct FieldValue {
        std::uint32_t field;
        ExpressionId  value;
    };

    /// The values are in the order of the source. The defaults of the other
    /// fields run after them, in the order of the declaration (EC1).
    struct StructExpression {
        std::vector<FieldValue> fields;
    };

    /// A unit case, or a case with fields.
    struct VariantLiteral {
        std::uint32_t           item;
        std::vector<FieldValue> fields;
    };

    struct AssignmentExpression {
        ExpressionId target;
        ExpressionId value;
        /// Set for `+=` and the like.
        std::optional<BinaryOperator> operation;
    };

    /// A `func`. Its body has the type of the result, or never returns to its
    /// end.
    struct FunctionExpression {
        /// Empty when it is not generic. The types in the body are in terms of
        /// these.
        std::vector<TypeId>  type_parameters;
        std::vector<LocalId> parameters;
        TypeId               result;
        StatementId          body;
    };

    /// `f(a, b)`. When the type is a function type, some arguments are still
    /// missing (K1).
    struct CallExpression {
        ExpressionId              function;
        std::vector<ExpressionId> arguments;
    };

    /// The value of a header of the `if` or `loop` whose condition contains
    /// this. A header is evaluated once for each test, before the conditions.
    struct HeaderReference {
        std::uint32_t index;
    };

    /// One `when`. The short form `if c => s;` has one clause and no headers.
    struct Clause {
        ConditionId condition;
        /// `when all` (EC3).
        bool        is_independent;
        StatementId body;
    };

    struct ConditionalExpression {
        /// Set for a `loop`.
        std::optional<LoopId>      loop;
        std::vector<ExpressionId>  headers;
        std::vector<Clause>        clauses;
        std::optional<StatementId> otherwise;
    };

    /// `e?`: the payload of a `Some` or an `Ok`. Any other value is returned
    /// from the function, as the type of its result.
    struct PropagateExpression {
        ExpressionId operand;
    };

    /// `e!!`: the payload of a `Some` or an `Ok`. Any other value panics.
    struct UnwrapExpression {
        ExpressionId operand;
    };

    /// `*T` used as `const *T` (T-Const).
    struct ConstConversion {
        ExpressionId pointer;
    };

    struct Expression {
        std::variant<ErrorExpression, IntegerLiteral, FloatLiteral, BoolLiteral,
                     CharLiteral, StringLiteral, NullLiteral, ArrayLiteral,
                     LocalReference, DeclarationReference, BinaryExpression,
                     UnaryExpression, IncrementExpression, AddressOf,
                     Dereference, IndexExpression, FieldExpression,
                     EnumMemberExpression, ConstructorReference,
                     StructExpression, VariantLiteral, AssignmentExpression,
                     FunctionExpression, CallExpression, HeaderReference,
                     ConditionalExpression, PropagateExpression,
                     UnwrapExpression, ConstConversion>
               node;
        TypeId type;
        /// Set when the expression names a memory location. Says whether that
        /// can be written.
        std::optional<Types::Mutability> place;
        Span                             span;
    };

    /// A `bool`. A half-condition and a function condition are written out with
    /// HeaderReference.
    struct ValueCondition {
        ExpressionId value;
    };

    /// `_`.
    struct WildcardPattern {};

    struct BindingPattern {
        LocalId local;
    };

    struct LiteralPattern {
        ExpressionId value;
    };

    struct EnumPattern {
        std::uint32_t member;
    };

    struct CasePattern {
        std::uint32_t item;
        /// In the order of the declaration.
        std::vector<PatternId> payload;
    };

    /// Matches what the pointer points to, and panics for `null` (P-Ptr). A
    /// binding inside it is a pointer into that place.
    struct PointerPattern {
        PatternId inner;
    };

    /// Already has a diagnostic.
    struct ErrorPattern {};

    struct Pattern {
        std::variant<WildcardPattern, BindingPattern, LiteralPattern,
                     EnumPattern, CasePattern, PointerPattern, ErrorPattern>
            node;
        /// The type of the values that it is matched with. For a
        /// BindingPattern, the type of the variable.
        TypeId type;
        Span   span;
    };

    /// `e is p`. The subject of `is p` is a HeaderReference.
    struct MatchCondition {
        ExpressionId subject;
        PatternId    pattern;
    };

    /// The right side is tested only when the left one succeeds.
    struct AndCondition {
        ConditionId left;
        ConditionId right;
    };

    /// The right side is tested only when the left one fails.
    struct OrCondition {
        ConditionId left;
        ConditionId right;
    };

    struct Condition {
        std::variant<ValueCondition, MatchCondition, AndCondition, OrCondition>
             node;
        Span span;
    };

    struct ExpressionStatement {
        ExpressionId expression;
    };

    struct LetStatement {
        /// Empty for `let _ = e;` (V10).
        std::optional<LocalId>      local;
        std::optional<ExpressionId> initializer;
    };

    struct BlockStatement {
        std::vector<StatementId> statements;
    };

    struct ReturnStatement {
        std::optional<ExpressionId> value;
    };

    struct LabelStatement {
        LabelId label;
    };

    struct GotoStatement {
        LabelId label;
    };

    struct BreakStatement {
        LoopId loop;
    };

    struct ContinueStatement {
        LoopId loop;
    };

    struct Statement {
        std::variant<ExpressionStatement, LetStatement, BlockStatement,
                     ReturnStatement, LabelStatement, GotoStatement,
                     BreakStatement, ContinueStatement>
             node;
        Span span;
        /// The type of its value (V1 to V4). `never` when control does not
        /// pass its end.
        TypeId type;
    };

    struct TypedLocal {
        TypeId type;
        bool   is_const;  // `let const` (M1)
        /// Set for a generic function. `type` is in terms of these.
        std::vector<TypeId> type_parameters = {};
    };

    /// The code of `main.z`, a constant or a function. Its types have no
    /// unknowns left.
    struct TypedBody {
        std::vector<Expression>                 expressions;
        std::vector<Statement>                  statements;
        std::vector<Condition>                  conditions;
        std::vector<Pattern>                    patterns;
        std::unordered_map<LocalId, TypedLocal> locals;

        [[nodiscard]]
        const Expression& operator[](ExpressionId id) const {
            return expressions[id.value];
        }

        [[nodiscard]]
        const Pattern& operator[](PatternId id) const {
            return patterns[id.value];
        }

        [[nodiscard]]
        const Condition& operator[](ConditionId id) const {
            return conditions[id.value];
        }

        [[nodiscard]]
        const Statement& operator[](StatementId id) const {
            return statements[id.value];
        }
    };

    struct TypedConstant {
        TypeId       type;
        TypedBody    body;
        ExpressionId initializer;
        /// Empty after a mistake.
        std::optional<ConstantValue> value;
    };

    struct TypedFunction {
        TypeId    type;
        TypedBody body;
        /// A FunctionExpression.
        ExpressionId function;
    };

    /// The default value of a struct field. It is checked in a body of its own,
    /// and runs for each literal that omits the field.
    struct TypedDefault {
        TypedBody    body;
        ExpressionId value;
    };

    struct TypedModule {
        /// By type, and then by the index of the field.
        std::unordered_map<DeclId,
                           std::unordered_map<std::uint32_t, TypedDefault>>
                                                  defaults;
        std::unordered_map<DeclId, TypedConstant> constants;
        std::unordered_map<DeclId, TypedFunction> functions;
        /// The statements of `main.z`, without the module's declarations.
        TypedBody                main;
        std::vector<StatementId> main_statements;
    };
}  // namespace Z::Mana::Check
