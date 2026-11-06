# AST_TUTORIAL.md — 从零手写 AST 教程

> 当前状态：`compiler/src/rx/` 下已删除 `ast.hpp`、`builder.hpp/.cpp`、`dumper.hpp/.cpp`。
> `frontend.hpp/.cpp` 只保留词法+语法检查（含非法 token 拒绝），`main.cpp` 的
> `--dump-ast` 暂时打印占位提示。解析器本身完好——`make -C compiler selftest`
> 仍为 146/146（这 146 个用例只考「能不能正确接受/拒绝」，不依赖 AST）。
>
> 你的任务：按本教程从零重建 AST。学完应得到三组文件：
> `ast.hpp`（节点定义）、`builder.hpp/.cpp`（解析树→AST）、`dumper.hpp/.cpp`（调试打印）。
>
> 参考材料（**建议写完再对照，不要边写边抄**）：
> - `asttype.md`：53 种节点的「清单 + 含义」（写作时当查表用）
> - `describe.md` 第 15 节：初版开发时踩过的坑
> - （`astcopy.hpp` 参考答案已删除；如需对照版可随时要求重新生成）

---

## 第 0 课：先想清楚「AST 是什么、为什么不是解析树」

指导手册 2.4 节的原话思想：

- ANTLR 给你的是一棵**解析树（parse tree）**：每个 g4 规则一个节点，包括大量
  只服务于语法消歧的中间节点（`closedBitOrExpression`、`conditionShiftExpression`、
  各种括号/逗号/分号 token）。
- **AST（抽象语法树）**是提炼后的结构：只保留「语义上有意义」的节点。
  例如 `a + b * c` 的解析树有十几层规则，AST 里就是一棵三节点树：
  `Add(a, Mul(b, c))`。
- AST 的节点要自定含义：手册用 `ASTNode` 基类（带位置）+ `StmtNode`/`ExprNode`
  抽象类 + 具体节点类（如 `ifStmtNode` 含 condition/then/else 三个字段）。
  本教程把同一思想翻译成 C++。

**AST 设计的三条铁律**（后面所有代码都围绕它们）：

1. **每个节点带位置**（`Span`：起止行列）——报错定位靠它；
2. **规范化**：解析期的消歧结构不进 AST（`closed*`/`condition*`/`statement*`
   三族折叠成同一节点，见第 7 课）；
3. **可丢弃的语法按规范丢弃**：生命周期标注、`where` 子句、`use` 声明
   （保留最小表示仅供调试）。

---

## 第 1 课：选型——为什么用「基类 + kind 枚举 + unique_ptr」

写之前先做这个决策（三个候选方案）：

| 方案 | 问题 |
| --- | --- |
| `std::variant<全部53种节点>` | AST 类型强递归（`Expr` 含 `Block`、`Block` 含 `Stmt`、`Stmt` 含 `Expr`）。variant 实例化要求成员类型完整，递归 variant 必须加递归包装器，声明顺序互相打架，极难维护。 |
| 纯继承 + `dynamic_cast` 判断 | 遍历时要写一长串 `if (auto* b = dynamic_cast<Binary*>(n))`，又慢又难保证不漏分支。 |
| **继承 + `NodeKind` 枚举 + `unique_ptr`（本教程）** | 继承表达 is-a（`If` 是一种 `Expr`）；`unique_ptr<基类>` 表达 has-a 并切断递归（前向声明即可）；`kind` 枚举让遍历用 `switch` 一次分发，编译器 `-Wswitch` 会提醒漏处理的新节点。 |

结论：基类 `Node { NodeKind kind; Span span; }`，每个具体节点一个结构体，
**构造函数把 kind 写死**（防手误传错 kind）。

---

## 第 2 课：基础设施（完整代码，直接抄）

创建 `compiler/src/rx/ast.hpp`，先写骨架：

```cpp
#pragma once
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace rx::ast {

// 源码位置：起止行列，1 基。每个节点都带一个。
struct Span {
    int startLine;
    int startCol;
    int endLine;
    int endCol;
};

// 节点类型判别枚举：一个具体结构体对应一个取值。
// 分组：项 / 类型 / 常量 / 语句 / 表达式。
// 写全 53 个（清单见 asttype.md 第 9 节）。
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

// 一元运算符：NEG(-) NOT(!) DEREF(*) REF(&) REF_MUT(&mut)
//             REF2(&&) REF2_MUT(&&mut)   —— && 词法上是单个 token
enum class UnOp { NEG, NOT, DEREF, REF, REF_MUT, REF2, REF2_MUT };

// 二元/比较运算符（优先级已在解析期消解，AST 里只有树）
enum class BinOp {
    OROR, ANDAND, EQ, NE, LT, LE, GT, GE, SHR, SHREQ,
    BITOR, BITXOR, BITAND, SHL, ADD, SUB, MUL, DIV, REM
};

// 赋值运算符（与 BinOp 分开：左端是位置表达式，语义规则不同）
enum class AssignOp {
    ASSIGN, ADD, SUB, MUL, DIV, REM, BITAND, BITOR, BITXOR, SHL, SHR
};

// 所有 AST 节点的公共基类。
// 虚析构：配合 unique_ptr<基类>，根节点析构时整棵树自动释放。
struct Node {
    NodeKind kind;
    Span span;

    Node(NodeKind k, Span s) : kind(k), span(s) {}
    virtual ~Node() = default;
};

} // namespace rx::ast
```

写完后先编译一次确认无误：`make -C compiler`（此时 ast.hpp 还没被 include，
应能通过——先验证基础设施语法正确）。

---

## 第 3 课：节点分类蓝图（先规划再动手）

对照 `grammar/Parser.g4` 和 `asttype.md`，53 个节点分 7 族：

| 族 | 基类 | 成员（清单见 asttype.md） | g4 入口 |
| --- | --- | --- | --- |
| 1. 项 | `ItemNode` | Crate、UseDecl/UseTree、Function、Param(Value/Self)、StructDef、Field、ConstItem、ImplBlock/Impl(Const/Function) | `crate`/`item` |
| 2. 类型引用 | `TypeRefNode` | UnitType、ParenType、PathType、RefType、ArrayType | `typeRef` |
| 3. 路径与泛型实参 | 直接继承 `Node` | TypePath、TypePathSegment、LifetimeArg、TypeArg | `typePath`/`genericArgs` |
| 4. 常量值 | `ConstValueNode` | IntConst、BoolConst、PathConst、NegConst、ParenConst | `constValue` |
| 5. 语句/模式 | `StmtNode`（Binding 直接继承 Node） | Binding、EmptyStmt、LetStmt、ExprStmt | `statement` |
| 6. 表达式 | `ExprNode` | 23 个（字面量/构造/运算符/后缀链/控制流/块） | `expression` 族 |
| 7. 前向声明 | — | 循环引用类型 | 见第 5 课 |

**规划原则**（写每个节点前问自己三句话）：

1. 这个节点**语义上需要保存什么**？→ 定字段（参考 asttype.md 的字段表）
2. 字段是**值还是指针**？→ 体积小且无递归用值（如 `string name`、`TypePath path`），
   递归/多态用 `std::unique_ptr<基类>`（如 `unique_ptr<ExprNode> lhs`）
3. 它属于哪一族？→ 决定继承哪个基类

---

## 第 4 课：第一个节点（完整示范，其余照此模式）

先写最简单的四个节点练手（放在 ast.hpp 里）：

```cpp
// 抽象基类：只做分组标记，不存数据。
// using Node::Node 继承基类构造函数。
struct ExprNode : Node {
    using Node::Node;
};

// 整数字面量：literal 存词法原文（0x/0o/0b、_、后缀都保留）。
// 为什么不直接存值？值解析依赖期望类型（后缀 > 期望类型 > i32 回退），
// 那是语义阶段的事；AST 阶段保留原文最忠实。
struct IntLit : ExprNode {
    std::string literal;

    // 注意：构造函数把 NodeKind::IntLit 写死，调用方不可能传错 kind。
    IntLit(std::string literal, Span span)
        : ExprNode(NodeKind::IntLit, span), literal(std::move(literal)) {}
};

// 布尔字面量：词法阶段即可确定，直接存 bool。
struct BoolLit : ExprNode {
    bool value;

    BoolLit(bool value, Span span) : ExprNode(NodeKind::BoolLit, span), value(value) {}
};

// 二元运算：op + 左右操作数。优先级不存——builder 会把它折成树。
struct Binary : ExprNode {
    BinOp op;
    std::unique_ptr<ExprNode> lhs;   // 递归字段：用指针切断循环
    std::unique_ptr<ExprNode> rhs;

    Binary(BinOp op, std::unique_ptr<ExprNode> lhs, std::unique_ptr<ExprNode> rhs, Span span)
        : ExprNode(NodeKind::Binary, span), op(op), lhs(std::move(lhs)), rhs(std::move(rhs)) {}
};

// 块表达式：语句序列 + 可空的尾表达式。块本身是有值的表达式！
struct Block : ExprNode {
    std::vector<std::unique_ptr<StmtNode>> stmts;
    std::unique_ptr<ExprNode> tail;

    Block(std::vector<std::unique_ptr<StmtNode>> stmts, std::unique_ptr<ExprNode> tail, Span span)
        : ExprNode(NodeKind::Block, span), stmts(std::move(stmts)), tail(std::move(tail)) {}
};
```

要点复盘：
- **构造函数写死 kind**（第 2 课的铁律——避免 kind 与类型不一致导致
  `static_cast` 未定义行为）；
- **`std::move` 所有按值传入的成员**（unique_ptr/string/vector 只可移动）；
- **递归字段一定是指针**：`Binary` 里若写 `ExprNode lhs;`（值）会直接编译失败
  ——这正是编译器在保护你。

---

## 第 5 课：递归类型与前向声明

`Block` 引用了还没定义的 `StmtNode`。同理会有大环：
`Expr ↔ Block ↔ Stmt ↔ LetStmt ↔ Expr`、`TypeRef ↔ ConstValue ↔ TypePath`。

C++ 的解法：**前向声明 + 指针**。在 `Node` 基类之后、所有具体节点之前写：

```cpp
// 前向声明：unique_ptr<不完整类型> 合法（析构在类型完整处实例化），
// 所以只要声明过名字，就能先用指针引用。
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
```

于是定义顺序完全自由，只要保证：
- **值成员**（如 `TypePath path`、`vector<TypePathSegment> segments`）用到的类型
  必须已完整定义（把它们定义在被引用者之前）；
- **指针成员**（`unique_ptr<X>`）只需要前向声明。

建议的定义顺序（避免来回调）：
1. 所有前向声明 → 2. 类型族 → 3. 路径/泛型实参 → 4. 常量族 → 5. 语句族 →
6. 表达式族 → 7. 项族（Crate 最后）。

---

## 第 6 课：按清单补齐全部 53 个节点

现在打开 `asttype.md` 当查表，把其余节点按族写完。每族只给「写法要点」，
字段含义与示例都在 asttype.md：

**类型族（继承 TypeRefNode）**
- `UnitType`：无字段，只有 span。
- `ParenType { inner }`：指针（递归）。
- `PathType { TypePath path }`：**值成员**——TypePath 是段容器，无递归。/////////
- `RefType { int depth; bool mut_; inner }`：`&&` 是一个 token → depth=2，
  不要写成嵌套 RefType。
- `ArrayType { elem; len }`：elem 是 TypeRefNode 指针；**len 是
  ConstValueNode 指针**（长度可为命名常量路径，不是 int）。

**路径/泛型实参族（直接继承 Node）**
- `TypePathSegment { string ident; vector<unique_ptr<GenericArgNode>> args }`：
  args 为空 = 无实参。
- `TypePath { vector<TypePathSegment> segments }`：segments **值语义**
  （段是组成部分，随路径复制/移动，不需要独立所有权）。
- `LifetimeArg { string name }` / `TypeArg { unique_ptr<TypeRefNode> type }`：
  先写抽象基类 `GenericArgNode`，两者继承它。

**常量族（继承 ConstValueNode）**——与表达式**分族**！
- `IntConst { string literal }`、`BoolConst { bool value }`、
  `PathConst { TypePath path }`、`ParenConst { inner }`、
  `NegConst { magnitude }`：注意取负存的是**幅值**（`-2147483648i32` 的
  幅值 2147483648 超出 i32，所以不能提前算值）。

**语句族（继承 StmtNode）**
- `Binding { bool mut_; string name }`：let 与参数共用；直接继承 Node。
- `EmptyStmt`：无字段。
- `LetStmt { Binding binding; type; init }`：binding 值语义；
  `type == nullptr` 表示「省略标注」（与显式 `()` 区分——后者建 UnitType）。
- `ExprStmt { expr }`。

**表达式族（继承 ExprNode）**——数量最多，23 个：
- 字面量：`IntLit`、`BoolLit`（第 4 课已示范）。
- 基本值：`Path { TypePath path }`、`Unit`（无字段）。
- 构造：`StructExpr { TypePath path; vector<unique_ptr<StructFieldInit>> fields }`、
  `StructFieldInit { name; value }`、`ArrayLit { elems }`、
  `ArrayRepeat { elem; count(ConstValueNode*) }`。
- 运算符：`Unary { UnOp op; operand }`、`Binary`（已示范）、
  `Assign { AssignOp op; lhs; rhs }`（与 Binary 分开：右结合 + place 检查）、
  `Cast { expr; type(TypeRefNode*) }`。
- 后缀链：`Call { callee; args }`、`MethodCall { receiver; name; turbofish; args }`
  （与 Call 分开：方法查找按 receiver 类型）、`FieldExpr { receiver; name }`、
  `Index { receiver; index }`。
- 控制流：`If { cond; then_(Block*); else_(ExprNode* 可空，为块或嵌套 If) }`、
  `Loop { body }`、`While { cond; body }`、`Break { value 可空 }`、
  `Continue`（无字段）、`Return { value 可空 }`、`Block`（已示范）。

**项族（继承 ItemNode）**
- `UseTree`（直接继承 Node）：`path + glob + group(递归 vector<unique_ptr<UseTree>>)
  + alias(optional<string>)`——一个结构表示三种形态，不用三个子类。
- `UseDecl { unique_ptr<UseTree> tree }`。
- `ValueParam { Bindi e'e'e'e'e'e'eng binding; type }` / `SelfParam { bool reference; bool mut_ }`
  （先写抽象基类 `ParamNode`）。
- `Function { name; params; returnType 可空; body }`：可空的 returnType 表示
  省略（= 隐式 `()`）。
- `StructDef { vector<string> derives; name; fields }`。
- `FieldNode { name; type }`（直接继承 Node）。
- `ConstItem { name; type; value }`。
- `ImplBlock { type; items }` + 包装节点 `ImplConst { unique_ptr<ConstItem> }`、
  `ImplFunction { unique_ptr<Function> }`（先写抽象基类 `ImplItemNode`）。
- `Crate { vector<unique_ptr<ItemNode>> items }`——最后写，根节点。

> 写完这一课，`ast.hpp` 就有 53 个节点了。**先编译**：
> `make -C compiler`（若只写了 ast.hpp 还没人 include 它，可以先手动
> `g++ -std=c++17 -fsyntax-only -I compiler/src compiler/src/rx/ast.hpp`
> 验证语法）。

---

## 第 7 课：AstBuilder——解析树 → AST（最难的一课）

创建 `compiler/src/rx/builder.hpp`：

```cpp
#pragma once
#include <any>
#include <memory>
#include <string>
#include <vector>

#include "RxParserBaseVisitor.h"   // ANTLR 生成的基类
#include "rx/ast.hpp"

namespace rx {

class AstBuilder final : public RxParserBaseVisitor {
public:
    // 需要 override 的 visitXxx 方法清单：gen/rx/frontend/RxParserVisitor.h
    // 里所有纯虚方法都要实现（约 90 个）。

private:
    // 【坑1】std::any 不能装 unique_ptr（any 要求类型可拷贝）。
    // 解法：visitor 返回值统一传「裸指针 Node*」，所有权随后交给父节点的
    // unique_ptr。三个帮手：
    template <typename T>
    static std::unique_ptr<T> anyPtr(std::any a) {
        ast::Node* raw = std::any_cast<ast::Node*>(std::move(a));
        T* p = dynamic_cast<T*>(raw);            // dynamic_cast 校验类型
        if (p == nullptr) { delete raw; throw std::bad_cast(); }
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

    static ast::Span span(antlr4::ParserRuleContext* ctx);   // 见下
    std::unique_ptr<ast::ExprNode> expr(antlr4::tree::ParseTree* t) {
        return anyPtr<ast::ExprNode>(t->accept(this));
    }
    // 其余帮手：fold / foldShift / foldMixed / foldCast / comparison / unary /
    // applySuffix / args / path / typePath / genericArgs / binding / ...
};

} // namespace rx
```

### 7.1 每个 visit 方法的模板

对照 g4 规则 `blockExpression: LBRACE statement* statementExpression? RBRACE`：

```cpp
std::any AstBuilder::visitBlockExpression(RxParser::BlockExpressionContext* ctx) {
    std::vector<std::unique_ptr<ast::StmtNode>> stmts;
    for (RxParser::StatementContext* s : ctx->statement()) {
        stmts.push_back(anyPtr<ast::StmtNode>(s->accept(this)));
    }
    std::unique_ptr<ast::ExprNode> tail =
        ctx->statementExpression() != nullptr ? expr(ctx->statementExpression()) : nullptr;
    return makeAny<ast::Block>(std::move(stmts), std::move(tail), span(ctx));
}
```

规律：**读 ctx 的字段 → 递归 accept 子节点 → makeAny 包装返回**。

### 7.2 span 帮手

```cpp
ast::Span AstBuilder::span(antlr4::ParserRuleContext* ctx) {
    antlr4::Token* s = ctx->getStart();
    antlr4::Token* e = ctx->getStop();
    if (s == nullptr || e == nullptr) return ast::Span{0, 0, 0, 0};
    return ast::Span{(int)s->getLine(), (int)s->getCharPositionInLine() + 1,
                     (int)e->getLine(),
                     (int)e->getCharPositionInLine() + (int)e->getText().length() + 1};
}
```

### 7.3 二元运算的左折叠（规范化核心）

g4 把 `a + b + c` 解析成平铺列表（3 个操作数 + 2 个运算符 token）。
AST 要的是树。写一个通用 fold（children 的布局是
`[操作数, 运算符, 操作数, 运算符, 操作数]`）：

```cpp
std::unique_ptr<ast::ExprNode> AstBuilder::fold(antlr4::ParserRuleContext* ctx,
                                                ast::BinOp op) {
    auto& kids = ctx->children;
    std::unique_ptr<ast::ExprNode> acc = expr(kids[0]);
    for (size_t i = 2; i < kids.size(); i += 2) {
        acc = std::make_unique<ast::Binary>(op, std::move(acc), expr(kids[i]), span(ctx));
    }
    return acc;
}

std::any AstBuilder::visitAdditiveExpression(RxParser::AdditiveExpressionContext* ctx) {
    // 注意加减混合（a + b - c），运算符 token 不是同一种！
    // 需要 foldMixed：看 kids[i] 是 AdditiveOperatorContext 还是
    // MultiplicativeOperatorContext，再取其中的 MINUS()/SLASH() 等判断。
}
```

类似地需要四个 fold 变体：
- `fold`：运算符唯一（`||`、`&&`、`|`、`^`、`&`）；
- `foldMixed`：加减 / 乘除模（`dynamic_cast<RxParser::AdditiveOperatorContext*>`
  区分，再看 `->MINUS()` 等）；
- `foldShift`：`<<` 与 `>>` 交替（`kids[i]` 是 `ShiftRightContext` 还是 `SHL`
  terminal 节点，用 `dynamic_cast` 判断）；
- `foldCast`：`a as i32 as usize` 折叠成嵌套 Cast（children 里偶数位是操作数、
  奇数位是 AS token）。

**同一套 fold 会用在三族规则上**（普通 / condition* / statement*）——
这就是「规范化」：三族生成同一节点类型。

### 7.4 后缀链

g4 的 `postfixExpression: primaryExpression postfixSuffix*` 意味着
`a.b(c)[0].d` 是一串后缀。写法：

```cpp
std::unique_ptr<ast::ExprNode> AstBuilder::applySuffix(
        std::unique_ptr<ast::ExprNode> base, antlr4::ParserRuleContext* suffix) {
    if (auto* p = dynamic_cast<RxParser::PostfixSuffixContext*>(suffix)) {
        if (p->callArguments() != nullptr)
            return std::make_unique<ast::Call>(std::move(base), args(p->callArguments()), span(p));
        if (p->dotSuffix() != nullptr) return applyDot(std::move(base), p->dotSuffix());
        return std::make_unique<ast::Index>(std::move(base), expr(p->expression()), span(p));
    }
    return applyDot(std::move(base), dynamic_cast<RxParser::DotSuffixContext*>(suffix));
}
```

### 7.5 必踩的坑（初版全踩过，见 describe.md 第 15 节）

1. **std::any 装不了 unique_ptr**（any 要求 CopyConstructible）→ 用裸指针传输
   （本课开头的三个帮手函数）。
2. **C++ target 的「单值 getter」**：规则引用出现在互斥分支里时，生成的是
   `X* x()`（返回第一个出现），不是 `vector` 也没有 `x(i)`。例如
   `ExpressionWithBlockContext::blockExpression()`、
   `NonBlockPrimaryContext::expression()`——不要写 `expression(0)`，会编译错。
   同一规则内多次出现的（如 `IfExpressionContext::blockExpression()`）才是
   `vector + x(i)`。
3. **unary 规则的 postfix 分支**：`unaryExpression: unaryOperator unaryExpression
   | postfixExpression`——四个 unary 变体（普通/condition/conditionBreak/
   statement）都要先判 `ctx->unaryOperator() == nullptr` 再走 postfix 分支，
   否则 `ctx->unaryExpression()` 是空指针直接崩溃。
4. **`use`/生命周期不建节点**：`genericParams`、`whereClause`、`lifetime*`
   规则不需要 override（默认 visitChildren 即可，反正没人调用它们）；但
   `useDeclaration`/`useTree` 要 override（保留最小表示）。
5. **组合标点还原**：`>=` 是 `GT GE_EQ` 两个 token、`>>=` 在赋值层是
   `GT GT_SECOND SHR_EQ`、`equalsSign` 的 `GE_EQ`/`SHR_EQ` 表示跟在泛型闭合
   `>` 后面的 `=`——compOp/assignOp 里按 token 判断映射成规范枚举值。

### 7.6 需要 override 的全部方法

`gen/rx/frontend/RxParserVisitor.h` 里的纯虚方法（约 90 个）都要实现。
逐条对照 g4 写；大量方法只是「委托 + fold」，真正有逻辑的是：
`visitCrate`、`visitFunctionDefinition`、`visitStructDefinition`、
`visitInherentImpl`、`visitTypeRef`、`visitReferenceType`、`visitArrayType`、
`visitConstValue`、`visitBlockExpression`、`visitStatement`、`visitLetStatement`、
`visitIfExpression`、`visitExpressionWithBlock`、`visitNonBlockPrimary`、
`visitConditionPrimaryWithoutBareBlock`、`visitArrayExpression`、
`visitPostfixExpression`、`visitUseTree` 与四个 unary/后缀链变体。

---

## 第 8 课：AstDumper——验证手段

创建 `dumper.hpp/.cpp`：一个 `switch (node.kind)` + `static_cast` 的递归打印器。

```cpp
// dumper.hpp
#pragma once
#include <string>
#include "rx/ast.hpp"

namespace rx {
class AstDumper {
public:
    std::string dump(const ast::Node& node);
private:
    std::string out_;
    void visit(const ast::Node& node, int depth);
    void line(int depth, const std::string& text);   // 每行缩进 depth*2 空格
    static std::string typeText(const ast::TypeRefNode& t);
    static std::string pathText(const ast::TypePath& p);
    static std::string constText(const ast::ConstValueNode& c);
    static std::string useTree(const ast::UseTree& u);
};
} // namespace rx
```

```cpp
// dumper.cpp 的 switch 骨架（每个 case 一个节点，共 53 个）
void AstDumper::visit(const ast::Node& node, int depth) {
    switch (node.kind) {
        case ast::NodeKind::Binary: {
            const auto& b = static_cast<const ast::Binary&>(node);
            line(depth, "binary " + std::string(binOpName(b.op)));
            visit(*b.lhs, depth + 1);
            visit(*b.rhs, depth + 1);
            break;
        }
        case ast::NodeKind::Block: { /* stmts 逐个 + tail */ break; }
        // ... 其余 51 个 case
        default: line(depth, "<node>"); break;
    }
}
```

验收输出形如：

```
crate @1:1
  fn main
    block
      let a
        unary NEG
          int 2147483648i32
```

> 技巧：运算符枚举可以用「名字数组 + 下标」打印：
> `static const char* kNames[] = {"OROR","ANDAND",...}; kNames[(int)b.op]`，
> 数组顺序必须与枚举声明完全一致。

---

## 第 9 课：接入 frontend 与 main，跑测试

1. `frontend.hpp`：`ParseResult` 加回 `std::unique_ptr<ast::Crate> crate;`
   （include "rx/ast.hpp"）。
2. `frontend.cpp` 的 TODO 处：

```cpp
if (result.ok) {
    AstBuilder builder;
    std::any root = tree->accept(&builder);
    ast::Node* raw = std::any_cast<ast::Node*>(std::move(root));
    result.crate = std::unique_ptr<ast::Crate>(static_cast<ast::Crate*>(raw));
}
```

3. `main.cpp` 的 `--dump-ast` 处：`if (result.crate) std::cout << rx::AstDumper().dump(*result.crate);`
4. 构建：`make -C compiler`（Makefile 的 `find src -name '*.cpp'` 会自动带上新文件）。

**验收标准**（全部满足才算完成）：

```sh
make -C compiler selftest              # 146/146 通过
make test FILTER=official:semantic     # 69 通过 / 167 待语义检查
./compiler/rxc --stage parse --dump-ast tests/official/semantic/structs-and-fields/acc-bool-padding-*.rx
```

最后一行的输出应该能完整反映源文件的语义结构（结构体/函数/调用/赋值/索引/
字段/转型逐层嵌套）。

---

## 常见坑速查表

| # | 坑 | 对策 |
| --- | --- | --- |
| 1 | `std::any` 装不了 `unique_ptr` | visitor 传裸指针，anyPtr/anyOfPtr/makeAny 三帮手 |
| 2 | 互斥分支的规则引用是单值 getter（没有 `x(i)`） | 用 `x()`；同一规则多次出现才是 vector |
| 3 | unary 的 postfix 分支漏判 → 空指针崩溃 | 四个 unary 变体都先判 `unaryOperator() == nullptr` |
| 4 | kind 与类型不一致 → static_cast UB | 构造函数写死 kind；anyPtr 用 dynamic_cast 兜底 |
| 5 | 忘了 `std::move` | unique_ptr/string/vector 按值传入的成员全部 move |
| 6 | 值成员用到了未完整定义的类型 | 递归字段一律指针；值成员类型定义在前 |
| 7 | 加减/乘除模是混合运算符 | foldMixed 用 dynamic_cast 区分运算符上下文 |
| 8 | `>=`/`>>=` 是多 token 组合 | compOp/assignOp 按 token 组合映射规范枚举 |
| 9 | 生命周期/where 建了节点 | 规范允许丢弃，不 override 那些规则 |
| 10 | dump 的枚举名数组顺序与枚举不一致 | 写完用 dump 一个含所有运算符的样例核对 |

## 完成后对照

全部写完并测试通过后，重新读一遍 `asttype.md`，检查自己的设计是否有遗漏
（如字段是值还是指针的选择、包装节点 ImplConst/ImplFunction、UseTree 的
三形态合并等）。如需一份带逐条注释的参考答案对照，可以再让我生成一份。
