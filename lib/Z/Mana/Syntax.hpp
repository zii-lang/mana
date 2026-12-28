#pragma once

// Short names for the nodes of the syntax tree that Mana reads.

#include <Z/Zaban/AST/Annotations/ArrayAnnotation.hpp>
#include <Z/Zaban/AST/Annotations/ChainAnnotation.hpp>
#include <Z/Zaban/AST/Annotations/PointerAnnotation.hpp>
#include <Z/Zaban/AST/Atomics/Literal.hpp>
#include <Z/Zaban/AST/Declarations/LetDeclaration.hpp>
#include <Z/Zaban/AST/Declarations/TypeDeclaration.hpp>
#include <Z/Zaban/AST/Expressions/AssignmentExpression.hpp>
#include <Z/Zaban/AST/Expressions/BinaryExpression.hpp>
#include <Z/Zaban/AST/Expressions/CallAccessExpression.hpp>
#include <Z/Zaban/AST/Expressions/GroupExpression.hpp>
#include <Z/Zaban/AST/Expressions/IndexAccessExpression.hpp>
#include <Z/Zaban/AST/Expressions/MemberAccessExpression.hpp>
#include <Z/Zaban/AST/Expressions/PrefixExpression.hpp>
#include <Z/Zaban/AST/Expressions/PrimaryExpression.hpp>
#include <Z/Zaban/AST/Expressions/SuffixExpression.hpp>
#include <Z/Zaban/AST/Statements/BlockStatement.hpp>
#include <Z/Zaban/AST/Statements/DeclarationStatement.hpp>
#include <Z/Zaban/AST/Statements/ExpressionStatement.hpp>
#include <Z/Zaban/AST/Statements/FlowStatement.hpp>
#include <Z/Zaban/AST/Statements/LabelStatement.hpp>
#include <Z/Zaban/Langs/ZLang/AST/Annotations/EnumAnnotation.hpp>
#include <Z/Zaban/Langs/ZLang/AST/Annotations/NamedAnnotation.hpp>
#include <Z/Zaban/Langs/ZLang/AST/Annotations/StructAnnotation.hpp>
#include <Z/Zaban/Langs/ZLang/AST/Declarations/TraitDeclaration.hpp>
#include <Z/Zaban/Langs/ZLang/AST/Declarations/UseDeclaration.hpp>
#include <Z/Zaban/Langs/ZLang/AST/Expressions/FunctionExpression.hpp>
#include <Z/Zaban/Langs/ZLang/AST/Expressions/IfExpression.hpp>
#include <Z/Zaban/Langs/ZLang/AST/Expressions/LoopExpression.hpp>
#include <Z/Zaban/Langs/ZLang/AST/Expressions/PathExpression.hpp>
#include <Z/Zaban/Langs/ZLang/AST/Expressions/StructLiteralExpression.hpp>
#include <Z/Zaban/Langs/ZLang/ParsedFile.hpp>
#include <memory>
#include <vector>

namespace Z::Mana::Syntax {
    using namespace Zaban::Langs::ZLang;

    namespace AST   = Zaban::AST;
    namespace ZAST  = Zaban::AST::ZLang;
    namespace Expr  = Zaban::AST::Expressions;
    namespace ZExpr = Zaban::AST::ZLang::Expressions;
    namespace Stmt  = Zaban::AST::Statements;
    namespace Anno  = Zaban::AST::Annotations;
    namespace ZAnno = Zaban::AST::ZLang::Annotations;

    using Let           = AST::Declarations::LetDeclaration<ZOffsetType>;
    using TypeDecl      = AST::Declarations::TypeDeclaration<ZOffsetType>;
    using Function      = ZExpr::FunctionExpressionNode<ZOffsetType>;
    using Primary       = Expr::PrimaryExpression<ZOffsetType>;
    using Group         = Expr::GroupExpression<ZOffsetType>;
    using Binary        = Expr::BinaryExpression<ZOffsetType>;
    using Assignment    = Expr::AssignmentExpression<ZOffsetType>;
    using Prefix        = Expr::PrefixExpression<ZOffsetType>;
    using Suffix        = Expr::SuffixExpression<ZOffsetType>;
    using Call          = Expr::CallAccessExpression<ZOffsetType>;
    using Index         = Expr::IndexAccessExpression<ZOffsetType>;
    using Member        = Expr::MemberAccessExpression<ZOffsetType>;
    using Path          = ZExpr::PathExpressionNode<ZOffsetType>;
    using Turbofish     = ZExpr::TurbofishExpressionNode<ZOffsetType>;
    using StructLiteral = ZExpr::StructLiteralExpressionNode<ZOffsetType>;
    using Conditional   = ZExpr::ConditionalExpressionNode<ZOffsetType>;
    using Literal       = AST::Atomics::Literal<ZOffsetType>;
    using LiteralKind   = AST::Atomics::LiteralKind;

    /// The node as a T, or nullptr if it is another kind of node.
    template<typename T, typename Node>
    const T* as(const std::shared_ptr<Node>& node) {
        return dynamic_cast<const T*>(node.get());
    }

    /// The declaration that a statement holds, or nullptr.
    inline const AST::DeclarationNode<ZOffsetType>* declaration_in(
        const ZStatement& statement) {
        const auto* node =
            as<Stmt::DeclarationStatement<ZOffsetType>>(statement);
        return node != nullptr ? node->get().get() : nullptr;
    }

    /// The top-level statements of a file.
    inline std::vector<ZStatement> statements_of(const ParsedFile& file) {
        std::vector<ZStatement> statements;
        statements.reserve(file.module.size());
        for (const auto& node: file.module) {
            statements.push_back(
                std::static_pointer_cast<AST::StatementNode<ZOffsetType>>(
                    node));
        }
        return statements;
    }
}  // namespace Z::Mana::Syntax
