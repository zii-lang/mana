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
    };

    struct DeclarationReference {
        DeclId declaration;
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

    struct AssignmentExpression {
        ExpressionId target;
        ExpressionId value;
        /// Set for `+=` and the like.
        std::optional<BinaryOperator> operation;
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
                     Dereference, IndexExpression, AssignmentExpression,
                     ConstConversion>
               node;
        TypeId type;
        /// Set when the expression names a memory location. Says whether that
        /// can be written.
        std::optional<Types::Mutability> place;
        Span                             span;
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

    struct Statement {
        std::variant<ExpressionStatement, LetStatement, BlockStatement> node;
        Span                                                            span;
    };

    struct TypedLocal {
        TypeId type;
        bool   is_const;  // `let const` (M1)
    };

    /// The code of `main.z`, a constant or a function. Its types have no
    /// unknowns left.
    struct TypedBody {
        std::vector<Expression>                 expressions;
        std::vector<Statement>                  statements;
        std::unordered_map<LocalId, TypedLocal> locals;

        [[nodiscard]]
        const Expression& operator[](ExpressionId id) const {
            return expressions[id.value];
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

    struct TypedModule {
        std::unordered_map<DeclId, TypedConstant> constants;
        /// The statements of `main.z`, without the module's declarations.
        TypedBody                main;
        std::vector<StatementId> main_statements;
    };
}  // namespace Z::Mana::Check
