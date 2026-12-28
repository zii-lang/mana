#pragma once

#include <Z/Mana/Check/Constant.hpp>
#include <Z/Mana/Check/TypedTree.hpp>
#include <Z/Mana/Types/Definition.hpp>
#include <expected>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace Z::Mana::Check {
    struct EvaluationError {
        enum class Kind {
            /// The expression has a form that K28 does not list.
            NotConstant,
            /// It would panic at run time (EC2).
            Panics,
            /// It contains a mistake that is reported elsewhere.
            Reported,
        };

        Kind        kind;
        Span        where;
        std::string message;
    };

    using EvaluationResult = std::expected<ConstantValue, EvaluationError>;

    /// Computes constant expressions (K28) from the typed tree.
    class Evaluator {
       public:
        /// How the evaluator sees the code around the expression.
        struct Scope {
            const TypedBody& body;
            /// The type as far as it is known, with defaults for literals.
            std::function<const Types::Type&(TypeId)> type;
            /// The value of a module-level constant, or nullptr if it has
            /// none because of a mistake.
            std::function<const ConstantValue*(DeclId)> constant;
            /// The initializer of a `let const`. Nothing for a variable.
            std::function<std::optional<ExpressionId>(LocalId)> initializer;
            std::function<const Types::Definition*(DeclId)>     definition;
            /// The value of the default of a field.
            std::function<EvaluationResult(DeclId, std::uint32_t)>
                default_value;
        };

       private:
        Scope m_scope;
        /// So that a constant that is used often is computed once.
        std::unordered_map<LocalId, EvaluationResult> m_locals;

        EvaluationResult binary(const BinaryExpression& node, Span span);
        EvaluationResult unary(const UnaryExpression& node, TypeId type,
                               Span span);
        EvaluationResult index(const IndexExpression& node, Span span);
        EvaluationResult array(const ArrayLiteral& node);
        EvaluationResult field(const FieldExpression& node);
        EvaluationResult structure(const StructExpression& node, TypeId type,
                                   Span span);
        EvaluationResult variant(const VariantLiteral& node, TypeId type,
                                 Span span);
        EvaluationResult constructor(const CallExpression& node, Span span);
        /// The written fields, in the order of the declaration.
        std::expected<std::vector<std::optional<ConstantValue>>,
                      EvaluationError>
        fields(std::span<const FieldValue> written, std::size_t count);
        EvaluationResult local(LocalId id, Span span);

       public:
        explicit Evaluator(Scope scope);

        EvaluationResult evaluate(ExpressionId id);
    };
}  // namespace Z::Mana::Check
