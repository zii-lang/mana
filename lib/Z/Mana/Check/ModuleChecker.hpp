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
#include <vector>

#include "../Syntax.hpp"

namespace Z::Mana::Check {
    using namespace Syntax;
    using namespace Types;

    class BodyChecker;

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

        /// Empty while the function's group is being checked, together with the
        /// types that the group shares.
        struct FunctionState {
            TypeId           type;
            const Inference* inference;  // nullptr when the type is final
        };
        std::unordered_map<DeclId, FunctionState> m_functions;

        /// The functions of the module in groups that use each other (K7).
        /// A group comes after the ones that it uses.
        std::vector<std::vector<DeclId>> function_groups() const;
        void check_functions(std::span<const DeclId> group);

        TypeId alias_or_nominal(DeclId id, const TypeDecl& syntax,
                                BodyChecker& body);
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
        /// for the size of an array.
        TypeId type_of(const ZAnnotation& node, BodyChecker& body);

        /// The type that a `type` declaration gives its name to.
        TypeId type_of(DeclId type, BodyChecker& body);

        /// Checks the constant if that did not happen yet. `use` is the
        /// place that needs it.
        TypeId type_of_constant(DeclId constant, Span use);

        /// The type of a module-level function. Its unknown parts belong to
        /// `inference`, the one of the code that names it. Nothing after a
        /// mistake, which has a diagnostic.
        std::optional<TypeId> type_of_function(DeclId           function,
                                               const Inference& inference,
                                               Span             use);

        /// The value of a constant that is already checked. nullptr if a
        /// mistake left it without one.
        const ConstantValue* value_of(DeclId constant) const;
    };
}  // namespace Z::Mana::Check
