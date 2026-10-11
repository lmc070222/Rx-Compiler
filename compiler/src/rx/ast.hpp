#pragma once
#include <memory>
#include <optional>
#include <string>
#include <vector>
namespace rx::ast {
struct Span {
    int startLine;
    int startCol;
    int endLine;
    int endCol;
};
enum class NodeKind {
    Crate, UseDecl, UseTree, Function, ValueParam, SelfParam, StructDef, Field,
    ConstItem, ImplBlock, ImplConst, ImplFunction,
    UnitType, ParenType, PathType, RefType, ArrayType,
    TypePath, TypePathSegment, LifetimeArg, TypeArg,
    IntConst, BoolConst, PathConst, NegConst, ParenConst,
    Binding, EmptyStmt, LetStmt, ExprStmt,
    IntLit, BoolLit, Path, StructExpr, StructFieldInit, ArrayLit, ArrayRepeat,
    Unit, Unary, Binary, Assign, Cast, Call, MethodCall, FieldExpr, Index,
    If, Loop, While, Break, Continue, Return, Block
};

enum class UnOp { NEG, NOT, DEREF, REF, REF_MUT, REF2, REF2_MUT };

enum class BinOp {
    OROR, ANDAND, EQ, NE, LT, LE, GT, GE, SHR, SHREQ,
    BITOR, BITXOR, BITAND, SHL, ADD, SUB, MUL, DIV, REM
};
enum class AssignOp {
    ASSIGN, ADD, SUB, MUL, DIV, REM, BITAND, BITOR, BITXOR, SHL, SHR
};
struct Node {
    NodeKind kind;
    Span span;

    Node(NodeKind k, Span s) : kind(k), span(s) {}
    virtual ~Node() = default;
};
struct UseTree;
struct Block;
struct ItemNode;
struct ParamNode;
struct ImplItemNode;
struct FieldNode;
struct TypeRefNode;
struct GenericArgNode;
struct ConstValueNode;
struct StmtNode;
struct ExprNode;
struct StructFieldInit;
struct Crate;
struct ConstItem;
struct Function;
struct TypeRefNode : Node {
    using Node::Node;
};

struct UnitType : TypeRefNode {
    explicit UnitType(Span span) : TypeRefNode(NodeKind::UnitType, span) {}
};

struct ParenType : TypeRefNode {
    std::unique_ptr<TypeRefNode> inner;

    ParenType(std::unique_ptr<TypeRefNode> inner, Span span)
        : TypeRefNode(NodeKind::ParenType, span), inner(std::move(inner)) {}
};

struct ArrayType : TypeRefNode {
    std::unique_ptr<TypeRefNode> elem;
    std::unique_ptr<ConstValueNode> len;

    ArrayType(std::unique_ptr<TypeRefNode> elem, std::unique_ptr<ConstValueNode> len, Span span)
        : TypeRefNode(NodeKind::ArrayType, span), elem(std::move(elem)), len(std::move(len)) {}
};

struct RefType : TypeRefNode {
    int depth;
    bool mut_;
    std::unique_ptr<TypeRefNode> inner;

    RefType(int depth, bool mut_, std::unique_ptr<TypeRefNode> inner, Span span)
        : TypeRefNode(NodeKind::RefType, span), depth(depth), mut_(mut_), inner(std::move(inner)) {}
};

struct GenericArgNode : Node {
    using Node::Node;
};

struct LifetimeArg : GenericArgNode {
    std::string name;

    LifetimeArg(std::string name, Span span)
        : GenericArgNode(NodeKind::LifetimeArg, span), name(std::move(name)) {}
};

struct TypeArg : GenericArgNode {
    std::unique_ptr<TypeRefNode> type;

    TypeArg(std::unique_ptr<TypeRefNode> type, Span span)
        : GenericArgNode(NodeKind::TypeArg, span), type(std::move(type)) {}
};

struct TypePathSegment : Node {
    std::string ident;
    std::vector<std::unique_ptr<GenericArgNode>> args;

    TypePathSegment(std::string ident, std::vector<std::unique_ptr<GenericArgNode>> args,
                    Span span)
        : Node(NodeKind::TypePathSegment, span), ident(std::move(ident)), args(std::move(args)) {}
};

struct TypePath : Node {
    std::vector<TypePathSegment> segments;

    TypePath(std::vector<TypePathSegment> segments, Span span)
        : Node(NodeKind::TypePath, span), segments(std::move(segments)) {}
};

struct PathType : TypeRefNode {
    TypePath path;

    PathType(TypePath path, Span span)
        : TypeRefNode(NodeKind::PathType, span), path(std::move(path)) {}
};


struct ConstValueNode : Node {
    using Node::Node;
};

struct IntConst : ConstValueNode {
    std::string literal;

    IntConst(std::string literal, Span span)
        : ConstValueNode(NodeKind::IntConst, span), literal(std::move(literal)) {}
};

struct BoolConst : ConstValueNode {
    bool value;

    BoolConst(bool value, Span span) : ConstValueNode(NodeKind::BoolConst, span), value(value) {}
};

struct PathConst : ConstValueNode {
    TypePath path;

    PathConst(TypePath path, Span span)
        : ConstValueNode(NodeKind::PathConst, span), path(std::move(path)) {}
};

struct NegConst : ConstValueNode {
    std::unique_ptr<ConstValueNode> magnitude;

    NegConst(std::unique_ptr<ConstValueNode> magnitude, Span span)
        : ConstValueNode(NodeKind::NegConst, span), magnitude(std::move(magnitude)) {}
};

struct ParenConst : ConstValueNode {
    std::unique_ptr<ConstValueNode> inner;

    ParenConst(std::unique_ptr<ConstValueNode> inner, Span span)
        : ConstValueNode(NodeKind::ParenConst, span), inner(std::move(inner)) {}
};

// -------------------------------------------------------------- statements
struct Binding : Node {
    bool mut_;
    std::string name;

    Binding(bool mut_, std::string name, Span span)
        : Node(NodeKind::Binding, span), mut_(mut_), name(std::move(name)) {}
};

struct StmtNode : Node {
    using Node::Node;
};

struct EmptyStmt : StmtNode {
    explicit EmptyStmt(Span span) : StmtNode(NodeKind::EmptyStmt, span) {}
};

struct LetStmt : StmtNode {
    Binding binding;
    std::unique_ptr<TypeRefNode> type;
    std::unique_ptr<ExprNode> init;

    LetStmt(Binding binding, std::unique_ptr<TypeRefNode> type,
            std::unique_ptr<ExprNode> init, Span span)
        : StmtNode(NodeKind::LetStmt, span), binding(std::move(binding)),
          type(std::move(type)), init(std::move(init)) {}
};

struct ExprStmt : StmtNode {
    std::unique_ptr<ExprNode> expr;

    ExprStmt(std::unique_ptr<ExprNode> expr, Span span)
        : StmtNode(NodeKind::ExprStmt, span), expr(std::move(expr)) {}
};

// -------------------------------------------------------------- expressions
struct ExprNode : Node {
    using Node::Node;
};

struct IntLit : ExprNode {
    std::string literal;

    IntLit(std::string literal, Span span)
        : ExprNode(NodeKind::IntLit, span), literal(std::move(literal)) {}
};

struct BoolLit : ExprNode {
    bool value;

    BoolLit(bool value, Span span) : ExprNode(NodeKind::BoolLit, span), value(value) {}
};

struct Path : ExprNode {
    TypePath path;

    Path(TypePath path, Span span) : ExprNode(NodeKind::Path, span), path(std::move(path)) {}
};

struct StructExpr : ExprNode {
    TypePath path;
    std::vector<std::unique_ptr<StructFieldInit>> fields;

    StructExpr(TypePath path, std::vector<std::unique_ptr<StructFieldInit>> fields, Span span)
        : ExprNode(NodeKind::StructExpr, span), path(std::move(path)), fields(std::move(fields)) {}
};

struct StructFieldInit : ExprNode {
    std::string name;
    std::unique_ptr<ExprNode> value;

    StructFieldInit(std::string name, std::unique_ptr<ExprNode> value, Span span)
        : ExprNode(NodeKind::StructFieldInit, span), name(std::move(name)), value(std::move(value)) {}
};

struct ArrayLit : ExprNode {
    std::vector<std::unique_ptr<ExprNode>> elems;

    ArrayLit(std::vector<std::unique_ptr<ExprNode>> elems, Span span)
        : ExprNode(NodeKind::ArrayLit, span), elems(std::move(elems)) {}
};

struct ArrayRepeat : ExprNode {
    std::unique_ptr<ExprNode> elem;
    std::unique_ptr<ConstValueNode> count;

    ArrayRepeat(std::unique_ptr<ExprNode> elem, std::unique_ptr<ConstValueNode> count, Span span)
        : ExprNode(NodeKind::ArrayRepeat, span), elem(std::move(elem)), count(std::move(count)) {}
};

struct Unit : ExprNode {
    explicit Unit(Span span) : ExprNode(NodeKind::Unit, span) {}
};

struct Unary : ExprNode {
    UnOp op;
    std::unique_ptr<ExprNode> operand;

    Unary(UnOp op, std::unique_ptr<ExprNode> operand, Span span)
        : ExprNode(NodeKind::Unary, span), op(op), operand(std::move(operand)) {}
};

struct Binary : ExprNode {
    BinOp op;
    std::unique_ptr<ExprNode> lhs;
    std::unique_ptr<ExprNode> rhs;

    Binary(BinOp op, std::unique_ptr<ExprNode> lhs, std::unique_ptr<ExprNode> rhs, Span span)
        : ExprNode(NodeKind::Binary, span), op(op), lhs(std::move(lhs)), rhs(std::move(rhs)) {}
};

struct Assign : ExprNode {
    AssignOp op;
    std::unique_ptr<ExprNode> lhs;
    std::unique_ptr<ExprNode> rhs;

    Assign(AssignOp op, std::unique_ptr<ExprNode> lhs, std::unique_ptr<ExprNode> rhs, Span span)
        : ExprNode(NodeKind::Assign, span), op(op), lhs(std::move(lhs)), rhs(std::move(rhs)) {}
};

struct Cast : ExprNode {
    std::unique_ptr<ExprNode> expr;
    std::unique_ptr<TypeRefNode> type;

    Cast(std::unique_ptr<ExprNode> expr, std::unique_ptr<TypeRefNode> type, Span span)
        : ExprNode(NodeKind::Cast, span), expr(std::move(expr)), type(std::move(type)) {}
};

struct Call : ExprNode {
    std::unique_ptr<ExprNode> callee;
    std::vector<std::unique_ptr<ExprNode>> args;

    Call(std::unique_ptr<ExprNode> callee, std::vector<std::unique_ptr<ExprNode>> args, Span span)
        : ExprNode(NodeKind::Call, span), callee(std::move(callee)), args(std::move(args)) {}
};

struct MethodCall : ExprNode {
    std::unique_ptr<ExprNode> receiver;
    std::string name;
    std::vector<std::unique_ptr<GenericArgNode>> turbofish;
    std::vector<std::unique_ptr<ExprNode>> args;

    MethodCall(std::unique_ptr<ExprNode> receiver, std::string name,
               std::vector<std::unique_ptr<GenericArgNode>> turbofish,
               std::vector<std::unique_ptr<ExprNode>> args, Span span)
        : ExprNode(NodeKind::MethodCall, span), receiver(std::move(receiver)),
          name(std::move(name)), turbofish(std::move(turbofish)), args(std::move(args)) {}
};

struct FieldExpr : ExprNode {
    std::unique_ptr<ExprNode> receiver;
    std::string name;

    FieldExpr(std::unique_ptr<ExprNode> receiver, std::string name, Span span)
        : ExprNode(NodeKind::FieldExpr, span), receiver(std::move(receiver)), name(std::move(name)) {}
};

struct Index : ExprNode {
    std::unique_ptr<ExprNode> receiver;
    std::unique_ptr<ExprNode> index;

    Index(std::unique_ptr<ExprNode> receiver, std::unique_ptr<ExprNode> index, Span span)
        : ExprNode(NodeKind::Index, span), receiver(std::move(receiver)), index(std::move(index)) {}
};

struct If : ExprNode {
    std::unique_ptr<ExprNode> cond;
    std::unique_ptr<Block> then_;
    std::unique_ptr<ExprNode> else_;

    If(std::unique_ptr<ExprNode> cond, std::unique_ptr<Block> then_,
       std::unique_ptr<ExprNode> else_, Span span)
        : ExprNode(NodeKind::If, span), cond(std::move(cond)), then_(std::move(then_)),
          else_(std::move(else_)) {}
};

struct Loop : ExprNode {
    std::unique_ptr<Block> body;

    Loop(std::unique_ptr<Block> body, Span span)
        : ExprNode(NodeKind::Loop, span), body(std::move(body)) {}
};

struct While : ExprNode {
    std::unique_ptr<ExprNode> cond;
    std::unique_ptr<Block> body;

    While(std::unique_ptr<ExprNode> cond, std::unique_ptr<Block> body, Span span)
        : ExprNode(NodeKind::While, span), cond(std::move(cond)), body(std::move(body)) {}
};

struct Break : ExprNode {
    std::unique_ptr<ExprNode> value;

    Break(std::unique_ptr<ExprNode> value, Span span)
        : ExprNode(NodeKind::Break, span), value(std::move(value)) {}
};

struct Continue : ExprNode {
    explicit Continue(Span span) : ExprNode(NodeKind::Continue, span) {}
};

struct Return : ExprNode {
    std::unique_ptr<ExprNode> value;

    Return(std::unique_ptr<ExprNode> value, Span span)
        : ExprNode(NodeKind::Return, span), value(std::move(value)) {}
};

struct Block : ExprNode {
    std::vector<std::unique_ptr<StmtNode>> stmts;
    std::unique_ptr<ExprNode> tail;

    Block(std::vector<std::unique_ptr<StmtNode>> stmts, std::unique_ptr<ExprNode> tail, Span span)
        : ExprNode(NodeKind::Block, span), stmts(std::move(stmts)), tail(std::move(tail)) {}
};

// ------------------------------------------------------------------- items
struct ItemNode : Node {
    using Node::Node;
};

struct UseTree : Node {
    std::vector<std::string> path;
    bool glob;
    std::vector<std::unique_ptr<UseTree>> group;
    std::optional<std::string> alias;

    UseTree(std::vector<std::string> path, bool glob,
            std::vector<std::unique_ptr<UseTree>> group, std::optional<std::string> alias,
            Span span)
        : Node(NodeKind::UseTree, span), path(std::move(path)), glob(glob),
          group(std::move(group)), alias(std::move(alias)) {}
};

struct UseDecl : ItemNode {
    std::unique_ptr<UseTree> tree;

    UseDecl(std::unique_ptr<UseTree> tree, Span span)
        : ItemNode(NodeKind::UseDecl, span), tree(std::move(tree)) {}
};

struct ParamNode : Node {
    using Node::Node;
};

struct ValueParam : ParamNode {
    Binding binding;
    std::unique_ptr<TypeRefNode> type;

    ValueParam(Binding binding, std::unique_ptr<TypeRefNode> type, Span span)
        : ParamNode(NodeKind::ValueParam, span), binding(std::move(binding)),
          type(std::move(type)) {}
};

struct SelfParam : ParamNode {
    bool reference;
    bool mut_;

    SelfParam(bool reference, bool mut_, Span span)
        : ParamNode(NodeKind::SelfParam, span), reference(reference), mut_(mut_) {}
};

struct Function : ItemNode {
    std::string name;
    std::vector<std::unique_ptr<ParamNode>> params;
    std::unique_ptr<TypeRefNode> returnType;
    std::unique_ptr<Block> body;

    Function(std::string name, std::vector<std::unique_ptr<ParamNode>> params,
             std::unique_ptr<TypeRefNode> returnType, std::unique_ptr<Block> body, Span span)
        : ItemNode(NodeKind::Function, span), name(std::move(name)), params(std::move(params)),
          returnType(std::move(returnType)), body(std::move(body)) {}
};

struct StructDef : ItemNode {
    std::vector<std::string> derives;
    std::string name;
    std::vector<std::unique_ptr<FieldNode>> fields;

    StructDef(std::vector<std::string> derives, std::string name,
              std::vector<std::unique_ptr<FieldNode>> fields, Span span)
        : ItemNode(NodeKind::StructDef, span), derives(std::move(derives)), name(std::move(name)),
          fields(std::move(fields)) {}
};

struct FieldNode : Node {
    std::string name;
    std::unique_ptr<TypeRefNode> type;

    FieldNode(std::string name, std::unique_ptr<TypeRefNode> type, Span span)
        : Node(NodeKind::Field, span), name(std::move(name)), type(std::move(type)) {}
};

struct ConstItem : ItemNode {
    std::string name;
    std::unique_ptr<TypeRefNode> type;
    std::unique_ptr<ConstValueNode> value;

    ConstItem(std::string name, std::unique_ptr<TypeRefNode> type,
              std::unique_ptr<ConstValueNode> value, Span span)
        : ItemNode(NodeKind::ConstItem, span), name(std::move(name)), type(std::move(type)),
          value(std::move(value)) {}
};

struct ImplItemNode : Node {
    using Node::Node;
};

struct ImplConst : ImplItemNode {
    std::unique_ptr<ConstItem> constant;

    ImplConst(std::unique_ptr<ConstItem> constant, Span span)
        : ImplItemNode(NodeKind::ImplConst, span), constant(std::move(constant)) {}
};

struct ImplFunction : ImplItemNode {
    std::unique_ptr<Function> function;

    ImplFunction(std::unique_ptr<Function> function, Span span)
        : ImplItemNode(NodeKind::ImplFunction, span), function(std::move(function)) {}
};

struct ImplBlock : ItemNode {
    std::unique_ptr<TypeRefNode> type;
    std::vector<std::unique_ptr<ImplItemNode>> items;

    ImplBlock(std::unique_ptr<TypeRefNode> type, std::vector<std::unique_ptr<ImplItemNode>> items,
              Span span)
        : ItemNode(NodeKind::ImplBlock, span), type(std::move(type)), items(std::move(items)) {}
};

struct Crate : Node {
    std::vector<std::unique_ptr<ItemNode>> items;

    Crate(std::vector<std::unique_ptr<ItemNode>> items, Span span)
        : Node(NodeKind::Crate, span), items(std::move(items)) {}
};

} // namespace rx::ast
