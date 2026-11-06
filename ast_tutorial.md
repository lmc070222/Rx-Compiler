# ast_tutorial.md — 语义检查阶段教程

> 本文件是 **语义检查（semantic）阶段** 的教程，与 `AST_TUTORIAL.md`（AST 构建阶段）
> 配套使用。前置条件：`--stage parse` 已能正确接受/拒绝全部语法用例
> （当前 `make -C compiler selftest` 146/146）。
>
> 目标：实现 `--stage semantic`，使官方 semantic 测试达到
> **69 个 `acc-*` 全部接受、167 个 `rej-*` 全部拒绝**。
>
> 规范依据：
> - 指导手册第 2.5 节（符号、作用域构建、符号收集、语义检查）；
> - [Rx Compiler Specification](https://acmclasscourse-2025.github.io/rx-compiler-specification/)
>   （每个 `rej-*` 用例的描述就是一条规范条目）；
> - `tests/official/semantic/*/manifest.json` 里的 `description` 字段。

---

## 1. 阶段任务总览

语义检查的输入是**通过语法检查的 AST**，输出只有两种结果：

| 结果 | 要求 | 对应 `manifest.json` |
| --- | --- | --- |
| 接受 | 退出码 0 | `compilation_success: true`（69 个 `acc-*`） |
| 拒绝 | 退出码 1（不得崩溃、不得超时） | `compilation_success: false`（167 个 `rej-*`） |

判分只看退出码，**诊断信息的措辞不限**。但请保留 `Span` 位置，方便自己调试。

本阶段要建立三样东西（手册 2.5 的结构）：

1. **符号表（Symbol Table）**：变量、参数、函数、常量、结构体、内建物；
2. **作用域树（Scope Tree）**：块级作用域 + `parentScope` 回溯，支持变量遮蔽；
3. **语义检查器（Checker）**：遍历 AST，做名称解析、类型检查/推断、
   可变性与 place 检查、控制流检查、常量求值、derive 规则等。

---

## 2. 需要哪些文件

建议新增 `compiler/src/rx/sema/` 子目录（Makefile 用 `find src -name '*.cpp'`
收集源文件，子目录会自动参与编译；include 路径为 `-I src`）：

```
compiler/src/rx/
├── ast.hpp                 # 【修改】ExprNode 增加类型字段（见 2.1）
├── builder.*               # 不变
├── dumper.*                # 不变（调试用）
├── frontend.*              # 【修改】语义阶段入口（见 2.2）
└── sema/
    ├── types.hpp           # 类型表示 SemaType + 类型表/工厂
    ├── types.cpp
    ├── symbols.hpp         # Symbol / Scope / 内建环境
    ├── checker.hpp         # SemanticChecker 声明
    ├── checker.cpp         # 两遍遍历：收集 + 检查（核心，最大）
    ├── const_eval.hpp      # 常量求值（可并入 checker）
    └── const_eval.cpp
└── main.cpp                # 【修改】--stage semantic 调用检查器
```

### 2.1 给表达式挂类型（手册 2.4.1 的做法）

手册明确：`ExprNode` 带一个 `Type` 成员，用于类型检查/推断。给你的
`ast.hpp` 加：

```cpp
namespace rx::sema { struct SemaType; }   // 前置声明，避免 ast 依赖 sema

// 在 ast.hpp 中：
struct ExprNode : Node {
    using Node::Node;
    const sema::SemaType* type = nullptr; // 由语义阶段填充
};
```

> 备选方案：在 checker 里用 `std::unordered_map<const ast::ExprNode*, const SemaType*>`
> 旁路存储。好处是不改 AST；坏处是后续 IR 生成拿不到类型。
> **推荐成员方案**（与手册一致）。

### 2.2 语义阶段的调用链

`frontend` 已经负责词法/语法/AST；语义检查在 `main` 里按 stage 调用：

```cpp
// main.cpp（节选）
#include "rx/sema/checker.hpp"

rx::ParseResult result = rx::parseSource(text);
if (!result.ok) return 1;                 // 语法错误：拒绝

if (stage == "semantic") {
    rx::sema::SemanticChecker checker;
    bool accepted = checker.check(*result.crate);
    for (const auto& d : checker.diagnostics()) {
        std::cerr << sourcePath << ":" << d.line << ":" << d.col << ": " << d.message << "\n";
    }
    return accepted ? 0 : 1;
}
if (stage == "parse") return 0;
```

---

## 3. 任务分解

按依赖顺序实现，每个任务给出「检查什么 + 由哪些测试集验证 + 代码示例」。
**建议顺序：0 → 1 → 2 → 3 → 4/5/6 → 7/8/9/10**。

### 任务 0：诊断与框架（先搭骨架）

- 收集诊断（行/列 + 消息），有任意错误即拒绝；
- 提供 `SemanticChecker::check(const ast::Crate&) -> bool`。

```cpp
// sema/checker.hpp（节选）
namespace rx::sema {

struct Diagnostic {
    int line;
    int col;
    std::string message;
};

class SemanticChecker {
public:
    bool check(const ast::Crate& crate);            // true = 接受
    const std::vector<Diagnostic>& diagnostics() const { return diags_; }

private:
    std::vector<Diagnostic> diags_;
    void error(const ast::Node& node, std::string msg) {
        diags_.push_back({node.span.startLine, node.span.startCol, std::move(msg)});
    }
};

} // namespace rx::sema
```

验收：任意 `acc-*` 退出 0、任意 `rej-*` 退出 1（初始全拒绝也能先跑通流程）。

---

### 任务 1：类型表示（types.*)

需要覆盖 Rx 的全部类型：

| 类型 | 表示 |
| --- | --- |
| `i32/u32/isize/usize/bool/()` | 基础类型单例 |
| 用户结构体 | 名字 + 字段表（字段顺序即布局） |
| `[T; N]` | 元素类型 + 长度（常量求值后的整数） |
| `&T` / `&mut T` | 元素类型 + mut 标志 |
| `Box<T>` / `Vec<T>` | 内建容器 + 元素类型 |
| `!`（never） | 单例（break/continue/return/无 break 的 loop） |

```cpp
// sema/types.hpp（节选）
namespace rx::sema {

enum class TypeKind { Unit, Bool, I32, U32, Isize, Usize, Struct, Array, Ref, Box, Vec, Never };

struct SemaType {
    TypeKind kind;
    bool mut_ = false;                 // 仅 Ref
    const SemaType* elem = nullptr;    // Array/Ref/Box/Vec
    const std::string* structName = nullptr; // Struct
    int64_t arrayLen = 0;              // Array

    bool isInteger() const {
        return kind == TypeKind::I32 || kind == TypeKind::U32 ||
               kind == TypeKind::Isize || kind == TypeKind::Usize;
    }
    bool isScalar() const { return isInteger() || kind == TypeKind::Bool; }
};

} // namespace rx::sema
```

用一张「类型表」做驻留（intern）以保证指针相等即可判等：
`std::vector<std::unique_ptr<SemaType>> pool_;` + `intern(...)`。
结构体字段表建议放在符号（Symbol）里，不在 `SemaType` 里重复存。

> 本阶段可以先用指针不相等就结构比较的写法，功能正确优先；
> 后续 IR 阶段再优化。

---

### 任务 2：符号与作用域（symbols.*)

两个命名空间（规范：函数/常量/局部变量在**值**命名空间；结构体/基础类型在**类型**
命名空间；函数与常量**共用**值命名空间——见 `namespace-errors` 套件）：

```cpp
// sema/symbols.hpp（节选）
namespace rx::sema {

enum class SymbolKind { Local, Param, Const, Function, Struct, BuiltinFn, BuiltinType };

struct Symbol {
    SymbolKind kind;
    const SemaType* type = nullptr;    // 值符号的类型；Struct 为类型自身
    bool mut_ = false;                 // Local/Param
    const std::vector<FieldInfo>* fields = nullptr; // Struct
    bool isMethod = false;             // Function
};

class Scope {
public:
    explicit Scope(Scope* parent) : parent_(parent) {}

    bool addValue(std::string name, Symbol sym);  // 重名返回 false（同作用域内）
    bool addType(std::string name, Symbol sym);
    const Symbol* lookupValue(const std::string& name) const;
    const Symbol* lookupType(const std::string& name) const;

private:
    std::unordered_map<std::string, Symbol> values_;
    std::unordered_map<std::string, Symbol> types_;
    Scope* parent_;
};

} // namespace rx::sema
```

要点：
- **遮蔽（shadowing）**：`lookup` 从当前作用域沿 `parent_` 回溯；同名新绑定
  只写当前作用域（`names-and-shadowing`）。
- **块作用域**：进入 `Block` 压栈、退出弹栈（手册 2.5.2 的 `currentScope`
  写法在 C++ 里就是 Scope 栈）。
- **全局作用域预置内建**：

```cpp
void SemanticChecker::seedBuiltins(Scope& global) {
    // 值命名空间
    global.addValue("get_i32",      {SymbolKind::BuiltinFn, fnI32()});
    global.addValue("print_i32",    {SymbolKind::BuiltinFn, fnI32()});
    global.addValue("println_i32",  {SymbolKind::BuiltinFn, fnI32()});
    // 类型命名空间
    for (const char* n : {"i32","u32","isize","usize","bool"})
        global.addType(n, {SymbolKind::BuiltinType, basic(n)});
    // Box / Vec 在类型命名空间按名字识别，元素类型来自泛型实参
}
```

---

### 任务 3：全局符号收集（两遍遍历的第一遍）

规范支持**前向引用**（函数/结构体/常量先使用后定义），因此第一遍只收符号、
不检查函数体（手册 2.5.3 的 symbol collection）：

```cpp
void SemanticChecker::collectItem(const ast::Item& item, Scope& global) {
    switch (item.kind) {
        case ast::NodeKind::Function: {
            const auto& f = static_cast<const ast::Function&>(item);
            if (!global.addValue(f.name, {SymbolKind::Function, fnTypeOf(f)}))
                error(f, "duplicate function `" + f.name + "`");
            break;
        }
        case ast::NodeKind::StructDef: {
            const auto& s = static_cast<const ast::StructDef&>(item);
            checkProtectedTypeName(s);   // 任务 10
            registerStruct(s, global);   // 建字段表（字段类型解析可延迟）
            if (!global.addType(s.name, {SymbolKind::Struct, structType(s.name)}))
                error(s, "duplicate struct `" + s.name + "`");
            break;
        }
        case ast::NodeKind::ConstItem: { /* 常量名加入值命名空间 */ }
        case ast::NodeKind::ImplBlock:   { /* 第二遍集中处理 */ }
        default: break;                  // UseDecl 直接忽略
    }
}
```

第二遍再逐项做完整检查（函数签名类型可解析、常量求值、impl 关联项、derive 等）。

---

### 任务 4：表达式类型推导与检查（核心）

接口建议带**期望类型**（规范要求字面量按「后缀 > 期望类型 > i32 回退」定型）：

```cpp
const SemaType* checkExpr(const ast::Expr& e, const SemaType* expected = nullptr);
```

按 `NodeKind` 分发，示意（Binary 的算术规则）：

```cpp
const SemaType* SemanticChecker::checkBinary(const ast::Binary& b) {
    const SemaType* l = checkExpr(*b.lhs);
    const SemaType* r = checkExpr(*b.rhs);
    if (!l || !r) return nullptr;

    // 算术/位移允许脱一层共享引用（规范：仅一层、可变引用不参与）
    if (b.op != ast::BinOp::ANDAND && b.op != ast::BinOp::OROR) {
        l = derefOneShared(l);
        r = derefOneShared(r);
    }
    if (!l || !r) return nullptr;

    switch (b.op) {
        case ast::BinOp::ADD: case ast::BinOp::SUB: case ast::BinOp::MUL:
        case ast::BinOp::DIV: case ast::BinOp::REM: {
            if (!l->isInteger() || !r->isInteger())
                return errorType(b, "arithmetic operands must be integers");
            if (l != r) return errorType(b, "operand types must match");
            return l;
        }
        case ast::BinOp::ANDAND: case ast::BinOp::OROR:
            if (l->kind != TypeKind::Bool || r->kind != TypeKind::Bool)
                return errorType(b, "logical operands must be bool");
            return boolType();
        case ast::BinOp::EQ: case ast::BinOp::NE:
            if (l != r) return errorType(b, "equality operands must have the same type");
            requirePartialEq(l, b);      // 结构体/容器需 PartialEq
            return boolType();
        // LT/LE/GT/GE：同类型、可比较
        // SHL/SHR：两侧整数且同类型（见 shifts 套件）
        default: return errorType(b, "unsupported operator");
    }
}
```

必须覆盖的表达式节点（23 个）与关键规则：

| 节点 | 规则要点 | 验证套件 |
| --- | --- | --- |
| `IntLit` | 后缀/期望/回退 i32；范围检查；`-2147483648i32` 合法 | `casts-and-literals`, `expected-types` |
| `BoolLit` | bool | `boolean-and-short-circuit` |
| `Path` | 值命名空间查找；局部非可调用遮蔽函数时不回退（`rej-local-non-callable-shadow-prevents-function-lookup`）；函数不能当值（除调用 callee） | `names-and-shadowing` |
| `Unary` | `-` 仅有符号整数；`!` 仅 bool；`*` 解引用参考 `scalar-values-cannot-be-dereferenced`；`&`/`&mut` 借用 place | `scalar-reference-operators` |
| `Binary` | 算术同类型整数、比较同类型、逻辑 bool；引用脱一层 | `integer-arithmetic`, `boolean-and-short-circuit`, `shifts` |
| `Assign` | 左端必须可写 place；复合赋值左端可变；不得改变绑定类型 | `runtime-value-merges` 等 |
| `Cast` | 整数↔整数全保位；bool→整数允许；整数→bool 拒绝；引用拒绝 | `casts-and-literals` |
| `Call` | 参数个数/类型严格匹配；函数不可当值 | `calls-recursion-and-abi` |
| `MethodCall` | 按 receiver 类型查 impl；自动 ref/deref；方法无类型参数（turbofish 拒绝）；关联函数不能点调用 | `methods-and-self` |
| `FieldExpr` | 字段存在、类型正确；只读引用下的字段不可写 | `structs-and-fields` |
| `Index` | 数组/Vec 可索引；下标必须整数且为 `usize` | `arrays`, `vec-operations` |
| `StructExpr` | 字段名存在、不重复、不缺、类型匹配；求值顺序保留 | `structs-and-fields` |
| `ArrayLit` | 元素类型一致 | `arrays` |
| `ArrayRepeat` | 长度常量 usize；元素 Copy 或重复 1 次 | `arrays` |
| `Unit` | `()` | — |
| `If` | 条件 bool；无 else 时 then 必须 unit；有 else 时两分支 LUB | `blocks-if-and-never`, `reference-lub` |
| `Loop` | 结果为各 `break` 值的 LUB；无 break 为 `!` | `loops-and-jumps` |
| `While` | 条件 bool；结果恒 `()`；body 必须 unit | `loops-and-jumps` |
| `Break` | 只能在循环内；值只在 `loop` 中允许；参与 loop 结果类型 | `loops-and-jumps` |
| `Continue` | 只能在循环内 | `loops-and-jumps` |
| `Return` | 与函数返回类型匹配；`!` 类型 | `blocks-if-and-never` |
| `Block` | 语句逐个检查；尾表达式决定块类型；中间表达式语句必须 unit | `blocks-if-and-never` |

`Path` 查找示例：

```cpp
const SemaType* SemanticChecker::checkPath(const ast::Path& p) {
    if (p.path.segments.size() != 1) return errorType(p, "unresolved path");
    const std::string& name = p.path.segments[0].ident;

    if (const Symbol* s = currentScope().lookupValue(name)) {
        if (s->kind == SymbolKind::Function)
            return errorType(p, "function value is not allowed");
        return s->type;
    }
    return errorType(p, "unresolved name `" + name + "`");
}
```

---

### 任务 5：语句、块与控制流

- `LetStmt`：**初始化表达式里看不到正在定义的绑定**
  （`rej-unresolved-initializer`）；标注类型与初始化类型必须一致；
  `let` 后绑定可变性取 `Binding::mut_`；
- `ExprStmt`：非尾表达式语句类型必须 `()`（`rej-a-non-final-block-statement-without-semicolon-must-be-unit`）；
- `Block`：新作用域；`tail` 决定块类型，无 tail 为 `()`；
- `If/While/Loop/Break/Continue/Return` 见任务 4 表；
- **不可达代码**：`return/break/continue` 之后仍要做名称/类型检查
  （`unreachable-checks`；只有不可达处的 place 可变性错误属于 UB 可不报）；
- break 目标只能是**最内层** loop（`rej-a-jump-in-a-while-condition-cannot-target-that-while`
  等条件里的跳转规则解析器已处理，语义只查「必须在循环内」）。

循环上下文示例：

```cpp
struct LoopCtx {
    bool isWhile;
    std::vector<const SemaType*> breakTypes;
    bool sawBreak = false;
};

void SemanticChecker::checkBreak(const ast::Break& b) {
    if (loopStack_.empty()) { error(b, "break outside a loop"); return; }
    LoopCtx& ctx = loopStack_.back();
    if (b.value != nullptr) {
        if (ctx.isWhile) { error(b, "while cannot accept a break value"); return; }
        ctx.breakTypes.push_back(checkExpr(*b.value));
        ctx.sawBreak = true;
    } else if (ctx.sawBreak) {
        ctx.breakTypes.push_back(unitType());   // break; 视为 break ()
    }
}
// loop 结束：对 breakTypes 求 LUB；无 break → never 类型
```

---

### 任务 6：名称解析细节（遮蔽、命名空间、Self）

| 规则 | 示例/测试 |
| --- | --- |
| 同作用域重名拒绝（值/类型分别判） | `rej-duplicate-parameter`、`rej-duplicate-struct` 等 |
| 函数与常量共用值命名空间 | `rej-function-and-constant-share-the-value-namespace` |
| 局部可遮蔽外层/函数名；遮蔽后不再回退 | `names-and-shadowing` |
| `Self` 只在 impl 内指目标结构体 | `rej-self-outside-a-struct-impl` |
| `self` 只在方法内 | `rej-self-outside-a-method` |
| 方法查找：receiver 类型 → 自动 ref/deref → 同名多个不可判定即拒绝 | `rej-no-matching-method`、`rej-multiple...` |
| 关联函数不能用点调用 | `rej-an-associated-function-is-not-a-dot-call-method` |
| 局部遮蔽 `get_i32/print_i32/println_i32` 拒绝 | `protected-names` |

本地绑定与常量同名的规则：**let/参数名与可见的非限定常量冲突**属于规范保证的
UB（不会出现在测试里），实现时可选择报错或忽略。

---

### 任务 7：可变性与 place 检查

两类判断：**是不是 place**（可被赋值/借用）、**是否可变 place**。

```cpp
bool SemanticChecker::isPlace(const ast::Expr& e) {
    switch (e.kind) {
        case ast::NodeKind::Path:
        case ast::NodeKind::FieldExpr:
        case ast::NodeKind::Index:
            return true;
        case ast::NodeKind::Unary:
            return static_cast<const ast::Unary&>(e).op == ast::UnOp::DEREF;
        default:
            return false;   // 字面量、调用结果、运算结果都不是 place
    }
}

bool SemanticChecker::isMutablePlace(const ast::Expr& e) {
    switch (e.kind) {
        case ast::NodeKind::Path: {
            const auto* s = lookupLocal(...);
            return s && s->mut_;
        }
        case ast::NodeKind::FieldExpr:
            // 穿透字段：要求 receiver 是可变 place（共享引用/只读 Box/Vec 阻断）
            return isMutablePlace(*static_cast<const ast::FieldExpr&>(e).receiver);
        case ast::NodeKind::Unary: {
            const auto& u = static_cast<const ast::Unary&>(e);
            if (u.op != ast::UnOp::DEREF) return false;
            const SemaType* t = u.operand->type;
            return t && t->kind == TypeKind::Ref && t->mut_;
        }
        case ast::NodeKind::Index:
            // 数组/Vec 的可写性取决于容器本身；Vec 元素还要看元素可变性
            return isMutablePlace(*static_cast<const ast::Index&>(e).receiver);
        default:
            return false;
    }
}
```

赋值检查：

```cpp
void SemanticChecker::checkAssign(const ast::Assign& a) {
    if (!isPlace(*a.lhs)) { error(a, "assignment destination is not a place"); return; }
    if (!isMutablePlace(*a.lhs)) { error(a, "assignment destination is immutable"); return; }
    const SemaType* lt = checkExpr(*a.lhs);
    const SemaType* rt = checkExpr(*a.rhs, lt);   // 期望类型参与字面量定型
    if (lt && rt && lt != rt) error(a, "assignment cannot change the type");
}
```

对应套件：`references-and-mutability`、`vec-index-mutability`、
`copy-clone-and-equality` 中的可变性用例、`aggregate-arguments-and-reference-fields` 等。

---

### 任务 8：常量求值与字面量

`ConstValue` 只出现在三处：常量项初始化、数组长度、`[elem; N]` 重复次数。
实现一个受限求值器：

```cpp
std::optional<int64_t> evalConst(const ast::ConstValue& v, const Scope& global) {
    switch (v.kind) {
        case ast::NodeKind::IntConst: {
            const auto& c = static_cast<const ast::IntConst&>(v);
            return parseIntLiteral(c.literal);   // 处理进制/_/后缀与范围
        }
        case ast::NodeKind::BoolConst:
            return static_cast<const ast::BoolConst&>(v).value ? 1 : 0;
        case ast::NodeKind::PathConst:
            return lookupConst(static_cast<const ast::PathConst&>(v).path);
        case ast::NodeKind::NegConst: {
            auto m = evalConst(*static_cast<const ast::NegConst&>(v).magnitude, global);
            return m ? std::optional<int64_t>(-*m) : std::nullopt;
        }
        case ast::NodeKind::ParenConst:
            return evalConst(*static_cast<const ast::ParenConst&>(v).inner, global);
        default:
            return std::nullopt;
    }
}
```

关键规则：
- **整数字面量范围**：按「后缀 > 期望类型 > i32 回退」确定类型后检查范围；
  无期望类型且超出 i32 → 规范保证不会出现（UB）；
- 数组长度/重复次数必须为 `usize`（`rej-array-length-must-be-usize` 等）；
- 常量初始化类型必须与声明一致；
- **常量依赖环**（直接/间接/关联）必须拒绝
  （`constant-errors` 套件；求值时用「正在求值集合」检测环）；
- 无符号类型取负拒绝（`rej-unsigned-constant-negation-is-invalid`）。

---

### 任务 9：derive 与内建容器规则

| 规则 | 测试 |
| --- | --- |
| `Copy` 必须显式同时 derive `Clone` | `rej-copy-must-explicitly-request-clone` |
| `Eq` 必须显式同时 derive `PartialEq` | `rej-eq-must-explicitly-request-partialeq` |
| 重复 derive（同一/跨属性）拒绝 | `rej-repeated-derive-entry` 等 |
| 每个字段都必须支持请求的 derive（递归判定） | `rej-every-field-must-support-the-requested-derive` |
| `Box` 字段不能 `Copy`；可变引用不能 `Clone` | `rej-box-fields-cannot-derive-copy`、`rej-mutable-references-cannot-derive-clone` |
| 容器 derive 需要元素类型支持 | `rej-container-equality-requires-element-partialeq` 等 |
| 内建 `Box::<T>::new(x)` 恰一类型实参 + 一值实参；`Vec::<T>::new()` 恰一类型实参、无值实参；`Vec` 方法 push/remove/index 的类型规则 | `box-and-moves`, `nested-containers`, `vec-operations` |

示意：

```cpp
void SemanticChecker::checkDerive(const ast::StructDef& s) {
    std::set<std::string> seen;
    for (const auto& d : s.derives) {
        if (!seen.insert(d).second) error(s, "repeated derive " + d);
    }
    bool copy = seen.count("Copy"), clone = seen.count("Clone");
    bool partialEq = seen.count("PartialEq"), eq = seen.count("Eq");
    if (copy && !clone) error(s, "Copy requires Clone");
    if (eq && !partialEq) error(s, "Eq requires PartialEq");
    for (const auto& f : s.fields)
        checkFieldSupports(f, seen);   // 递归：数组/容器看元素，Box 不 Copy
}
```

---

### 任务 10：main 签名与保护名

```cpp
void SemanticChecker::checkEntry(const ast::Crate& crate) {
    const ast::Function* mainFn = nullptr;
    for (const auto& it : crate.items) {
        if (it->kind != ast::NodeKind::Function) continue;
        const auto& f = static_cast<const ast::Function&>(*it);
        if (f.name == "main") { mainFn = &f; }
    }
    if (mainFn == nullptr) { error(crate, "executable needs a top-level main"); return; }
    if (!mainFn->params.empty()) error(*mainFn, "main cannot have parameters");
    bool unitReturn = mainFn->returnType == nullptr ||
                      (mainFn->returnType->kind == ast::NodeKind::UnitType);
    if (!unitReturn) error(*mainFn, "main must return unit");
    // 泛型参数在 AST 中已丢弃；若保留过解析信息需单独检查（本实现丢弃）
}
```

保护名（`protected-names`）：
- 局部绑定/参数不能叫 `get_i32`、`print_i32`、`println_i32`；
- 结构体不能叫 `u32`、`isize`、`usize`、`bool`、`Box`、`Vec`、`Copy`、
  `Clone`、`PartialEq`、`Eq`（`i32` 也拒绝：`rej-protected-type-name-i32`）。

---

### 任务 11：自测与定位失败

```sh
# 单个用例
./compiler/rxc --stage semantic tests/official/semantic/names-and-shadowing/rej-unresolved-initializer.rx
echo $?          # 应为 1

# 全量 semantic 测试（目标：69 通过 / 167 通过，即全部通过）
make test FILTER=official:semantic

# 查看失败用例名与描述（description 就是规范条目）
cat tests/official/semantic/<suite>/manifest.json
```

建议按套件顺序推进（依赖从少到多）：
`entry` → `names-and-shadowing` → `namespace-errors` → `protected-names` →
`integer-arithmetic` / `boolean-and-short-circuit` / `casts-and-literals` →
`blocks-if-and-never` / `loops-and-jumps` → `constants-and-paths` /
`constant-errors` → `arrays` → `structs-and-fields` / `methods-and-self` /
`invalid-impls-and-generics` → `copy-clone-and-equality` → 引用/可变性各套件 →
`comprehensive-*`。

---

## 4. 推荐的实现顺序（里程碑）

| 里程碑 | 内容 | 通过判据 |
| --- | --- | --- |
| S1 | 诊断框架 + 类型表示 + 作用域 + 全局收集 | 框架能跑，全部 acc 仍接受 |
| S2 | 名称解析 + 重复/未定义/保护名 + main | `entry`、`names-and-shadowing`、`namespace-errors`、`protected-names` 全通过 |
| S3 | 字面量/运算符/类型匹配 | `integer-arithmetic`、`boolean-and-short-circuit`、`casts-and-literals`、`shifts` 全通过 |
| S4 | 语句/块/控制流 | `blocks-if-and-never`、`loops-and-jumps`、`unreachable-checks` 全通过 |
| S5 | 常量求值 + 数组 | `constants-and-paths`、`constant-errors`、`arrays` 全通过 |
| S6 | 结构体/impl/方法/derive | `structs-and-fields`、`methods-and-self`、`invalid-impls-and-generics`、`copy-clone-and-equality` 全通过 |
| S7 | 引用/可变性/容器 | 其余全部套件 + `comprehensive-*` |
| 完成 | `make test FILTER=official:semantic` | **236/236 通过** |

---

## 5. 常见坑

1. **两遍遍历**：先收全局符号再做检查，否则前向引用全部误报
   （手册 2.5.3 明确要求）；
2. **期望类型要向下传**：`let x: u32 = 1;` 的字面量 1 是 u32 而不是 i32；
   `e as u32`、函数实参、返回语句同理；
3. **块的值与语句的 unit 要求**：中间语句不是 unit 就报错；尾表达式不带分号；
4. **LUB**：if 两分支 / break 各值需要求最小上界（引用可变性合并），
   不可合并时拒绝；
5. **不可达代码仍要查**（除不可达处的 place 可变性错误）；
6. **方法查找要考虑自动借用**：`&self` 方法可作用于值/`&`/`&mut` receiver，
   `&mut self` 需要可变 place；
7. **诊断措辞不限**，但别崩溃/超时：`rej-*` 只要退出码 1 即可；
8. **`use` 声明直接忽略**；生命周期已在 AST 中丢弃，不要试图检查。

---

## 6. 验收标准

```sh
make -C compiler                     # 构建通过
make -C compiler selftest            # 146/146（回归）
make test FILTER=official:semantic   # 236/236（69 acc + 167 rej）
```

完成后即可进入下一阶段：AST → LLVM IR（见 `PLAN.md` 里程碑 M3）。
