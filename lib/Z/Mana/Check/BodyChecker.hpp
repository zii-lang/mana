#pragma once

#include <Z/Mana/Check/Constant.hpp>
#include <Z/Mana/Check/TypedTree.hpp>
#include <Z/Mana/Types/Inference.hpp>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "../Syntax.hpp"
#include "ModuleChecker.hpp"

namespace Z::Mana::Check {
    /// The types that an operator is defined for.
    enum class OperandClass { Number, Signed, Integer, Bits, Eq, Ord };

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

        /// What a statement or an expression has to be, and the rule that
        /// says so.
        struct Expected {
            TypeId           type;
            std::string_view rule;
        };

        /// A part of the type of a generic function that was not known when the
        /// function was used. `type` stands for it at that use.
        struct Copy {
            TypeId              original;
            TypeId              type;
            std::vector<TypeId> parameters;
            std::vector<TypeId> arguments;
            Span                span;
        };

        struct Signature {
            std::vector<TypeId> parameters;
            TypeId              result;
            TypeId              type;
        };

        struct LoopContext {
            LoopId                id;
            std::optional<NameId> label;
            bool                  has_break = false;
        };

        struct LabelContext {
            LabelId     id;
            NameId      name;
            Span        span;
            std::size_t position;
            /// A `goto` before it, that can run, leads to it.
            bool is_reached = false;
        };

        /// A block whose statements are being checked.
        struct BlockContext {
            std::span<const ZStatement> statements;
            std::size_t                 current = 0;
            std::vector<LabelContext>   labels;
        };

        /// The function that contains the code being checked.
        struct Enclosing {
            /// Empty for the statements of `main.z`, which cannot return.
            std::optional<TypeId> result;
            bool                  returns_a_value = false;
            /// Control does not reach the code being checked.
            bool is_dead = false;
            /// From the outside to the inside.
            std::vector<LoopContext>   loops;
            std::vector<BlockContext*> blocks;
        };

        ModuleChecker& m_module;
        Context&       m_context;
        /// Shared by functions that are checked together.
        Inference& m_inference;
        /// The module-level function that this is.
        std::optional<DeclId>      m_function;
        TypedBody                  m_body;
        std::vector<Requirement>   m_requirements;
        std::vector<Uninitialized> m_uninitialized;
        std::vector<Copy>          m_copies;
        std::vector<LocalId>       m_new_locals;
        /// The initializer of each `let const`.
        std::unordered_map<LocalId, ExpressionId> m_const_initializers;
        /// Result types of functions that never return.
        std::vector<TypeId> m_diverging;
        /// How many expressions and statements have their final type.
        std::size_t m_settled            = 0;
        std::size_t m_settled_statements = 0;
        std::size_t m_settled_patterns   = 0;
        Enclosing   m_enclosing;
        /// Between begin_function() and finish_function().
        std::optional<Signature> m_signature;
        std::uint32_t            m_label_count = 0;
        std::uint32_t            m_loop_count  = 0;
        /// The label directly before the statement being checked, if that is a
        /// loop (K11).
        std::optional<NameId> m_loop_label;

        // ─────────────────────────────────────────────
        // Helpers
        // ─────────────────────────────────────────────

        TypeId intern(Type type);

        /// The type as far as it is known now.
        const Type& get(TypeId type) const;

        bool is_error(ExpressionId id) const;

        ExpressionId add(decltype(Expression::node) node, TypeId type,
                         Span                      span,
                         std::optional<Mutability> place = std::nullopt);

        ExpressionId add_error(Span span);

        ExpressionId unsupported(const ZExpression& node,
                                 std::string_view   what);

        StatementId add_statement(decltype(Statement::node) node, TypeId type,
                                  Span span);

        bool is_never(TypeId type) const;

        std::string describe(TypeId type) const;

        /// Reports that the type has to be known at this point. Inference
        /// does not guess it from the way it is used.
        void report_unknown(ExpressionId id);

        void report_mismatch(TypeId actual, TypeId expected,
                             std::string_view rule, Span where);

        // ─────────────────────────────────────────────
        // Conversions
        // ─────────────────────────────────────────────

        const PointerType* pointer(TypeId type) const;

        /// Makes the expression have the expected type. Applies T-Const.
        ExpressionId coerce(ExpressionId id, TypeId expected,
                            std::string_view rule);

        /// Gives all expressions one type, and returns it. If one of them
        /// is a `const *T`, the others can convert to it.
        TypeId join(std::span<ExpressionId> ids, std::string_view rule);

        // ─────────────────────────────────────────────
        // Literals
        // ─────────────────────────────────────────────

        ExpressionId integer(const ZAtomic& literal, bool is_negative,
                             Span span);

        ExpressionId literal(const ZAtomic& atomic, const Literal& node);

        ExpressionId array(std::vector<ExpressionId> elements, TypeId element,
                           Span span);

        ExpressionId text_literal(LiteralKind kind, std::string_view text,
                                  Span span);

        // ─────────────────────────────────────────────
        // Places
        // ─────────────────────────────────────────────

        /// `turbofish` holds the type arguments, if they are written.
        ExpressionId name(const ZAtomic&   atomic,
                          const Turbofish* turbofish = nullptr);

        ExpressionId function_name(DeclId id, const Turbofish* turbofish,
                                   Span span);

        ExpressionId dereference(ExpressionId pointer, Span span);

        ExpressionId dereference(const Prefix& node, Span span);

        ExpressionId index(const Index& node, Span span);

        ExpressionId address_of(const Prefix& node, Span span);

        /// The left side of a call.
        ExpressionId callee(const ZExpression& node);

        /// nullptr for any other kind of type.
        const NamedType* named(TypeId type) const;

        ExpressionId member(const Member& node, Span span, bool is_called);

        /// Reports a place that cannot be written. `rule` is for an
        /// expression that is no place at all.
        bool require_writable(ExpressionId id, std::string_view rule);

        // ─────────────────────────────────────────────
        // Operators
        // ─────────────────────────────────────────────

        void require(OperandClass operands, TypeId type, Span where,
                     std::string_view rule, std::string_view operation);

        ExpressionId binary(const Binary& node, Span span);

        /// Any binary operator except `&&`, `||` and `??`.
        ExpressionId apply(BinaryOperator op, ExpressionId left,
                           ExpressionId right, Span span);

        /// The operator as it is written, for messages.
        static std::string_view operator_text(BinaryOperator op);

        ExpressionId prefix(const Prefix& node, Span span);

        ExpressionId negate(const Prefix& node, Span span);

        ExpressionId increment(const ZExpression& operand, bool is_decrement,
                               bool is_prefix, Span span);

        ExpressionId assignment(const Assignment& node, Span span);

        // ─────────────────────────────────────────────
        // Values of declared types
        // ─────────────────────────────────────────────

        /// The type that a path starts with. Its type arguments are unknown
        /// if they are not written. Nothing after a mistake.
        std::optional<TypeId> type_path(const ZExpression& node);

        /// The arguments of `f::<…>`, or unknown ones. Nothing if their number
        /// is wrong.
        std::optional<std::vector<TypeId>> arguments_of(
            std::span<const TypeId> parameters, const Turbofish* turbofish,
            Span span);

        /// The type of a field or a payload of a value of type `owner`.
        TypeId part_of(TypeId owner, TypeId part);

        /// Unknown types for these type parameters.
        std::vector<TypeId> fresh_arguments(std::span<const TypeId> parameters,
                                            Span                    span);
        TypeId              prelude_type(const PreludeCase& item, Span span);
        TypeId fresh_type(const ModuleChecker::TypeName& name, Span span);

        /// The type of a generic function at one use (T-Var).
        TypeId instantiate(TypeId scheme, std::span<const TypeId> parameters,
                           std::span<const TypeId> arguments, Span span);

        /// Compares the copies with their originals. Leaves the ones whose
        /// original is not known, unless this is the last call.
        static bool finish_copies(Inference&                    inference,
                                  std::span<BodyChecker* const> bodies,
                                  bool                          is_last);

        /// A generic function that has no name.
        ExpressionId misplaced_generic(const Function& node);

        /// What `e?`, `e!!` and `e ?? d` need to know about `e`.
        struct Fallible {
            TypeId value;
            /// Set for a `result`.
            std::optional<TypeId> error;
        };

        /// Reports a value that is no `option` or `result`.
        std::optional<Fallible> fallible(ExpressionId     id,
                                         std::string_view operation,
                                         std::string_view rule);

        ExpressionId propagate(const Suffix& node, Span span);
        ExpressionId unwrap(const Suffix& node, Span span);
        ExpressionId coalesce(const Binary& node, Span span);

        ExpressionId turbofish(const Turbofish& node, Span span);

        /// `N::C`.
        ExpressionId path(const Path& node, Span span, bool is_called);

        ExpressionId constructor(TypeId type, const VariantCase& item,
                                 std::uint32_t index, Span span);

        ExpressionId struct_literal(const StructLiteral& node, Span span,
                                    std::optional<Expected> expected);

        std::vector<FieldValue> field_values(const StructLiteral&   node,
                                             TypeId                 owner,
                                             std::span<const Field> fields,
                                             std::string_view       rule);

        // ─────────────────────────────────────────────
        // Expressions
        // ─────────────────────────────────────────────

        ExpressionId infer(const ZExpression& node);

        /// Checks an expression where its type is known from the outside.
        ExpressionId check(const ZExpression& node, TypeId expected,
                           std::string_view rule);

        // ─────────────────────────────────────────────
        // Functions
        // ─────────────────────────────────────────────

        Signature signature(const Function&       node,
                            std::optional<TypeId> expected);

        ExpressionId function(const Function& node, const Signature& signature);

        ExpressionId call(ExpressionId                 function,
                          std::span<const ZExpression> arguments, Span span,
                          std::optional<Expected> expected = std::nullopt);

        /// Lets the expected type decide the unknown parts of `type`, so that
        /// the parts of the expression can convert to theirs (T-Const).
        /// Returns false after reporting that the types cannot be equal.
        bool expect(TypeId type, Expected expected, Span span);

        // ─────────────────────────────────────────────
        // `if` and `loop`
        // ─────────────────────────────────────────────

        /// `expected` is what the `if` has to be, when that is known.
        ExpressionId conditional(const Conditional& node, Span span,
                                 std::optional<Expected> expected);

        /// The body of a clause, which is a block of its own.
        StatementId clause_body(const ZStatement&       node,
                                std::optional<Expected> expected);

        /// `next` is the first header that is not used yet.
        ConditionId condition(const ZCondition&             node,
                              std::span<const ExpressionId> headers,
                              std::size_t&                  next);

        /// `== e`, and the other comparisons of a header.
        ExpressionId half_condition(
            const ZAST::HalfCondition<ZOffsetType>& node,
            std::span<const ExpressionId> headers, std::size_t& next);

        /// `[] f` and `[a, b] f`, with or without a comparison.
        ExpressionId function_condition(
            const ZAST::FunctionConditionNode<ZOffsetType>& node,
            std::span<const ExpressionId>                   headers);

        /// Calls the function with as many headers as it takes.
        ExpressionId pass_headers(ExpressionId                  function,
                                  std::span<const ExpressionId> headers,
                                  Span                          span);

        ExpressionId header(std::span<const ExpressionId> headers,
                            std::size_t                   index);

        ExpressionId compare(
            ExpressionId                                  left,
            const ZAST::ConditionComparison<ZOffsetType>& comparison,
            Span                                          span);

        ConditionId add_condition(decltype(Condition::node) node, Span span);

        // ─────────────────────────────────────────────
        // Patterns
        // ─────────────────────────────────────────────

        PatternId add_pattern(decltype(Pattern::node) node, TypeId type,
                              Span span);

        ConditionId match(ExpressionId subject, const ZPattern& node,
                          Span span);

        /// `pointers` are the ones that the match has gone through, from the
        /// outside to the inside.
        PatternId pattern(const ZPattern& node, TypeId type,
                          std::vector<Mutability>& pointers);

        PatternId binding(const ZAtomic& name, TypeId type,
                          std::span<const Mutability> pointers);

        PatternId literal_pattern(
            const ZAST::LiteralPatternNode<ZOffsetType>& node, TypeId type,
            Span span);

        /// `N::C`, with or without a payload.
        PatternId case_pattern(const ZAST::NamePatternNode<ZOffsetType>& node,
                               TypeId type, std::vector<Mutability>& pointers,
                               Span span);

        /// The same for a value of type `owner`, which is `N`.
        PatternId case_of(const ZAST::NamePatternNode<ZOffsetType>& node,
                          TypeId owner, const Definition* definition,
                          std::vector<Mutability>& pointers, Span span);

        PatternId fields_pattern(const ZAST::NamePatternNode<ZOffsetType>& node,
                                 TypeId owner, const VariantCase& item,
                                 std::uint32_t            index,
                                 std::vector<Mutability>& pointers, Span span);

        /// Gives a type to what a wrong pattern binds.
        void arguments_of_mistake(
            const ZAST::NamePatternNode<ZOffsetType>& node);

        /// Unknown when a pattern has a mistake.
        enum class Coverage { Full, Partial, Unknown };

        /// Whether one of the clauses of an `if` always runs (T-IfFull,
        /// T-IfShortIs).
        Coverage coverage(const Conditional&      node,
                          std::span<const Clause> clauses,
                          std::size_t             header_count) const;

        // ─────────────────────────────────────────────
        // Statements
        // ─────────────────────────────────────────────

        /// Returns nothing for a declaration, which runs nothing.
        std::optional<StatementId> statement(const ZStatement&       node,
                                             std::optional<Expected> expected);

        /// Reports that unit is not what is expected.
        void require_unit(Span span, std::optional<Expected> expected);

        /// A statement whose value is unit.
        StatementId unit_statement(decltype(Statement::node) node, Span span,
                                   std::optional<Expected> expected);

        StatementId block(std::span<const ZStatement> statements, Span span,
                          std::optional<Expected> expected);

        /// Checks the statements in order, and returns the type of the whole.
        TypeId sequence(std::span<const ZStatement> statements,
                        std::optional<Expected>     expected,
                        std::vector<StatementId>& out, bool is_module);

        std::optional<StatementId> let(const Let&              node,
                                       std::optional<Expected> expected);

        /// Finds the labels of a block before its statements are checked.
        std::vector<LabelContext> labels_of(
            std::span<const ZStatement> statements);

        StatementId jump_to_label(const ZAtomic& name, Span span);

        StatementId leave_loop(const Stmt::FlowStatement<ZOffsetType>& node,
                               Span                                    span);

        StatementId flow(const Stmt::FlowStatement<ZOffsetType>& node,
                         Span                                    span);

        // ─────────────────────────────────────────────
        // Checks on final types
        // ─────────────────────────────────────────────

        bool satisfies(const Type& type, OperandClass operands) const;

        bool is_enum(const Type& type) const;

        /// Whether a `let` can leave out the value of an array element
        /// (S5).
        bool has_empty_value(TypeId id) const;

        void check_requirement(const Requirement& requirement);

        /// The part of settle() after all unknowns have a solution.
        void finish_types();

        void check_empty(const Uninitialized& let);

        /// Checks the range of a number, and rounds a float.
        void finish_literal(Expression& expression);

       public:
        BodyChecker(ModuleChecker& module, Inference& inference,
                    std::optional<DeclId> function = std::nullopt);

        const Inference& inference() const;

        /// A module-level function is checked in two parts, so that the bodies
        /// of a group can use the signatures of all its functions (K7).
        TypeId       begin_function(const Let& node);
        ExpressionId finish_function(const Let& node);

        /// The statements of `main.z`. Each decides its own types.
        std::vector<StatementId> main(std::span<const ZStatement> statements);

        /// Checks the value of a constant.
        ExpressionId constant(const Let&            node,
                              std::optional<TypeId> annotation);

        /// Checks the default value of a field of this type.
        ExpressionId field_default(const ZExpression& node, TypeId expected);

        /// Computes a constant expression.
        EvaluationResult compute(ExpressionId id);

        /// Computes a constant expression, and reports why it is not one.
        /// `rule` is the rule that needs a constant.
        std::optional<ConstantValue> evaluate(ExpressionId     id,
                                              std::string_view rule);

        /// The size in `T[n]` (K13).
        std::optional<std::uint64_t> array_size(const ZExpression& node);

        /// Decides every type in what was checked since the last call:
        /// applies defaults, runs the checks that need final types, and
        /// removes the unknowns from the tree. Later code cannot change
        /// these types any more.
        void settle();

        /// The same for bodies that share their unknown types.
        static void settle(Inference&                    inference,
                           std::span<BodyChecker* const> bodies);

        /// Ends the body. Everything in it must be settled.
        TypedBody take();
    };
}  // namespace Z::Mana::Check
