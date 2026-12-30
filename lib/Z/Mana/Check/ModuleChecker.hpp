#pragma once

#include <Z/Mana/Check/TypedTree.hpp>
#include <Z/Mana/Collect/Resolution.hpp>
#include <Z/Mana/Context.hpp>
#include <Z/Mana/Types/Inference.hpp>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "../Syntax.hpp"
#include "Evaluator.hpp"

namespace Z::Mana::Check {
    using namespace Syntax;
    using namespace Types;

    class BodyChecker;

    /// What the bodies of one module share.
    class ModuleChecker {
       public:
        /// What the name of a type stands for.
        struct TypeName {
            /// In terms of the parameters, such as `option<T>`.
            TypeId type;
            /// What has to be filled in. Empty for a type that is not generic.
            std::span<const TypeId> parameters;
        };

        /// How messages refer to a list of type arguments.
        struct ArgumentList {
            std::string_view name;
            std::string_view rule;
            Span             where;
        };

       private:
        const ParsedFile&          m_file;
        const Collect::Resolution& m_names;
        Context&                   m_context;
        TypedModule                m_result;

        /// Empty while the type is being worked out.
        std::unordered_map<DeclId, std::optional<TypeId>> m_types;
        std::unordered_map<DeclId, std::optional<TypeId>> m_constant_types;

        /// Empty while the function's group is being checked, together with the
        /// types that the group shares.
        struct FunctionState {
            TypeId           type;
            const Inference* inference;  // nullptr when the type is final
        };
        std::unordered_map<DeclId, FunctionState> m_functions;

        /// The types whose definition is being worked out, and whether that
        /// was reported as a cycle.
        std::unordered_map<DeclId, bool> m_defining;
        /// The default of each type parameter. Empty while it is being worked
        /// out.
        std::unordered_map<TypeId, std::optional<TypeId>> m_default_arguments;
        /// Types with arguments that are written in the source. They are
        /// checked when the definitions around them are complete.
        std::vector<std::pair<TypeId, Span>> m_written_types;
        /// The ones among them that store an opaque type.
        std::unordered_set<TypeId> m_reported_types;
        /// The last expression with an inferred type that stores one.
        std::optional<Span> m_opaque_part;

        /// What a generic type can need from an argument.
        enum class Demand {
            /// It cannot be opaque (WF-Opaque).
            NotOpaque,
            /// It is stored by value, so the size of the type depends on it
            /// (WF-Size).
            Size,
        };
        /// Whether a type has the demand on its parameter, for each Demand.
        std::unordered_map<TypeId, bool> m_demands[2];

        /// False while the size of the type is being worked out (WF-Size).
        std::unordered_map<DeclId, bool> m_has_size;

        /// Default values that are not checked yet.
        std::vector<std::pair<DeclId, std::uint32_t>> m_pending_defaults;
        /// Empty while the value is being computed.
        std::unordered_map<
            DeclId,
            std::unordered_map<std::uint32_t, std::optional<EvaluationResult>>>
            m_default_values;

        class TagReader;

        void       require_distinct(std::span<const NameId> names,
                                    std::span<const Span>   spans);
        Definition define(const TypeDecl& syntax, BodyChecker& checker);

        /// Reports a type that contains itself by value.
        void check_size(DeclId id);
        void check_size(DeclId container, std::span<const Field> fields);

        /// Adds the declarations of the types that a value of this type
        /// contains.
        void collect_stored(TypeId type, std::vector<DeclId>& out);

        /// Whether the declared type has the demand on its own parameter.
        bool has_demand(DeclId type, TypeId parameter, Demand demand);

        /// One round of has_demand(). `visited` are the parameters that it has
        /// looked at.
        bool find_demand(DeclId type, TypeId parameter, Demand demand,
                         std::unordered_set<TypeId>& visited);
        /// The same for a field of this type.
        bool depends_on(TypeId type, TypeId parameter, Demand demand,
                        std::unordered_set<TypeId>& visited);

        /// Whether one of its arguments is opaque, and stored by value.
        bool stores_opaque(TypeId type);
        void report_stored_opaque(TypeId type, Span where);

        /// The default of a type parameter, if it has one.
        std::optional<TypeId> default_argument(TypeId       parameter,
                                               BodyChecker& body);

        void check_default(DeclId type, std::uint32_t field,
                           const ZExpression& node, bool is_constant);
        void check_defaults();

        /// The functions of the module in groups that use each other (K7).
        /// A group comes after the ones that it uses.
        std::vector<std::vector<DeclId>> function_groups() const;
        void check_functions(std::span<const DeclId> group);
        /// Reports a function whose type names a type parameter of another
        /// one of its group.
        void check_scope(TypeId type, const Let& function);

        TypeId alias_or_nominal(DeclId id, const TypeDecl& syntax,
                                BodyChecker& body);
        /// The same as type_of(), but the type can be opaque: behind a
        /// pointer, or as the meaning of an alias.
        TypeId type_or_opaque(const ZAnnotation& node, BodyChecker& body);
        TypeId named_type(const ZAnno::NamedAnnotationNode<ZOffsetType>& node,
                          BodyChecker&                                   body);

       public:
        ModuleChecker(const ParsedFile& file, const Collect::Resolution& names,
                      Context& context);

        TypedModule run();

        Context& context();

        std::string_view text(const AST::Node<ZOffsetType>& node) const;

        std::string_view text(Span span) const;

        Span span(const AST::Node<ZOffsetType>& node) const;

        /// What a name refers to. The same variable has one id, also when
        /// both sides of an `or` bind it.
        Collect::Entity entity(const ZAtomic& name) const;

        TypeId error();

        void unsupported(const AST::Node<ZOffsetType>& node,
                         std::string_view              what);

        /// The type that an annotation stands for. Aliases are expanded
        /// (K6). `body` is the code around it, which can declare constants
        /// for the size of an array. Reports a type that no value can have
        /// (WF-Opaque).
        TypeId type_of(const ZAnnotation& node, BodyChecker& body);

        /// The type that a `type` declaration gives its name to, in terms of
        /// its own type parameters.
        TypeId type_of(DeclId type, BodyChecker& body);

        /// Whether the type was declared as `type N;`.
        bool is_opaque(TypeId type) const;

        void report_opaque(TypeId type, Span where);

        /// Nothing if the name is not that of a type, or after a mistake.
        std::optional<TypeName> type_named(const ZAtomic& name,
                                           BodyChecker&   body);

        const Collect::TypeParameter& type_parameter(TypeId type) const;

        /// The type parameters of a function. Empty if it is not generic.
        std::span<const TypeId> type_parameters(const Function& node) const;

        /// Checks the defaults also when nothing uses them.
        void check_default_arguments(std::span<const TypeId> parameters,
                                     BodyChecker&            body);

        /// The written arguments, followed by the defaults of the other
        /// parameters (WF-Named, T-Turbofish). Nothing if their number is
        /// wrong.
        std::optional<std::vector<TypeId>> type_arguments(
            std::span<const TypeId>      parameters,
            std::span<const ZAnnotation> written, const ArgumentList& list,
            BodyChecker& body);

        /// The type with the arguments that are written at `where`.
        TypeId apply(const TypeName& name, std::span<const TypeId> arguments,
                     Span where);

        /// The type of a field or a payload of `owner`, whose definition says
        /// `part`.
        TypeId part_of(const NamedType& owner, TypeId part);

        /// Reports the written types that store an opaque type (WF-Opaque).
        void check_written_types();

        /// The same for a type that inference found. It is not reported a
        /// second time.
        void check_inferred_type(TypeId type, Span where);

        /// Checks the `type` declarations of a block, before its statements.
        void declare_types(std::span<const ZStatement> statements,
                           BodyChecker&                body);

        /// What a struct, enum, vari or opaque type consists of. nullptr for
        /// `str`, and after a mistake.
        const Definition* definition(DeclId type, BodyChecker& body);

        /// The value of a default, for a constant that uses it.
        const EvaluationResult& default_value(DeclId type, std::uint32_t field);

        /// Checks the constant if that did not happen yet. `use` is the
        /// place that needs it.
        TypeId type_of_constant(DeclId constant, Span use);

        /// The type of a module-level function, in terms of its type
        /// parameters. Its unknown parts belong to `inference`, the one of the
        /// code that names it. Nothing if functions are not checked yet.
        std::optional<TypeId> type_of_function(DeclId           function,
                                               const Inference& inference);

        /// The value of a constant that is already checked. nullptr if a
        /// mistake left it without one.
        const ConstantValue* value_of(DeclId constant) const;
    };
}  // namespace Z::Mana::Check
