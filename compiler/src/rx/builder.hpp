#pragma once

#include <any>
#include <memory>
#include <string>
#include <vector>

#include "RxParserBaseVisitor.h"

#include "rx/ast.hpp"

namespace rx {

class AstBuilder final : public RxParserBaseVisitor {
public:
    std::any visitCrate(RxParser::CrateContext* ctx) override;
    std::any visitItem(RxParser::ItemContext* ctx) override;
    std::any visitUseDeclaration(RxParser::UseDeclarationContext* ctx) override;
    std::any visitUseTree(RxParser::UseTreeContext* ctx) override;
    std::any visitFunctionDefinition(RxParser::FunctionDefinitionContext* ctx) override;
    std::any visitFunctionParam(RxParser::FunctionParamContext* ctx) override;
    std::any visitSelfParam(RxParser::SelfParamContext* ctx) override;
    std::any visitStructDefinition(RxParser::StructDefinitionContext* ctx) override;
    std::any visitStructField(RxParser::StructFieldContext* ctx) override;
    std::any visitConstantItem(RxParser::ConstantItemContext* ctx) override;
    std::any visitInherentImpl(RxParser::InherentImplContext* ctx) override;
    std::any visitAssociatedItem(RxParser::AssociatedItemContext* ctx) override;
    std::any visitTypeRef(RxParser::TypeRefContext* ctx) override;
    std::any visitReferenceType(RxParser::ReferenceTypeContext* ctx) override;
    std::any visitArrayType(RxParser::ArrayTypeContext* ctx) override;
    std::any visitClosedCastType(RxParser::ClosedCastTypeContext* ctx) override;
    std::any visitGenericArg(RxParser::GenericArgContext* ctx) override;
    std::any visitConstValue(RxParser::ConstValueContext* ctx) override;
    std::any visitMagnitude(RxParser::MagnitudeContext* ctx) override;
    std::any visitBlockExpression(RxParser::BlockExpressionContext* ctx) override;
    std::any visitStatement(RxParser::StatementContext* ctx) override;
    std::any visitLetStatement(RxParser::LetStatementContext* ctx) override;
    std::any visitExpressionWithBlock(RxParser::ExpressionWithBlockContext* ctx) override;
    std::any visitIfExpression(RxParser::IfExpressionContext* ctx) override;
    std::any visitPrimaryExpression(RxParser::PrimaryExpressionContext* ctx) override;
    std::any visitNonBlockPrimary(RxParser::NonBlockPrimaryContext* ctx) override;
    std::any visitConditionPrimary(RxParser::ConditionPrimaryContext* ctx) override;
    std::any visitConditionPrimaryWithoutBareBlock(
        RxParser::ConditionPrimaryWithoutBareBlockContext* ctx) override;
    std::any visitLiteralExpression(RxParser::LiteralExpressionContext* ctx) override;
    std::any visitArrayExpression(RxParser::ArrayExpressionContext* ctx) override;
    std::any visitExpression(RxParser::ExpressionContext* ctx) override;
    std::any visitPostfixExpression(RxParser::PostfixExpressionContext* ctx) override;
    std::any visitPostfixSuffix(RxParser::PostfixSuffixContext* ctx) override;
    std::any visitAssignmentExpression(RxParser::AssignmentExpressionContext* ctx) override;
    std::any visitLogicalOrExpression(RxParser::LogicalOrExpressionContext* ctx) override;
    std::any visitLogicalAndExpression(RxParser::LogicalAndExpressionContext* ctx) override;
    std::any visitComparisonExpression(RxParser::ComparisonExpressionContext* ctx) override;
    std::any visitBitOrExpression(RxParser::BitOrExpressionContext* ctx) override;
    std::any visitClosedBitOrExpression(RxParser::ClosedBitOrExpressionContext* ctx) override;
    std::any visitBitXorExpression(RxParser::BitXorExpressionContext* ctx) override;
    std::any visitClosedBitXorExpression(RxParser::ClosedBitXorExpressionContext* ctx) override;
    std::any visitBitAndExpression(RxParser::BitAndExpressionContext* ctx) override;
    std::any visitClosedBitAndExpression(RxParser::ClosedBitAndExpressionContext* ctx) override;
    std::any visitShiftExpression(RxParser::ShiftExpressionContext* ctx) override;
    std::any visitClosedShiftExpression(RxParser::ClosedShiftExpressionContext* ctx) override;
    std::any visitAdditiveExpression(RxParser::AdditiveExpressionContext* ctx) override;
    std::any visitClosedAdditiveExpression(RxParser::ClosedAdditiveExpressionContext* ctx) override;
    std::any visitMultiplicativeExpression(RxParser::MultiplicativeExpressionContext* ctx) override;
    std::any visitClosedMultiplicativeExpression(
        RxParser::ClosedMultiplicativeExpressionContext* ctx) override;
    std::any visitCastExpression(RxParser::CastExpressionContext* ctx) override;
    std::any visitClosedCastExpression(RxParser::ClosedCastExpressionContext* ctx) override;
    std::any visitUnaryExpression(RxParser::UnaryExpressionContext* ctx) override;
    std::any visitConditionExpression(RxParser::ConditionExpressionContext* ctx) override;
    std::any visitConditionAssignmentExpression(
        RxParser::ConditionAssignmentExpressionContext* ctx) override;
    std::any visitConditionLogicalOrExpression(
        RxParser::ConditionLogicalOrExpressionContext* ctx) override;
    std::any visitConditionLogicalAndExpression(
        RxParser::ConditionLogicalAndExpressionContext* ctx) override;
    std::any visitConditionComparisonExpression(
        RxParser::ConditionComparisonExpressionContext* ctx) override;
    std::any visitConditionBitOrExpression(RxParser::ConditionBitOrExpressionContext* ctx) override;
    std::any visitConditionClosedBitOrExpression(
        RxParser::ConditionClosedBitOrExpressionContext* ctx) override;
    std::any visitConditionBitXorExpression(RxParser::ConditionBitXorExpressionContext* ctx) override;
    std::any visitConditionClosedBitXorExpression(
        RxParser::ConditionClosedBitXorExpressionContext* ctx) override;
    std::any visitConditionBitAndExpression(RxParser::ConditionBitAndExpressionContext* ctx) override;
    std::any visitConditionClosedBitAndExpression(
        RxParser::ConditionClosedBitAndExpressionContext* ctx) override;
    std::any visitConditionShiftExpression(RxParser::ConditionShiftExpressionContext* ctx) override;
    std::any visitConditionClosedShiftExpression(
        RxParser::ConditionClosedShiftExpressionContext* ctx) override;
    std::any visitConditionAdditiveExpression(
        RxParser::ConditionAdditiveExpressionContext* ctx) override;
    std::any visitConditionClosedAdditiveExpression(
        RxParser::ConditionClosedAdditiveExpressionContext* ctx) override;
    std::any visitConditionMultiplicativeExpression(
        RxParser::ConditionMultiplicativeExpressionContext* ctx) override;
    std::any visitConditionClosedMultiplicativeExpression(
        RxParser::ConditionClosedMultiplicativeExpressionContext* ctx) override;
    std::any visitConditionCastExpression(RxParser::ConditionCastExpressionContext* ctx) override;
    std::any visitConditionClosedCastExpression(
        RxParser::ConditionClosedCastExpressionContext* ctx) override;
    std::any visitConditionUnaryExpression(RxParser::ConditionUnaryExpressionContext* ctx) override;
    std::any visitConditionPostfixExpression(
        RxParser::ConditionPostfixExpressionContext* ctx) override;
    std::any visitConditionBreakExpression(RxParser::ConditionBreakExpressionContext* ctx) override;
    std::any visitConditionBreakAssignmentExpression(
        RxParser::ConditionBreakAssignmentExpressionContext* ctx) override;
    std::any visitConditionBreakLogicalOrExpression(
        RxParser::ConditionBreakLogicalOrExpressionContext* ctx) override;
    std::any visitConditionBreakLogicalAndExpression(
        RxParser::ConditionBreakLogicalAndExpressionContext* ctx) override;
    std::any visitConditionBreakComparisonExpression(
        RxParser::ConditionBreakComparisonExpressionContext* ctx) override;
    std::any visitConditionBreakBitOrExpression(
        RxParser::ConditionBreakBitOrExpressionContext* ctx) override;
    std::any visitConditionBreakClosedBitOrExpression(
        RxParser::ConditionBreakClosedBitOrExpressionContext* ctx) override;
    std::any visitConditionBreakBitXorExpression(
        RxParser::ConditionBreakBitXorExpressionContext* ctx) override;
    std::any visitConditionBreakClosedBitXorExpression(
        RxParser::ConditionBreakClosedBitXorExpressionContext* ctx) override;
    std::any visitConditionBreakBitAndExpression(
        RxParser::ConditionBreakBitAndExpressionContext* ctx) override;
    std::any visitConditionBreakClosedBitAndExpression(
        RxParser::ConditionBreakClosedBitAndExpressionContext* ctx) override;
    std::any visitConditionBreakShiftExpression(
        RxParser::ConditionBreakShiftExpressionContext* ctx) override;
    std::any visitConditionBreakClosedShiftExpression(
        RxParser::ConditionBreakClosedShiftExpressionContext* ctx) override;
    std::any visitConditionBreakAdditiveExpression(
        RxParser::ConditionBreakAdditiveExpressionContext* ctx) override;
    std::any visitConditionBreakClosedAdditiveExpression(
        RxParser::ConditionBreakClosedAdditiveExpressionContext* ctx) override;
    std::any visitConditionBreakMultiplicativeExpression(
        RxParser::ConditionBreakMultiplicativeExpressionContext* ctx) override;
    std::any visitConditionBreakClosedMultiplicativeExpression(
        RxParser::ConditionBreakClosedMultiplicativeExpressionContext* ctx) override;
    std::any visitConditionBreakCastExpression(
        RxParser::ConditionBreakCastExpressionContext* ctx) override;
    std::any visitConditionBreakClosedCastExpression(
        RxParser::ConditionBreakClosedCastExpressionContext* ctx) override;
    std::any visitConditionBreakUnaryExpression(
        RxParser::ConditionBreakUnaryExpressionContext* ctx) override;
    std::any visitConditionBreakPostfixExpression(
        RxParser::ConditionBreakPostfixExpressionContext* ctx) override;
    std::any visitStatementExpression(RxParser::StatementExpressionContext* ctx) override;
    std::any visitStatementAssignmentExpression(
        RxParser::StatementAssignmentExpressionContext* ctx) override;
    std::any visitStatementLogicalOrExpression(
        RxParser::StatementLogicalOrExpressionContext* ctx) override;
    std::any visitStatementLogicalAndExpression(
        RxParser::StatementLogicalAndExpressionContext* ctx) override;
    std::any visitStatementComparisonExpression(
        RxParser::StatementComparisonExpressionContext* ctx) override;
    std::any visitStatementBitOrExpression(RxParser::StatementBitOrExpressionContext* ctx) override;
    std::any visitStatementClosedBitOrExpression(
        RxParser::StatementClosedBitOrExpressionContext* ctx) override;
    std::any visitStatementBitXorExpression(RxParser::StatementBitXorExpressionContext* ctx) override;
    std::any visitStatementClosedBitXorExpression(
        RxParser::StatementClosedBitXorExpressionContext* ctx) override;
    std::any visitStatementBitAndExpression(RxParser::StatementBitAndExpressionContext* ctx) override;
    std::any visitStatementClosedBitAndExpression(
        RxParser::StatementClosedBitAndExpressionContext* ctx) override;
    std::any visitStatementShiftExpression(RxParser::StatementShiftExpressionContext* ctx) override;
    std::any visitStatementClosedShiftExpression(
        RxParser::StatementClosedShiftExpressionContext* ctx) override;
    std::any visitStatementAdditiveExpression(
        RxParser::StatementAdditiveExpressionContext* ctx) override;
    std::any visitStatementClosedAdditiveExpression(
        RxParser::StatementClosedAdditiveExpressionContext* ctx) override;
    std::any visitStatementMultiplicativeExpression(
        RxParser::StatementMultiplicativeExpressionContext* ctx) override;
    std::any visitStatementClosedMultiplicativeExpression(
        RxParser::StatementClosedMultiplicativeExpressionContext* ctx) override;
    std::any visitStatementCastExpression(RxParser::StatementCastExpressionContext* ctx) override;
    std::any visitStatementClosedCastExpression(
        RxParser::StatementClosedCastExpressionContext* ctx) override;
    std::any visitStatementUnaryExpression(RxParser::StatementUnaryExpressionContext* ctx) override;
    std::any visitStatementPostfixExpression(
        RxParser::StatementPostfixExpressionContext* ctx) override;

private:
    static ast::Span span(antlr4::ParserRuleContext* ctx);

    // std::any cannot hold move-only types, so visitor results transport raw
    // pointers; ownership is taken by the node's parent unique_ptr.
    template <typename T>
    static std::unique_ptr<T> anyPtr(std::any a) {
        ast::Node* raw = std::any_cast<ast::Node*>(std::move(a));
        T* p = dynamic_cast<T*>(raw);
        if (p == nullptr) {
            delete raw;
            throw std::bad_cast();
        }
        return std::unique_ptr<T>(p);
    }

    template <typename T>
    static std::any anyOfPtr(std::unique_ptr<T> p) {
        return std::any(static_cast<ast::Node*>(p.release()));
    }

    template <typename T, typename... Args>
    static std::any makeAny(Args&&... args) {
        return std::any(static_cast<ast::Node*>(new T(std::forward<Args>(args)...)));
    }

    std::unique_ptr<ast::ExprNode> expr(antlr4::tree::ParseTree* t) {
        return anyPtr<ast::ExprNode>(t->accept(this));
    }

    std::unique_ptr<ast::StmtNode> stmt(antlr4::tree::ParseTree* t) {
        return anyPtr<ast::StmtNode>(t->accept(this));
    }

    std::unique_ptr<ast::TypeRefNode> type(antlr4::ParserRuleContext* ctx) {
        return anyPtr<ast::TypeRefNode>(ctx->accept(this));
    }

    std::unique_ptr<ast::ExprNode> fold(antlr4::ParserRuleContext* ctx, ast::BinOp op);
    std::unique_ptr<ast::ExprNode> foldShift(antlr4::ParserRuleContext* ctx);
    std::unique_ptr<ast::ExprNode> foldMixed(antlr4::ParserRuleContext* ctx);
    std::unique_ptr<ast::ExprNode> foldCast(antlr4::ParserRuleContext* ctx);
    std::any assignment(antlr4::ParserRuleContext* ctx, antlr4::ParserRuleContext* lhs,
                        RxParser::AssignmentOperatorContext* op, antlr4::ParserRuleContext* rhs);
    ast::AssignOp assignOp(RxParser::AssignmentOperatorContext* c);
    std::any comparison(antlr4::ParserRuleContext* ctx, antlr4::ParserRuleContext* lhs,
                        RxParser::ComparisonExceptLtContext* cmp, antlr4::ParserRuleContext* rhs);
    ast::BinOp compOp(RxParser::ComparisonExceptLtContext* c);
    std::any unary(antlr4::ParserRuleContext* ctx, RxParser::UnaryOperatorContext* op,
                   antlr4::ParserRuleContext* operand);
    ast::UnOp unOp(RxParser::UnaryOperatorContext* c);
    std::unique_ptr<ast::ExprNode> applySuffix(std::unique_ptr<ast::ExprNode> base,
                                               antlr4::ParserRuleContext* suffix);
    std::unique_ptr<ast::ExprNode> applyDot(std::unique_ptr<ast::ExprNode> base,
                                            RxParser::DotSuffixContext* d);
    std::unique_ptr<ast::ExprNode> postfixChain(antlr4::ParserRuleContext* ctx);
    std::vector<std::unique_ptr<ast::ExprNode>> args(RxParser::CallArgumentsContext* ctx);
    ast::TypePath path(RxParser::PathInExpressionContext* ctx);
    ast::TypePath typePath(RxParser::TypePathContext* ctx);
    std::vector<std::unique_ptr<ast::GenericArgNode>> genericArgs(
        RxParser::GenericArgsContext* ctx);
    ast::Binding binding(RxParser::IdentifierBindingContext* ctx);
    std::vector<std::string> usePath(RxParser::UsePathContext* ctx);
};

}
