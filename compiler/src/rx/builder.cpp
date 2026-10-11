#include "rx/builder.hpp"

#include <utility>

#include "RxLexer.h"
#include "RxParser.h"

namespace rx {

namespace {
using ast::BinOp;
using ast::UnOp;
using ast::AssignOp;
} // namespace

ast::Span AstBuilder::span(antlr4::ParserRuleContext* ctx) {
    antlr4::Token* start = ctx->getStart();
    antlr4::Token* stop = ctx->getStop();
    if (start == nullptr || stop == nullptr) {
        return ast::Span{0, 0, 0, 0};
    }
    return ast::Span{
        (int)start->getLine(),
        (int)start->getCharPositionInLine() + 1,
        (int)stop->getLine(),
        (int)stop->getCharPositionInLine() + (int)stop->getText().length() + 1,
    };
}

std::unique_ptr<ast::ExprNode> AstBuilder::fold(antlr4::ParserRuleContext* ctx, BinOp op) {
    auto& kids = ctx->children;
    std::unique_ptr<ast::ExprNode> acc = expr(kids[0]);
    for (size_t i = 2; i < kids.size(); i += 2) {
        acc = std::make_unique<ast::Binary>(op, std::move(acc), expr(kids[i]), span(ctx));
    }
    return acc;
}

std::unique_ptr<ast::ExprNode> AstBuilder::foldShift(antlr4::ParserRuleContext* ctx) {
    auto& kids = ctx->children;
    std::unique_ptr<ast::ExprNode> acc = expr(kids[0]);
    for (size_t i = 1; i + 1 < kids.size(); i += 2) {
        BinOp op = dynamic_cast<RxParser::ShiftRightContext*>(kids[i]) != nullptr ? BinOp::SHR
                                                                                 : BinOp::SHL;
        acc = std::make_unique<ast::Binary>(op, std::move(acc), expr(kids[i + 1]), span(ctx));
    }
    return acc;
}

std::unique_ptr<ast::ExprNode> AstBuilder::foldMixed(antlr4::ParserRuleContext* ctx) {
    auto& kids = ctx->children;
    std::unique_ptr<ast::ExprNode> acc = expr(kids[0]);
    for (size_t i = 1; i + 1 < kids.size(); i += 2) {
        BinOp op;
        if (auto* a = dynamic_cast<RxParser::AdditiveOperatorContext*>(kids[i])) {
            op = a->MINUS() != nullptr ? BinOp::SUB : BinOp::ADD;
        } else {
            auto* m = dynamic_cast<RxParser::MultiplicativeOperatorContext*>(kids[i]);
            op = m->STAR() != nullptr ? BinOp::MUL : m->SLASH() != nullptr ? BinOp::DIV
                                                                           : BinOp::REM;
        }
        acc = std::make_unique<ast::Binary>(op, std::move(acc), expr(kids[i + 1]), span(ctx));
    }
    return acc;
}

std::unique_ptr<ast::ExprNode> AstBuilder::foldCast(antlr4::ParserRuleContext* ctx) {
    auto& kids = ctx->children;
    std::unique_ptr<ast::ExprNode> acc = expr(kids[0]);
    for (size_t i = 2; i < kids.size(); i += 2) {
        acc = std::make_unique<ast::Cast>(std::move(acc),
                                          type(dynamic_cast<antlr4::ParserRuleContext*>(kids[i])),
                                          span(ctx));
    }
    return acc;
}

std::any AstBuilder::assignment(antlr4::ParserRuleContext* ctx, antlr4::ParserRuleContext* lhs,
                                RxParser::AssignmentOperatorContext* op,
                                antlr4::ParserRuleContext* rhs) {
    if (op == nullptr) {
        return lhs->accept(this);
    }
    return makeAny<ast::Assign>(assignOp(op), expr(lhs), expr(rhs), span(op));
}

AssignOp AstBuilder::assignOp(RxParser::AssignmentOperatorContext* c) {
    if (c->equalsSign() != nullptr) {
        return AssignOp::ASSIGN;
    }
    if (c->PLUS_ASSIGN() != nullptr) {
        return AssignOp::ADD;
    }
    if (c->MINUS_ASSIGN() != nullptr) {
        return AssignOp::SUB;
    }
    if (c->STAR_ASSIGN() != nullptr) {
        return AssignOp::MUL;
    }
    if (c->SLASH_ASSIGN() != nullptr) {
        return AssignOp::DIV;
    }
    if (c->PERCENT_ASSIGN() != nullptr) {
        return AssignOp::REM;
    }
    if (c->AMP_ASSIGN() != nullptr) {
        return AssignOp::BITAND;
    }
    if (c->PIPE_ASSIGN() != nullptr) {
        return AssignOp::BITOR;
    }
    if (c->CARET_ASSIGN() != nullptr) {
        return AssignOp::BITXOR;
    }
    if (c->SHL_ASSIGN() != nullptr) {
        return AssignOp::SHL;
    }
    return AssignOp::SHR; // GT GT_SECOND SHR_EQ, i.e. >>=
}

std::any AstBuilder::comparison(antlr4::ParserRuleContext* ctx, antlr4::ParserRuleContext* lhs,
                                RxParser::ComparisonExceptLtContext* cmp,
                                antlr4::ParserRuleContext* rhs) {
    if (cmp == nullptr) {
        return lhs->accept(this);
    }
    return makeAny<ast::Binary>(compOp(cmp), expr(lhs), expr(rhs), span(cmp));
}

BinOp AstBuilder::compOp(RxParser::ComparisonExceptLtContext* c) {
    if (c->EQEQ() != nullptr) {
        return BinOp::EQ;
    }
    if (c->NE() != nullptr) {
        return BinOp::NE;
    }
    if (c->LE() != nullptr) {
        return BinOp::LE;
    }
    if (c->GE_EQ() != nullptr) {
        return BinOp::GE; // GT GE_EQ, i.e. >=
    }
    if (c->SHR_EQ() != nullptr) {
        return BinOp::SHREQ; // GT_SECOND SHR_EQ, i.e. >>= (unreachable)
    }
    return c->genericClose()->GT_SECOND() != nullptr ? BinOp::SHR : BinOp::GT;
}

std::any AstBuilder::unary(antlr4::ParserRuleContext* ctx, RxParser::UnaryOperatorContext* op,
                           antlr4::ParserRuleContext* operand) {
    if (op == nullptr) {
        return operand->accept(this);
    }
    return makeAny<ast::Unary>(unOp(op), expr(operand), span(ctx));
}

UnOp AstBuilder::unOp(RxParser::UnaryOperatorContext* c) {
    if (c->MINUS() != nullptr) {
        return UnOp::NEG;
    }
    if (c->NOT() != nullptr) {
        return UnOp::NOT;
    }
    if (c->STAR() != nullptr) {
        return UnOp::DEREF;
    }
    bool deep = c->ANDAND() != nullptr;
    bool mut = c->MUT() != nullptr;
    if (deep) {
        return mut ? UnOp::REF2_MUT : UnOp::REF2;
    }
    return mut ? UnOp::REF_MUT : UnOp::REF;
}

std::unique_ptr<ast::ExprNode> AstBuilder::applySuffix(std::unique_ptr<ast::ExprNode> base,
                                                       antlr4::ParserRuleContext* suffix) {
    if (auto* p = dynamic_cast<RxParser::PostfixSuffixContext*>(suffix)) {
        if (p->callArguments() != nullptr) {
            return std::make_unique<ast::Call>(std::move(base), args(p->callArguments()), span(p));
        }
        if (p->dotSuffix() != nullptr) {
            return applyDot(std::move(base), p->dotSuffix());
        }
        return std::make_unique<ast::Index>(std::move(base),
                                            expr(dynamic_cast<antlr4::ParserRuleContext*>(
                                                p->expression())),
                                            span(p));
    }
    return applyDot(std::move(base), dynamic_cast<RxParser::DotSuffixContext*>(suffix));
}

std::unique_ptr<ast::ExprNode> AstBuilder::applyDot(std::unique_ptr<ast::ExprNode> base,
                                                    RxParser::DotSuffixContext* d) {
    if (d->callArguments() != nullptr) {
        RxParser::PathExprSegmentContext* seg = d->pathExprSegment();
        std::vector<std::unique_ptr<ast::GenericArgNode>> turbofish =
            seg->genericArgs() != nullptr ? genericArgs(seg->genericArgs())
                                          : std::vector<std::unique_ptr<ast::GenericArgNode>>{};
        return std::make_unique<ast::MethodCall>(std::move(base),
                                                 seg->pathIdentSegment()->getText(),
                                                 std::move(turbofish), args(d->callArguments()),
                                                 span(d));
    }
    return std::make_unique<ast::FieldExpr>(std::move(base), d->identifier()->getText(), span(d));
}

std::unique_ptr<ast::ExprNode> AstBuilder::postfixChain(antlr4::ParserRuleContext* ctx) {
    auto& kids = ctx->children;
    std::unique_ptr<ast::ExprNode> acc = expr(kids[0]);
    for (size_t i = 1; i < kids.size(); i++) {
        acc = applySuffix(std::move(acc), dynamic_cast<antlr4::ParserRuleContext*>(kids[i]));
    }
    return acc;
}

std::vector<std::unique_ptr<ast::ExprNode>> AstBuilder::args(RxParser::CallArgumentsContext* ctx) {
    std::vector<std::unique_ptr<ast::ExprNode>> out;
    out.reserve(ctx->expression().size());
    for (RxParser::ExpressionContext* e : ctx->expression()) {
        out.push_back(expr(e));
    }
    return out;
}

ast::TypePath AstBuilder::path(RxParser::PathInExpressionContext* ctx) {
    std::vector<ast::TypePathSegment> segs;
    segs.reserve(ctx->pathExprSegment().size());
    for (RxParser::PathExprSegmentContext* s : ctx->pathExprSegment()) {
        segs.emplace_back(s->pathIdentSegment()->getText(),
                          s->genericArgs() != nullptr
                              ? genericArgs(s->genericArgs())
                              : std::vector<std::unique_ptr<ast::GenericArgNode>>{},
                          span(s));
    }
    return ast::TypePath(std::move(segs), span(ctx));
}

ast::TypePath AstBuilder::typePath(RxParser::TypePathContext* ctx) {
    std::vector<ast::TypePathSegment> segs;
    segs.reserve(ctx->typePathSegment().size());
    for (RxParser::TypePathSegmentContext* s : ctx->typePathSegment()) {
        segs.emplace_back(s->pathIdentSegment()->getText(),
                          s->genericArgs() != nullptr
                              ? genericArgs(s->genericArgs())
                              : std::vector<std::unique_ptr<ast::GenericArgNode>>{},
                          span(s));
    }
    return ast::TypePath(std::move(segs), span(ctx));
}

std::vector<std::unique_ptr<ast::GenericArgNode>> AstBuilder::genericArgs(
    RxParser::GenericArgsContext* ctx) {
    std::vector<std::unique_ptr<ast::GenericArgNode>> out;
    out.reserve(ctx->genericArg().size());
    for (RxParser::GenericArgContext* g : ctx->genericArg()) {
        out.push_back(anyPtr<ast::GenericArgNode>(g->accept(this)));
    }
    return out;
}

ast::Binding AstBuilder::binding(RxParser::IdentifierBindingContext* ctx) {
    return ast::Binding(ctx->MUT() != nullptr, ctx->identifier()->getText(), span(ctx));
}

std::vector<std::string> AstBuilder::usePath(RxParser::UsePathContext* ctx) {
    std::vector<std::string> out;
    out.reserve(ctx->usePathSegment().size());
    for (RxParser::UsePathSegmentContext* s : ctx->usePathSegment()) {
        out.push_back(s->getText());
    }
    return out;
}

// --------------------------------------------------------------------- crate

std::any AstBuilder::visitCrate(RxParser::CrateContext* ctx) {
    std::vector<std::unique_ptr<ast::ItemNode>> items;
    items.reserve(ctx->item().size());
    for (RxParser::ItemContext* i : ctx->item()) {
        items.push_back(anyPtr<ast::ItemNode>(i->accept(this)));
    }
    return makeAny<ast::Crate>(std::move(items), span(ctx));
}

std::any AstBuilder::visitItem(RxParser::ItemContext* ctx) {
    return dynamic_cast<antlr4::ParserRuleContext*>(ctx->children[0])->accept(this);
}

// ---------------------------------------------------------------------- use

std::any AstBuilder::visitUseDeclaration(RxParser::UseDeclarationContext* ctx) {
    return makeAny<ast::UseDecl>(anyPtr<ast::UseTree>(ctx->useTree()->accept(this)), span(ctx));
}

std::any AstBuilder::visitUseTree(RxParser::UseTreeContext* ctx) {
    if (ctx->STAR() != nullptr) {
        return makeAny<ast::UseTree>(
            ctx->usePath() != nullptr ? usePath(ctx->usePath()) : std::vector<std::string>{}, true,
            std::vector<std::unique_ptr<ast::UseTree>>{}, std::optional<std::string>{}, span(ctx));
    }
    if (ctx->LBRACE() != nullptr) {
        std::vector<std::unique_ptr<ast::UseTree>> group;
        group.reserve(ctx->useTree().size());
        for (RxParser::UseTreeContext* t : ctx->useTree()) {
            group.push_back(anyPtr<ast::UseTree>(t->accept(this)));
        }
        return makeAny<ast::UseTree>(
            ctx->usePath() != nullptr ? usePath(ctx->usePath()) : std::vector<std::string>{}, false,
            std::move(group), std::optional<std::string>{}, span(ctx));
    }
    std::optional<std::string> alias;
    if (ctx->AS() != nullptr) {
        alias = ctx->identifier() != nullptr ? ctx->identifier()->getText() : std::string("_");
    }
    return makeAny<ast::UseTree>(usePath(ctx->usePath()), false,
                                 std::vector<std::unique_ptr<ast::UseTree>>{}, std::move(alias),
                                 span(ctx));
}

// ------------------------------------------------------------------- items

std::any AstBuilder::visitFunctionDefinition(RxParser::FunctionDefinitionContext* ctx) {
    std::vector<std::unique_ptr<ast::ParamNode>> params;
    if (ctx->functionParameters() != nullptr) {
        if (ctx->functionParameters()->selfParam() != nullptr) {
            params.push_back(anyPtr<ast::ParamNode>(
                ctx->functionParameters()->selfParam()->accept(this)));
        }
        for (RxParser::FunctionParamContext* f : ctx->functionParameters()->functionParam()) {
            params.push_back(anyPtr<ast::ParamNode>(f->accept(this)));
        }
    }
    std::unique_ptr<ast::TypeRefNode> ret =
        ctx->typeRef() != nullptr ? type(ctx->typeRef()) : nullptr;
    std::unique_ptr<ast::Block> body = anyPtr<ast::Block>(ctx->blockExpression()->accept(this));
    return makeAny<ast::Function>(ctx->identifier()->getText(), std::move(params), std::move(ret),
                                  std::move(body), span(ctx));
}

std::any AstBuilder::visitFunctionParam(RxParser::FunctionParamContext* ctx) {
    return makeAny<ast::ValueParam>(binding(ctx->identifierBinding()), type(ctx->typeRef()),
                                    span(ctx));
}

std::any AstBuilder::visitSelfParam(RxParser::SelfParamContext* ctx) {
    return makeAny<ast::SelfParam>(ctx->AMP() != nullptr, ctx->MUT() != nullptr, span(ctx));
}

std::any AstBuilder::visitStructDefinition(RxParser::StructDefinitionContext* ctx) {
    std::vector<std::string> derives;
    for (RxParser::OuterAttributeContext* a : ctx->outerAttribute()) {
        for (RxParser::DeriveNameContext* d : a->deriveName()) {
            derives.push_back(d->getText());
        }
    }
    std::vector<std::unique_ptr<ast::FieldNode>> fields;
    fields.reserve(ctx->structField().size());
    for (RxParser::StructFieldContext* f : ctx->structField()) {
        fields.push_back(anyPtr<ast::FieldNode>(f->accept(this)));
    }
    return makeAny<ast::StructDef>(std::move(derives), ctx->identifier()->getText(),
                                   std::move(fields), span(ctx));
}

std::any AstBuilder::visitStructField(RxParser::StructFieldContext* ctx) {
    return makeAny<ast::FieldNode>(ctx->identifier()->getText(), type(ctx->typeRef()), span(ctx));
}

std::any AstBuilder::visitConstantItem(RxParser::ConstantItemContext* ctx) {
    return makeAny<ast::ConstItem>(ctx->identifier()->getText(), type(ctx->typeRef()),
                                   anyPtr<ast::ConstValueNode>(ctx->constValue()->accept(this)),
                                   span(ctx));
}

std::any AstBuilder::visitInherentImpl(RxParser::InherentImplContext* ctx) {
    std::vector<std::unique_ptr<ast::ImplItemNode>> items;
    items.reserve(ctx->associatedItem().size());
    for (RxParser::AssociatedItemContext* a : ctx->associatedItem()) {
        items.push_back(anyPtr<ast::ImplItemNode>(a->accept(this)));
    }
    return makeAny<ast::ImplBlock>(type(ctx->typeRef()), std::move(items), span(ctx));
}

std::any AstBuilder::visitAssociatedItem(RxParser::AssociatedItemContext* ctx) {
    if (ctx->constantItem() != nullptr) {
        return makeAny<ast::ImplConst>(anyPtr<ast::ConstItem>(ctx->constantItem()->accept(this)),
                                       span(ctx));
    }
    return makeAny<ast::ImplFunction>(
        anyPtr<ast::Function>(ctx->functionDefinition()->accept(this)), span(ctx));
}

// -------------------------------------------------------------------- types

std::any AstBuilder::visitTypeRef(RxParser::TypeRefContext* ctx) {
    if (ctx->typePath() != nullptr) {
        return makeAny<ast::PathType>(typePath(ctx->typePath()), span(ctx));
    }
    if (ctx->referenceType() != nullptr) {
        return ctx->referenceType()->accept(this);
    }
    if (ctx->arrayType() != nullptr) {
        return ctx->arrayType()->accept(this);
    }
    if (ctx->typeRef() != nullptr) {
        return makeAny<ast::ParenType>(type(ctx->typeRef()), span(ctx));
    }
    return makeAny<ast::UnitType>(span(ctx));
}

std::any AstBuilder::visitReferenceType(RxParser::ReferenceTypeContext* ctx) {
    int depth = ctx->ANDAND() != nullptr ? 2 : 1;
    return makeAny<ast::RefType>(depth, ctx->MUT() != nullptr, type(ctx->typeRef()), span(ctx));
}

std::any AstBuilder::visitArrayType(RxParser::ArrayTypeContext* ctx) {
    return makeAny<ast::ArrayType>(type(ctx->typeRef()),
                                   anyPtr<ast::ConstValueNode>(ctx->constValue()->accept(this)),
                                   span(ctx));
}

std::any AstBuilder::visitClosedCastType(RxParser::ClosedCastTypeContext* ctx) {
    if (ctx->LPAREN() != nullptr) {
        if (ctx->typeRef() != nullptr) {
            return makeAny<ast::ParenType>(type(ctx->typeRef()), span(ctx));
        }
        return makeAny<ast::UnitType>(span(ctx));
    }
    if (ctx->arrayType() != nullptr) {
        return ctx->arrayType()->accept(this);
    }
    if (ctx->AMP() != nullptr || ctx->ANDAND() != nullptr) {
        int depth = ctx->ANDAND() != nullptr ? 2 : 1;
        return makeAny<ast::RefType>(depth, ctx->MUT() != nullptr, type(ctx->closedCastType()),
                                     span(ctx));
    }
    std::vector<ast::TypePathSegment> segs;
    for (RxParser::TypePathSegmentContext* s : ctx->typePathSegment()) {
        segs.emplace_back(s->pathIdentSegment()->getText(),
                          s->genericArgs() != nullptr
                              ? genericArgs(s->genericArgs())
                              : std::vector<std::unique_ptr<ast::GenericArgNode>>{},
                          span(s));
    }
    segs.emplace_back(ctx->pathIdentSegment()->getText(),
                      ctx->genericArgs() != nullptr
                          ? genericArgs(ctx->genericArgs())
                          : std::vector<std::unique_ptr<ast::GenericArgNode>>{},
                      span(ctx->pathIdentSegment()));
    return makeAny<ast::PathType>(ast::TypePath(std::move(segs), span(ctx)), span(ctx));
}

std::any AstBuilder::visitGenericArg(RxParser::GenericArgContext* ctx) {
    if (ctx->typeRef() != nullptr) {
        return makeAny<ast::TypeArg>(type(ctx->typeRef()), span(ctx));
    }
    return makeAny<ast::LifetimeArg>(ctx->lifetime()->getText(), span(ctx));
}

// --------------------------------------------------------------- const eval

std::any AstBuilder::visitConstValue(RxParser::ConstValueContext* ctx) {
    if (ctx->INTEGER_LITERAL() != nullptr) {
        return makeAny<ast::IntConst>(ctx->INTEGER_LITERAL()->getText(), span(ctx));
    }
    if (ctx->TRUE() != nullptr) {
        return makeAny<ast::BoolConst>(true, span(ctx));
    }
    if (ctx->FALSE() != nullptr) {
        return makeAny<ast::BoolConst>(false, span(ctx));
    }
    if (ctx->pathInExpression() != nullptr) {
        return makeAny<ast::PathConst>(path(ctx->pathInExpression()), span(ctx));
    }
    if (ctx->magnitude() != nullptr) {
        return makeAny<ast::NegConst>(anyPtr<ast::ConstValueNode>(ctx->magnitude()->accept(this)),
                                      span(ctx));
    }
    return makeAny<ast::ParenConst>(anyPtr<ast::ConstValueNode>(ctx->constValue()->accept(this)),
                                    span(ctx));
}

std::any AstBuilder::visitMagnitude(RxParser::MagnitudeContext* ctx) {
    if (ctx->INTEGER_LITERAL() != nullptr) {
        return makeAny<ast::IntConst>(ctx->INTEGER_LITERAL()->getText(), span(ctx));
    }
    if (ctx->pathInExpression() != nullptr) {
        return makeAny<ast::PathConst>(path(ctx->pathInExpression()), span(ctx));
    }
    return ctx->magnitude()->accept(this);
}

// --------------------------------------------------------------- statements

std::any AstBuilder::visitBlockExpression(RxParser::BlockExpressionContext* ctx) {
    std::vector<std::unique_ptr<ast::StmtNode>> stmts;
    stmts.reserve(ctx->statement().size());
    for (RxParser::StatementContext* s : ctx->statement()) {
        stmts.push_back(stmt(s));
    }
    std::unique_ptr<ast::ExprNode> tail =
        ctx->statementExpression() != nullptr ? expr(ctx->statementExpression()) : nullptr;
    return makeAny<ast::Block>(std::move(stmts), std::move(tail), span(ctx));
}

std::any AstBuilder::visitStatement(RxParser::StatementContext* ctx) {
    if (ctx->letStatement() != nullptr) {
        return ctx->letStatement()->accept(this);
    }
    if (ctx->expressionWithBlock() != nullptr) {
        return makeAny<ast::ExprStmt>(expr(ctx->expressionWithBlock()), span(ctx));
    }
    if (ctx->statementExpression() != nullptr) {
        return makeAny<ast::ExprStmt>(expr(ctx->statementExpression()), span(ctx));
    }
    return makeAny<ast::EmptyStmt>(span(ctx));
}

std::any AstBuilder::visitLetStatement(RxParser::LetStatementContext* ctx) {
    std::unique_ptr<ast::TypeRefNode> ty =
        ctx->typeRef() != nullptr ? type(ctx->typeRef()) : nullptr;
    return makeAny<ast::LetStmt>(binding(ctx->identifierBinding()), std::move(ty),
                                 expr(ctx->expression()), span(ctx));
}

std::any AstBuilder::visitExpressionWithBlock(RxParser::ExpressionWithBlockContext* ctx) {
    if (ctx->ifExpression() != nullptr) {
        return ctx->ifExpression()->accept(this);
    }
    if (ctx->WHILE() != nullptr) {
        return makeAny<ast::While>(expr(ctx->conditionExpression()),
                                   anyPtr<ast::Block>(ctx->blockExpression()->accept(this)),
                                   span(ctx));
    }
    if (ctx->LOOP() != nullptr) {
        return makeAny<ast::Loop>(anyPtr<ast::Block>(ctx->blockExpression()->accept(this)),
                                  span(ctx));
    }
    return ctx->blockExpression()->accept(this);
}

std::any AstBuilder::visitIfExpression(RxParser::IfExpressionContext* ctx) {
    std::unique_ptr<ast::ExprNode> cond = expr(ctx->conditionExpression());
    std::unique_ptr<ast::Block> then_ =
        anyPtr<ast::Block>(ctx->blockExpression(0)->accept(this));
    std::unique_ptr<ast::ExprNode> else_;
    if (ctx->blockExpression().size() > 1) {
        else_ = anyPtr<ast::Block>(ctx->blockExpression(1)->accept(this));
    } else if (ctx->ifExpression() != nullptr) {
        else_ = anyPtr<ast::If>(ctx->ifExpression()->accept(this));
    }
    return makeAny<ast::If>(std::move(cond), std::move(then_), std::move(else_), span(ctx));
}

// ----------------------------------------------------- primary / postfix

std::any AstBuilder::visitPrimaryExpression(RxParser::PrimaryExpressionContext* ctx) {
    return dynamic_cast<antlr4::ParserRuleContext*>(ctx->children[0])->accept(this);
}

std::any AstBuilder::visitNonBlockPrimary(RxParser::NonBlockPrimaryContext* ctx) {
    if (ctx->literalExpression() != nullptr) {
        return ctx->literalExpression()->accept(this);
    }
    if (ctx->pathInExpression() != nullptr) {
        ast::TypePath p = path(ctx->pathInExpression());
        if (ctx->LBRACE() != nullptr) {
            std::vector<std::unique_ptr<ast::StructFieldInit>> fields;
            if (ctx->structExprFields() != nullptr) {
                fields.reserve(ctx->structExprFields()->structExprField().size());
                for (RxParser::StructExprFieldContext* f :
                     ctx->structExprFields()->structExprField()) {
                    fields.push_back(std::make_unique<ast::StructFieldInit>(
                        f->identifier()->getText(), expr(f->expression()), span(f)));
                }
            }
            return makeAny<ast::StructExpr>(std::move(p), std::move(fields), span(ctx));
        }
        return makeAny<ast::Path>(std::move(p), span(ctx));
    }
    if (ctx->arrayExpression() != nullptr) {
        return ctx->arrayExpression()->accept(this);
    }
    if (ctx->BREAK() != nullptr) {
        return makeAny<ast::Break>(ctx->expression() != nullptr ? expr(ctx->expression())
                                                                : nullptr,
                                   span(ctx));
    }
    if (ctx->RETURN() != nullptr) {
        return makeAny<ast::Return>(ctx->expression() != nullptr ? expr(ctx->expression())
                                                                 : nullptr,
                                    span(ctx));
    }
    if (ctx->CONTINUE() != nullptr) {
        return makeAny<ast::Continue>(span(ctx));
    }
    return ctx->expression() != nullptr ? ctx->expression()->accept(this)
                                        : makeAny<ast::Unit>(span(ctx));
}

std::any AstBuilder::visitConditionPrimary(RxParser::ConditionPrimaryContext* ctx) {
    return dynamic_cast<antlr4::ParserRuleContext*>(ctx->children[0])->accept(this);
}

std::any AstBuilder::visitConditionPrimaryWithoutBareBlock(
    RxParser::ConditionPrimaryWithoutBareBlockContext* ctx) {
    if (ctx->literalExpression() != nullptr) {
        return ctx->literalExpression()->accept(this);
    }
    if (ctx->pathInExpression() != nullptr) {
        return makeAny<ast::Path>(path(ctx->pathInExpression()), span(ctx));
    }
    if (ctx->arrayExpression() != nullptr) {
        return ctx->arrayExpression()->accept(this);
    }
    if (ctx->ifExpression() != nullptr) {
        return ctx->ifExpression()->accept(this);
    }
    if (ctx->LOOP() != nullptr) {
        return makeAny<ast::Loop>(anyPtr<ast::Block>(ctx->blockExpression()->accept(this)),
                                  span(ctx));
    }
    if (ctx->WHILE() != nullptr) {
        return makeAny<ast::While>(expr(ctx->conditionExpression()),
                                   anyPtr<ast::Block>(ctx->blockExpression()->accept(this)),
                                   span(ctx));
    }
    if (ctx->BREAK() != nullptr) {
        return makeAny<ast::Break>(
            ctx->conditionBreakExpression() != nullptr ? expr(ctx->conditionBreakExpression())
                                                       : nullptr,
            span(ctx));
    }
    if (ctx->RETURN() != nullptr) {
        return makeAny<ast::Return>(ctx->conditionExpression() != nullptr
                                        ? expr(ctx->conditionExpression())
                                        : nullptr,
                                    span(ctx));
    }
    if (ctx->CONTINUE() != nullptr) {
        return makeAny<ast::Continue>(span(ctx));
    }
    return ctx->expression() != nullptr ? ctx->expression()->accept(this)
                                        : makeAny<ast::Unit>(span(ctx));
}

std::any AstBuilder::visitLiteralExpression(RxParser::LiteralExpressionContext* ctx) {
    if (ctx->INTEGER_LITERAL() != nullptr) {
        return makeAny<ast::IntLit>(ctx->INTEGER_LITERAL()->getText(), span(ctx));
    }
    return makeAny<ast::BoolLit>(ctx->TRUE() != nullptr, span(ctx));
}

std::any AstBuilder::visitArrayExpression(RxParser::ArrayExpressionContext* ctx) {
    if (ctx->expression().empty()) {
        return makeAny<ast::ArrayLit>(std::vector<std::unique_ptr<ast::ExprNode>>{}, span(ctx));
    }
    if (ctx->constValue() != nullptr) {
        return makeAny<ast::ArrayRepeat>(
            expr(ctx->expression(0)), anyPtr<ast::ConstValueNode>(ctx->constValue()->accept(this)),
            span(ctx));
    }
    std::vector<std::unique_ptr<ast::ExprNode>> elems;
    elems.reserve(ctx->expression().size());
    for (RxParser::ExpressionContext* e : ctx->expression()) {
        elems.push_back(expr(e));
    }
    return makeAny<ast::ArrayLit>(std::move(elems), span(ctx));
}

// ------------------------------------------------------- expression chains

std::any AstBuilder::visitExpression(RxParser::ExpressionContext* ctx) {
    return ctx->assignmentExpression()->accept(this);
}

std::any AstBuilder::visitPostfixExpression(RxParser::PostfixExpressionContext* ctx) {
    std::unique_ptr<ast::ExprNode> acc = expr(ctx->primaryExpression());
    for (RxParser::PostfixSuffixContext* s : ctx->postfixSuffix()) {
        acc = applySuffix(std::move(acc), s);
    }
    return anyOfPtr(std::move(acc));
}

std::any AstBuilder::visitPostfixSuffix(RxParser::PostfixSuffixContext* ctx) {
    return dynamic_cast<antlr4::ParserRuleContext*>(ctx->children[0])->accept(this);
}

// ---------------------------------- plain precedence chain (assignment..unary)

std::any AstBuilder::visitAssignmentExpression(RxParser::AssignmentExpressionContext* ctx) {
    return assignment(ctx, ctx->logicalOrExpression(), ctx->assignmentOperator(), ctx->expression());
}

std::any AstBuilder::visitLogicalOrExpression(RxParser::LogicalOrExpressionContext* ctx) {
    return anyOfPtr(fold(ctx, BinOp::OROR));
}

std::any AstBuilder::visitLogicalAndExpression(RxParser::LogicalAndExpressionContext* ctx) {
    return anyOfPtr(fold(ctx, BinOp::ANDAND));
}

std::any AstBuilder::visitComparisonExpression(RxParser::ComparisonExpressionContext* ctx) {
    if (ctx->LT() != nullptr) {
        return makeAny<ast::Binary>(BinOp::LT, expr(ctx->closedBitOrExpression()),
                                    expr(ctx->bitOrExpression(0)), span(ctx));
    }
    return comparison(ctx, ctx->bitOrExpression(0), ctx->comparisonExceptLt(),
                      ctx->bitOrExpression(1));
}

std::any AstBuilder::visitBitOrExpression(RxParser::BitOrExpressionContext* ctx) {
    return anyOfPtr(fold(ctx, BinOp::BITOR));
}

std::any AstBuilder::visitClosedBitOrExpression(RxParser::ClosedBitOrExpressionContext* ctx) {
    return anyOfPtr(fold(ctx, BinOp::BITOR));
}

std::any AstBuilder::visitBitXorExpression(RxParser::BitXorExpressionContext* ctx) {
    return anyOfPtr(fold(ctx, BinOp::BITXOR));
}

std::any AstBuilder::visitClosedBitXorExpression(RxParser::ClosedBitXorExpressionContext* ctx) {
    return anyOfPtr(fold(ctx, BinOp::BITXOR));
}

std::any AstBuilder::visitBitAndExpression(RxParser::BitAndExpressionContext* ctx) {
    return anyOfPtr(fold(ctx, BinOp::BITAND));
}

std::any AstBuilder::visitClosedBitAndExpression(RxParser::ClosedBitAndExpressionContext* ctx) {
    return anyOfPtr(fold(ctx, BinOp::BITAND));
}

std::any AstBuilder::visitShiftExpression(RxParser::ShiftExpressionContext* ctx) {
    return anyOfPtr(foldShift(ctx));
}

std::any AstBuilder::visitClosedShiftExpression(RxParser::ClosedShiftExpressionContext* ctx) {
    return anyOfPtr(foldShift(ctx));
}

std::any AstBuilder::visitAdditiveExpression(RxParser::AdditiveExpressionContext* ctx) {
    return anyOfPtr(foldMixed(ctx));
}

std::any AstBuilder::visitClosedAdditiveExpression(RxParser::ClosedAdditiveExpressionContext* ctx) {
    return anyOfPtr(foldMixed(ctx));
}

std::any AstBuilder::visitMultiplicativeExpression(RxParser::MultiplicativeExpressionContext* ctx) {
    return anyOfPtr(foldMixed(ctx));
}

std::any AstBuilder::visitClosedMultiplicativeExpression(
    RxParser::ClosedMultiplicativeExpressionContext* ctx) {
    return anyOfPtr(foldMixed(ctx));
}

std::any AstBuilder::visitCastExpression(RxParser::CastExpressionContext* ctx) {
    return anyOfPtr(foldCast(ctx));
}

std::any AstBuilder::visitClosedCastExpression(RxParser::ClosedCastExpressionContext* ctx) {
    if (ctx->closedCastType() == nullptr) {
        return ctx->unaryExpression()->accept(this);
    }
    return makeAny<ast::Cast>(expr(ctx->castExpression()), type(ctx->closedCastType()), span(ctx));
}

std::any AstBuilder::visitUnaryExpression(RxParser::UnaryExpressionContext* ctx) {
    if (ctx->unaryOperator() == nullptr) {
        return ctx->postfixExpression()->accept(this);
    }
    return unary(ctx, ctx->unaryOperator(), ctx->unaryExpression());
}

// -------------------------------- condition precedence chain (if/while conds)

std::any AstBuilder::visitConditionExpression(RxParser::ConditionExpressionContext* ctx) {
    return ctx->conditionAssignmentExpression()->accept(this);
}

std::any AstBuilder::visitConditionAssignmentExpression(
    RxParser::ConditionAssignmentExpressionContext* ctx) {
    return assignment(ctx, ctx->conditionLogicalOrExpression(), ctx->assignmentOperator(),
                      ctx->conditionExpression());
}

std::any AstBuilder::visitConditionLogicalOrExpression(
    RxParser::ConditionLogicalOrExpressionContext* ctx) {
    return anyOfPtr(fold(ctx, BinOp::OROR));
}

std::any AstBuilder::visitConditionLogicalAndExpression(
    RxParser::ConditionLogicalAndExpressionContext* ctx) {
    return anyOfPtr(fold(ctx, BinOp::ANDAND));
}

std::any AstBuilder::visitConditionComparisonExpression(
    RxParser::ConditionComparisonExpressionContext* ctx) {
    if (ctx->LT() != nullptr) {
        return makeAny<ast::Binary>(BinOp::LT, expr(ctx->conditionClosedBitOrExpression()),
                                    expr(ctx->conditionBitOrExpression(0)), span(ctx));
    }
    return comparison(ctx, ctx->conditionBitOrExpression(0), ctx->comparisonExceptLt(),
                      ctx->conditionBitOrExpression(1));
}

std::any AstBuilder::visitConditionBitOrExpression(RxParser::ConditionBitOrExpressionContext* ctx) {
    return anyOfPtr(fold(ctx, BinOp::BITOR));
}

std::any AstBuilder::visitConditionClosedBitOrExpression(
    RxParser::ConditionClosedBitOrExpressionContext* ctx) {
    return anyOfPtr(fold(ctx, BinOp::BITOR));
}

std::any AstBuilder::visitConditionBitXorExpression(RxParser::ConditionBitXorExpressionContext* ctx) {
    return anyOfPtr(fold(ctx, BinOp::BITXOR));
}

std::any AstBuilder::visitConditionClosedBitXorExpression(
    RxParser::ConditionClosedBitXorExpressionContext* ctx) {
    return anyOfPtr(fold(ctx, BinOp::BITXOR));
}

std::any AstBuilder::visitConditionBitAndExpression(RxParser::ConditionBitAndExpressionContext* ctx) {
    return anyOfPtr(fold(ctx, BinOp::BITAND));
}

std::any AstBuilder::visitConditionClosedBitAndExpression(
    RxParser::ConditionClosedBitAndExpressionContext* ctx) {
    return anyOfPtr(fold(ctx, BinOp::BITAND));
}

std::any AstBuilder::visitConditionShiftExpression(RxParser::ConditionShiftExpressionContext* ctx) {
    return anyOfPtr(foldShift(ctx));
}

std::any AstBuilder::visitConditionClosedShiftExpression(
    RxParser::ConditionClosedShiftExpressionContext* ctx) {
    return anyOfPtr(foldShift(ctx));
}

std::any AstBuilder::visitConditionAdditiveExpression(
    RxParser::ConditionAdditiveExpressionContext* ctx) {
    return anyOfPtr(foldMixed(ctx));
}

std::any AstBuilder::visitConditionClosedAdditiveExpression(
    RxParser::ConditionClosedAdditiveExpressionContext* ctx) {
    return anyOfPtr(foldMixed(ctx));
}

std::any AstBuilder::visitConditionMultiplicativeExpression(
    RxParser::ConditionMultiplicativeExpressionContext* ctx) {
    return anyOfPtr(foldMixed(ctx));
}

std::any AstBuilder::visitConditionClosedMultiplicativeExpression(
    RxParser::ConditionClosedMultiplicativeExpressionContext* ctx) {
    return anyOfPtr(foldMixed(ctx));
}

std::any AstBuilder::visitConditionCastExpression(RxParser::ConditionCastExpressionContext* ctx) {
    return anyOfPtr(foldCast(ctx));
}

std::any AstBuilder::visitConditionClosedCastExpression(
    RxParser::ConditionClosedCastExpressionContext* ctx) {
    if (ctx->closedCastType() == nullptr) {
        return ctx->conditionUnaryExpression()->accept(this);
    }
    return makeAny<ast::Cast>(expr(ctx->conditionCastExpression()), type(ctx->closedCastType()),
                              span(ctx));
}

std::any AstBuilder::visitConditionUnaryExpression(RxParser::ConditionUnaryExpressionContext* ctx) {
    if (ctx->unaryOperator() == nullptr) {
        return ctx->conditionPostfixExpression()->accept(this);
    }
    return unary(ctx, ctx->unaryOperator(), ctx->conditionUnaryExpression());
}

std::any AstBuilder::visitConditionPostfixExpression(
    RxParser::ConditionPostfixExpressionContext* ctx) {
    std::unique_ptr<ast::ExprNode> acc = expr(ctx->conditionPrimary());
    for (RxParser::PostfixSuffixContext* s : ctx->postfixSuffix()) {
        acc = applySuffix(std::move(acc), s);
    }
    return anyOfPtr(std::move(acc));
}

// ------------------------------ conditionBreak precedence chain (break value)

std::any AstBuilder::visitConditionBreakExpression(RxParser::ConditionBreakExpressionContext* ctx) {
    return ctx->conditionBreakAssignmentExpression()->accept(this);
}

std::any AstBuilder::visitConditionBreakAssignmentExpression(
    RxParser::ConditionBreakAssignmentExpressionContext* ctx) {
    return assignment(ctx, ctx->conditionBreakLogicalOrExpression(), ctx->assignmentOperator(),
                      ctx->conditionExpression());
}

std::any AstBuilder::visitConditionBreakLogicalOrExpression(
    RxParser::ConditionBreakLogicalOrExpressionContext* ctx) {
    return anyOfPtr(fold(ctx, BinOp::OROR));
}

std::any AstBuilder::visitConditionBreakLogicalAndExpression(
    RxParser::ConditionBreakLogicalAndExpressionContext* ctx) {
    return anyOfPtr(fold(ctx, BinOp::ANDAND));
}

std::any AstBuilder::visitConditionBreakComparisonExpression(
    RxParser::ConditionBreakComparisonExpressionContext* ctx) {
    if (ctx->LT() != nullptr) {
        return makeAny<ast::Binary>(BinOp::LT, expr(ctx->conditionBreakClosedBitOrExpression()),
                                    expr(ctx->conditionBitOrExpression()), span(ctx));
    }
    return comparison(ctx, ctx->conditionBreakBitOrExpression(), ctx->comparisonExceptLt(),
                      ctx->conditionBitOrExpression());
}

std::any AstBuilder::visitConditionBreakBitOrExpression(
    RxParser::ConditionBreakBitOrExpressionContext* ctx) {
    return anyOfPtr(fold(ctx, BinOp::BITOR));
}

std::any AstBuilder::visitConditionBreakClosedBitOrExpression(
    RxParser::ConditionBreakClosedBitOrExpressionContext* ctx) {
    return anyOfPtr(fold(ctx, BinOp::BITOR));
}

std::any AstBuilder::visitConditionBreakBitXorExpression(
    RxParser::ConditionBreakBitXorExpressionContext* ctx) {
    return anyOfPtr(fold(ctx, BinOp::BITXOR));
}

std::any AstBuilder::visitConditionBreakClosedBitXorExpression(
    RxParser::ConditionBreakClosedBitXorExpressionContext* ctx) {
    return anyOfPtr(fold(ctx, BinOp::BITXOR));
}

std::any AstBuilder::visitConditionBreakBitAndExpression(
    RxParser::ConditionBreakBitAndExpressionContext* ctx) {
    return anyOfPtr(fold(ctx, BinOp::BITAND));
}

std::any AstBuilder::visitConditionBreakClosedBitAndExpression(
    RxParser::ConditionBreakClosedBitAndExpressionContext* ctx) {
    return anyOfPtr(fold(ctx, BinOp::BITAND));
}

std::any AstBuilder::visitConditionBreakShiftExpression(
    RxParser::ConditionBreakShiftExpressionContext* ctx) {
    return anyOfPtr(foldShift(ctx));
}

std::any AstBuilder::visitConditionBreakClosedShiftExpression(
    RxParser::ConditionBreakClosedShiftExpressionContext* ctx) {
    return anyOfPtr(foldShift(ctx));
}

std::any AstBuilder::visitConditionBreakAdditiveExpression(
    RxParser::ConditionBreakAdditiveExpressionContext* ctx) {
    return anyOfPtr(foldMixed(ctx));
}

std::any AstBuilder::visitConditionBreakClosedAdditiveExpression(
    RxParser::ConditionBreakClosedAdditiveExpressionContext* ctx) {
    return anyOfPtr(foldMixed(ctx));
}

std::any AstBuilder::visitConditionBreakMultiplicativeExpression(
    RxParser::ConditionBreakMultiplicativeExpressionContext* ctx) {
    return anyOfPtr(foldMixed(ctx));
}

std::any AstBuilder::visitConditionBreakClosedMultiplicativeExpression(
    RxParser::ConditionBreakClosedMultiplicativeExpressionContext* ctx) {
    return anyOfPtr(foldMixed(ctx));
}

std::any AstBuilder::visitConditionBreakCastExpression(
    RxParser::ConditionBreakCastExpressionContext* ctx) {
    return anyOfPtr(foldCast(ctx));
}

std::any AstBuilder::visitConditionBreakClosedCastExpression(
    RxParser::ConditionBreakClosedCastExpressionContext* ctx) {
    if (ctx->closedCastType() == nullptr) {
        return ctx->conditionBreakUnaryExpression()->accept(this);
    }
    return makeAny<ast::Cast>(expr(ctx->conditionBreakCastExpression()),
                              type(ctx->closedCastType()), span(ctx));
}

std::any AstBuilder::visitConditionBreakUnaryExpression(
    RxParser::ConditionBreakUnaryExpressionContext* ctx) {
    if (ctx->unaryOperator() == nullptr) {
        return ctx->conditionBreakPostfixExpression()->accept(this);
    }
    return unary(ctx, ctx->unaryOperator(), ctx->conditionUnaryExpression());
}

std::any AstBuilder::visitConditionBreakPostfixExpression(
    RxParser::ConditionBreakPostfixExpressionContext* ctx) {
    std::unique_ptr<ast::ExprNode> acc = expr(ctx->conditionPrimaryWithoutBareBlock());
    for (RxParser::PostfixSuffixContext* s : ctx->postfixSuffix()) {
        acc = applySuffix(std::move(acc), s);
    }
    return anyOfPtr(std::move(acc));
}

// ---------------------------------- statement precedence chain (stmt starts)

std::any AstBuilder::visitStatementExpression(RxParser::StatementExpressionContext* ctx) {
    return ctx->statementAssignmentExpression()->accept(this);
}

std::any AstBuilder::visitStatementAssignmentExpression(
    RxParser::StatementAssignmentExpressionContext* ctx) {
    return assignment(ctx, ctx->statementLogicalOrExpression(), ctx->assignmentOperator(),
                      ctx->expression());
}

std::any AstBuilder::visitStatementLogicalOrExpression(
    RxParser::StatementLogicalOrExpressionContext* ctx) {
    return anyOfPtr(fold(ctx, BinOp::OROR));
}

std::any AstBuilder::visitStatementLogicalAndExpression(
    RxParser::StatementLogicalAndExpressionContext* ctx) {
    return anyOfPtr(fold(ctx, BinOp::ANDAND));
}

std::any AstBuilder::visitStatementComparisonExpression(
    RxParser::StatementComparisonExpressionContext* ctx) {
    if (ctx->LT() != nullptr) {
        return makeAny<ast::Binary>(BinOp::LT, expr(ctx->statementClosedBitOrExpression()),
                                    expr(ctx->bitOrExpression()), span(ctx));
    }
    return comparison(ctx, ctx->statementBitOrExpression(), ctx->comparisonExceptLt(),
                      ctx->bitOrExpression());
}

std::any AstBuilder::visitStatementBitOrExpression(RxParser::StatementBitOrExpressionContext* ctx) {
    return anyOfPtr(fold(ctx, BinOp::BITOR));
}

std::any AstBuilder::visitStatementClosedBitOrExpression(
    RxParser::StatementClosedBitOrExpressionContext* ctx) {
    return anyOfPtr(fold(ctx, BinOp::BITOR));
}

std::any AstBuilder::visitStatementBitXorExpression(RxParser::StatementBitXorExpressionContext* ctx) {
    return anyOfPtr(fold(ctx, BinOp::BITXOR));
}

std::any AstBuilder::visitStatementClosedBitXorExpression(
    RxParser::StatementClosedBitXorExpressionContext* ctx) {
    return anyOfPtr(fold(ctx, BinOp::BITXOR));
}

std::any AstBuilder::visitStatementBitAndExpression(RxParser::StatementBitAndExpressionContext* ctx) {
    return anyOfPtr(fold(ctx, BinOp::BITAND));
}

std::any AstBuilder::visitStatementClosedBitAndExpression(
    RxParser::StatementClosedBitAndExpressionContext* ctx) {
    return anyOfPtr(fold(ctx, BinOp::BITAND));
}

std::any AstBuilder::visitStatementShiftExpression(RxParser::StatementShiftExpressionContext* ctx) {
    return anyOfPtr(foldShift(ctx));
}

std::any AstBuilder::visitStatementClosedShiftExpression(
    RxParser::StatementClosedShiftExpressionContext* ctx) {
    return anyOfPtr(foldShift(ctx));
}

std::any AstBuilder::visitStatementAdditiveExpression(
    RxParser::StatementAdditiveExpressionContext* ctx) {
    return anyOfPtr(foldMixed(ctx));
}

std::any AstBuilder::visitStatementClosedAdditiveExpression(
    RxParser::StatementClosedAdditiveExpressionContext* ctx) {
    return anyOfPtr(foldMixed(ctx));
}

std::any AstBuilder::visitStatementMultiplicativeExpression(
    RxParser::StatementMultiplicativeExpressionContext* ctx) {
    return anyOfPtr(foldMixed(ctx));
}

std::any AstBuilder::visitStatementClosedMultiplicativeExpression(
    RxParser::StatementClosedMultiplicativeExpressionContext* ctx) {
    return anyOfPtr(foldMixed(ctx));
}

std::any AstBuilder::visitStatementCastExpression(RxParser::StatementCastExpressionContext* ctx) {
    return anyOfPtr(foldCast(ctx));
}

std::any AstBuilder::visitStatementClosedCastExpression(
    RxParser::StatementClosedCastExpressionContext* ctx) {
    if (ctx->closedCastType() == nullptr) {
        return ctx->statementUnaryExpression()->accept(this);
    }
    return makeAny<ast::Cast>(expr(ctx->statementCastExpression()), type(ctx->closedCastType()),
                              span(ctx));
}

std::any AstBuilder::visitStatementUnaryExpression(RxParser::StatementUnaryExpressionContext* ctx) {
    if (ctx->unaryOperator() == nullptr) {
        return ctx->statementPostfixExpression()->accept(this);
    }
    return unary(ctx, ctx->unaryOperator(), ctx->unaryExpression());
}

std::any AstBuilder::visitStatementPostfixExpression(
    RxParser::StatementPostfixExpressionContext* ctx) {
    return anyOfPtr(postfixChain(ctx));
}

} 