# Semantic 阶段代码审查

> 审查对象：`compiler/src/rx/sema/`、`compiler/src/main.cpp` 的 semantic 入口。
>
> 基线日期：2026-11-08。
>
> 当前验证结果：
> - `make -C compiler`：通过；
> - `make -C compiler selftest`：**146/146**；
> - `make test FILTER=official:semantic`：**236/236**（69 个 acc + 167 个 rej）；
> - 代码规模：`checker.cpp` 约 2370 行，`checker.hpp` 142 行，
>   `types.cpp/hpp` 约 150 行，`symbols.hpp` 89 行。
>
> 本文面向 code review，重点回答四个问题：
> 1. Semantic 阶段为什么存在、负责什么；
> 2. 总体架构是什么（树状结构 + 文字解释）；
> 3. 具体实现了哪些规则；
> 4. 这些规则是如何实现的，以及 review 时应重点关注哪里。

---

## 1. 结论摘要

Semantic 阶段的职责可以概括为：

> **把“语法上成立”的 AST 变成“名字可解析、类型正确、控制流合法、可变性安全、
> derive/布局成立”的已标注 AST；不合法程序产生诊断并让编译器退出 1。**

实现上，它不是一次简单的 AST 遍历，而是分成：

1. **声明阶段**：把顶层函数、结构体、常量、impl 的名字放进全局作用域；
2. **收集阶段**：解析函数签名、结构体字段、关联函数/常量，支持前向引用；
3. **全局检查**：derive、递归布局、常量求值、main 入口；
4. **函数体检查**：作用域、类型推断/检查、控制流、可变性、容器方法；
5. **诊断输出**：任何错误都会进入 `diags_`，最终 `check()` 返回 `diags_.empty()`。

当前覆盖已经比较完整：S1–S7 的语义规则都已落在 `SemanticChecker` 中，
官方 semantic 236 个用例全部通过。主要 review 风险不在“规则缺失”，而在：

- `checker.cpp` 是一个 2000+ 行的单体文件，职责较多；
- `exprTypes_` 仍然是私有成员，未来 codegen 需要稳定的“语义模型”接口；
- `const_eval.cpp/hpp` 是 0 字节占位文件，常量求值实际在 `checker.cpp`；
- 方法查找、`stripRefs/stripDeref`、place 可变性传播是高风险区域，建议重点看测试覆盖；
- 显式容器内建调用（如 `Vec::push`）与普通函数调用的 `&mut` 使用检查是否完全一致，
  值得在 review 中确认。

---

## 2. Semantic 的目的

### 2.1 语言契约

Rx 语言的编译错误必须在编译期被拒绝，而不是留到运行时。Semantic 阶段负责：

| 类别 | 必须回答的问题 |
| --- | --- |
| 名称解析 | 这个名字是局部变量、函数、常量、结构体、关联函数还是内建函数？ |
| 类型检查 | 表达式类型是什么？操作数类型是否匹配？返回类型是否正确？ |
| 控制流 | `break`/`continue` 是否在循环内？`return` 类型是否正确？`loop` 的 break 值类型是否一致？ |
| 可变性 | 这个赋值目标是否可写？这个 `&mut` 是否来自可写 place？ |
| 容器/derive | `Vec`/`Box` 方法是否存在？`Clone`/`PartialEq`/`Eq` 是否被 derive？ |
| 布局 | 结构体是否通过内联字段形成无限大小？ |
| 入口 | 是否有顶层 `main`？`main` 是否无参数、无泛型、返回 unit？ |
| 常量 | 数组长度/关联常量是否能求值？是否循环依赖？ |

### 2.2 输入与输出

- **输入**：`frontend::parseSource()` 生成并通过语法检查的 `ast::Crate`。
- **输出**：
  - `bool check(const ast::Crate&)`：全部通过返回 `true`；
  - `std::vector<Diagnostic> diagnostics()`：每个错误包含行、列、消息；
  - 副作用：`exprTypes_`、`global_`、`associated_`、`consts_` 等内部模型；
  - 顶层 `main.cpp` 根据返回值决定进程退出码（0 接受、1 拒绝）。

### 2.3 为什么需要单独的 Semantic 阶段

- Parser 只能保证“语法像 Rx”，不能保证名字存在、类型正确；
- 同一个语法结构在不同上下文中含义不同：
  - `name` 可能是局部变量、函数、常量或类型；
  - `x.f()` 可能是用户方法、Vec 内建方法、Box clone 或 derive clone；
  - `&mut x` 是否合法取决于 `x` 所在 place 的可写性；
- 后续 codegen 需要类型和解析结论，Semantic 阶段的 `exprTypes_` 是这一信息的基础；
- 把错误集中在编译期，避免生成不可运行的 RV32IM 代码。

### 2.4 Semantic 不负责什么

- 不做代码生成/优化（M3/M4）；
- 不做运行期越界检查、drop 时序等运行时行为；
- 不执行完整借用检查器（Rx 的规则是有限的可变性/place 检查，而不是 Rust NLL）；
- 不检查运行时 panic/除零等动态错误。

---

## 3. 总体架构

### 3.1 编译流水线树

```text
rx-compiler/
├─ compiler/src/main.cpp
│  ├─ readFile()
│  ├─ rx::parseSource()
│  │  ├─ ANTLR Lexer / Parser
│  │  └─ AstBuilder → ast::Crate
│  └─ rx::sema::SemanticChecker::check(crate)
│     ├─ 成功 → exit 0
│     └─ 失败 → 打印 diagnostics → exit 1
│
├─ compiler/src/rx/ast.hpp
│  └─ 所有 AST 节点（Crate / Function / ExprNode / StmtNode / TypeRefNode ...）
│
└─ compiler/src/rx/sema/
   ├─ checker.hpp/.cpp     ← 语义检查主体
   ├─ types.hpp/.cpp       ← SemaType + TypeTable + describe()
   ├─ symbols.hpp          ← Symbol / SymbolKind / FieldInfo / Scope
   ├─ const_eval.hpp/.cpp  ← 目前为空文件；常量求值实际在 checker.cpp
   └─ semantic阶段*修改.md ← 历史修改记录（非运行时代码）
```

文字说明：

- `main.cpp` 是唯一入口。它先做语法分析；只有 `result.ok` 为真才进入 Semantic。
- `SemanticChecker` 接收整棵 `Crate`，不是逐文件、逐函数独立检查；因此可以看到
  顶层声明之间的前向引用。
- Semantic 结果不修改 AST 结构（只记录 `exprTypes_`），也不生成新树；
  它更像一个“带状态的递归类型检查器”。

### 3.2 SemanticChecker 内部数据树

```text
SemanticChecker
├─ TypeTable types_
│  ├─ deque<SemaType> pool_          // 所有类型对象的稳定存储
│  └─ map<tuple, SemaType*> cache_   // 类型 interning，保证指针唯一
│
├─ Scope global_
│  ├─ values_ : name → Symbol        // 函数、常量、内建值
│  └─ types_  : name → Symbol        // 结构体、内建类型
│
├─ associated_ : "Struct::name" → Symbol
│  ├─ 关联函数（self / 无 self）
│  └─ 关联常量
│
├─ implTargets_ : ImplBlock* → SemaType*
│  └─ 记录每个 impl 的目标结构体，检查 body 时恢复 self 类型
│
├─ consts_ : key → ConstInfo
│  ├─ key = "NAME" 或 "Struct::NAME"
│  └─ state: 0 未解析 / 1 解析中 / 2 完成 / 3 失败
│
├─ exprTypes_ : ExprNode* → SemaType*
│  └─ 每个表达式的最终类型（供后续 codegen/调试）
│
├─ loopStack_ : LoopCtx
│  ├─ isWhile / expected
│  ├─ breakTypes
│  └─ sawBreak
│
├─ selfType_ / currentHasSelf_ / currentReturnType_
│  └─ 当前函数/方法上下文
│
└─ diags_ : Diagnostic[]
   └─ {line, col, message}
```

### 3.3 检查流程树

```text
SemanticChecker::check(crate)
├─ 0. 重置状态
│  ├─ diags_.clear()
│  ├─ global_ = new Scope(nullptr)
│  ├─ associated_ / implTargets_ / consts_ / exprTypes_ 清空
│  └─ seedBuiltins()
│     ├─ get_i32 / print_i32 / println_i32
│     └─ i32 / u32 / isize / usize / bool
│
├─ 1. declareItem(crate.items)         // 只登记名字
│  ├─ Function  → global values
│  ├─ StructDef → global types + structType()
│  ├─ ConstItem → global values + recordConst()
│  └─ ImplBlock → 登记关联常量名
│
├─ 2. collectItem(crate.items)         // 解析签名/字段/关联项
│  ├─ collectFunction()
│  │  ├─ 参数类型、返回类型、self 形态
│  │  └─ 放到 global_ 或 associated_
│  ├─ collectStruct()
│  │  └─ 字段类型、字段重名、derive 列表
│  ├─ collectConst()
│  │  └─ 常量声明类型
│  └─ collectImpl()
│     ├─ impl 目标必须是用户结构体
│     ├─ 收集关联函数/常量
│     └─ 检查关联项重名
│
├─ 3. 全局检查
│  ├─ checkDerives(crate)              // Copy/Clone/PartialEq/Eq 规则
│  ├─ checkLayouts(crate)              // 无限内联布局
│  ├─ evaluateAllConstants()           // 常量固定点求值
│  └─ checkEntry(crate)                // main 签名
│
├─ 4. 函数体检查
│  ├─ 顶层 Function → checkBody(f, nullptr)
│  └─ ImplBlock 内 Function → checkBody(f, target)
│     └─ checkExpr → checkExprImpl
│        ├─ checkBlock / checkStmt
│        ├─ checkUnary / checkBinary / checkAssign / checkCast
│        ├─ checkCall / checkMethodCall
│        ├─ checkStructExpr / checkArrayLit / checkArrayRepeat
│        ├─ checkField / checkIndex
│        └─ checkIf / checkLoop / checkWhile
│
└─ 5. 返回 diags_.empty()
```

### 3.4 文字说明：为什么采用这个顺序

1. **先 declare，后 collect**：允许函数/结构体前向引用；例如函数 A 调用后面定义的函数 B。
2. **先 collect，后检查 body**：收集阶段建立完整签名，body 检查时无需担心“函数还没看到”。
3. **derive/layout/const 在 body 之前**：这些是全局性质，先失败可以避免在 body 检查中
   继续传播无意义类型；数组长度常量也必须在类型解析时可用。
4. **entry 在 body 之前**：尽早拒绝没有 `main` 的程序；`main` 签名错误不会被 body
   噪声掩盖。
5. **body 按 crate 顺序检查**：每个函数使用新的局部 `Scope`，但共享全局符号表；
   `self`/返回类型通过 `selfType_`/`currentReturnType_` 临时设置并在结束时恢复。

---

## 4. 数据模型

### 4.1 `Diagnostic`

```cpp
struct Diagnostic {
    int line;
    int col;
    std::string message;
};
```

- `error(const ast::Node&, string)` 从节点 `Span` 取行列；
- 所有错误累积，不在第一个错误处中断；
- `main.cpp` 打印 `sourcePath:line:col: message`，退出码 1；
- 无异常作为控制流，便于批量报告。

### 4.2 `SemaType` 与 `TypeTable`

`SemaType` 是语义类型的统一表示：

```cpp
enum class TypeKind {
    Unit, Bool, I32, U32, Isize, Usize,
    Struct, Array, Ref, Box, Vec, Never, Unknown
};
struct SemaType {
    TypeKind kind;
    bool mut_;                 // 仅 Ref 使用
    const SemaType* elem;      // Array/Ref/Box/Vec 的元素
    std::string structName;    // Struct
    int64_t arrayLen;          // Array
};
```

`TypeTable` 用 **interning**：

```cpp
intern(kind, elem, len, mut, name) {
    key = (kind, elem, len, mut, name);
    if (cache 中存在) return 已存在指针;
    pool_.emplace_back(kind);       // deque，指针稳定
    cache_[key] = &pool_.back();
    return &pool_.back();
}
```

设计要点：

- 类型用**指针相等**比较（`l == r`），而不是逐字段比较；
- `deque` 保证扩容时元素地址稳定；
- 缓存 key 包含 `elem` 指针、长度、mut、结构体名；
- `Unknown` 是错误恢复类型，不是用户可写的类型；
- 后续 codegen 可以直接用 `SemaType*` 判断类型，但必须保证指针来自同一个 `TypeTable`。

常见构造：

| 方法 | 结果 |
| --- | --- |
| `types_.unit()` | `()` |
| `types_.boolType()` | `bool` |
| `types_.i32()/u32()/isize()/usize()` | 整数 |
| `types_.structType(name)` | `S` |
| `types_.arrayOf(elem, len)` | `[T; N]` |
| `types_.refTo(elem, mut)` | `&T` / `&mut T` |
| `types_.boxOf(elem)` | `Box<T>` |
| `types_.vecOf(elem)` | `Vec<T>` |
| `types_.never()` | `!` |
| `types_.unknown()` | `<?>` |

### 4.3 `Symbol` 与 `Scope`

```cpp
enum class SymbolKind {
    Local, Param, Const, Function, Struct, BuiltinFn, BuiltinType
};

struct Symbol {
    SymbolKind kind;
    const SemaType* type;
    bool mut_;
    vector<const SemaType*> paramTypes;
    vector<FieldInfo> fields;
    vector<string> derives;
    bool isMethod;
    bool hasSelf;
    bool selfRef;
    bool selfMut;
};
```

`Scope` 是链式作用域：

```text
local block scope → function params scope → global scope
```

- `values_` 与 `types_` 分开：Rx 的值命名空间和类型命名空间互不冲突；
- `lookupValue/lookupType` 从内向外查找；
- `defineValue` 用于 `let` 遮蔽（同名新变量替换当前 scope 的值）；
- `addValue/addType` 用于声明阶段，重复声明返回 `false`；
- 全局 `Scope` 的父指针为 `nullptr`。

### 4.4 `ConstEval` / `ConstInfo`

```cpp
struct ConstEval {
    bool ok;
    const SemaType* type;
    int64_t intValue;
    bool boolValue;
    bool isBool;
};

struct ConstInfo {
    const ast::ConstItem* item;
    std::string owner;
    int state; // 0 未解析 / 1 解析中 / 2 完成 / 3 失败
    const SemaType* type;
    int64_t intValue;
    bool boolValue;
    bool isBool;
};
```

- `ConstInfo` 是常量表的节点；
- `state` 用于检测循环依赖（1 → 再次访问即报 cycle）；
- `owner` 区分顶层 `NAME` 与关联 `Struct::NAME`；
- 求值结果是整型/布尔二选一，数组长度只接受 `usize`。

### 4.5 `LoopCtx` 与 `exprTypes_`

- `LoopCtx`：当前循环的上下文，记录是否是 `while`、期望的 break 类型、
  收集到的 break 值类型、是否出现过 break；
- `exprTypes_`：`ExprNode* → SemaType*`；`checkExpr()` 每次检查后写入；
  这是未来 codegen 的类型来源，但目前没有 public API。

---

## 5. 执行流程与各阶段实现

### 5.1 入口与重置

`checker.cpp:89`：

```cpp
bool SemanticChecker::check(const ast::Crate& crate) {
    diags_.clear();
    global_ = std::make_unique<Scope>(nullptr);
    associated_.clear();
    implTargets_.clear();
    consts_.clear();
    exprTypes_.clear();
    currentConstOwner_.clear();
    seedBuiltins();

    for (item : crate.items) declareItem(*item);
    for (item : crate.items) collectItem(*item);

    checkDerives(crate);
    checkLayouts(crate);
    evaluateAllConstants();
    checkEntry(crate);

    for (item : crate.items) {
        if (Function) checkBody(f, nullptr);
        if (ImplBlock) for (ImplFunction) checkBody(f, target);
    }
    return diags_.empty();
}
```

要点：

- `global_` 每次 `check()` 重新创建，避免跨编译单元污染；
- `types_` 不重置；`TypeTable` 可在同一 checker 生命周期内复用；
- 所有阶段只追加诊断，不抛异常；
- `RX_DUMP_SYMBOLS` 环境变量可触发 `debugDump()`，用于调试。

### 5.2 声明阶段：`declareItem`

`checker.cpp:235`：

- 顶层函数：`global_->addValue(name, Symbol{Function})`；重复报错；
- 结构体：
  - 保护类型名检查（`i32/bool/Box/Vec/derive 名` 等）；
  - `types_.structType(name)`；
  - `global_->addType(name, Symbol{Struct, st})`；
- 顶层常量：
  - `global_->addValue(name, Symbol{Const})`；
  - `recordConst(c, "", name)` 先登记，后续按需求值；
- impl：
  - 只提前登记关联常量的 key（`owner::name`），
    因为 `collectImpl` 需要知道 impl 目标，晚一点做。

**目的**：建立“名字存在性”，让后续 collect/body 支持前向引用。

### 5.3 收集阶段：`collectItem`

#### 5.3.1 `collectFunction`

`checker.cpp:305`：

1. 创建 `Symbol{SymbolKind::Function}`；
2. 遍历参数：
   - `SelfParam`：只有 impl 内允许；记录 `hasSelf/selfRef/selfMut`；
   - `ValueParam`：参数名重复/保护名检查；`resolveType` 得到类型，加入 `paramTypes`；
3. 解析返回类型；缺省为 `unit`；
4. 如果是 impl 函数：
   - key = `structName::funcName`；
   - 重复关联项检查；
   - 存入 `associated_`；
5. 顶层函数：写回 `global_` 中已声明的函数槽。

**注意**：`paramTypes` 只在解析成功时 push；如果类型解析失败，后续参数个数检查可能
产生级联诊断，但 `diags_` 已非空，最终仍会拒绝。

#### 5.3.2 `collectStruct`

`checker.cpp:352`：

- 从 `global_` 取已注册的 Struct Symbol；
- 设置 `selfType_`，使字段类型里的 `Self` 可解析；
- 遍历字段：
  - 字段名重复检查；
  - `resolveType` 字段类型；
  - 写入 `registered->fields`；
- 保存 `derives` 列表；
- 恢复 `selfType_`。

字段解析支持数组/引用/结构体/Box/Vec；数组长度通过 `evalConstAsUsize` 立即求值，
因此数组长度必须是可求值常量。

#### 5.3.3 `collectConst`

`checker.cpp:372`：

- 找到 `global_` 中已登记的 Const 槽；
- 只解析声明类型 `slot->type = resolveType(*c.type)`；
- 真正的值求值推迟到 `evaluateAllConstants()`，以支持常量间前向引用和循环检测。

#### 5.3.4 `collectImpl`

`checker.cpp:378`：

1. `resolveType(*impl.type)` 得到目标；
2. 目标必须是 `TypeKind::Struct`，否则报错 `impl target must be a user struct`；
3. 记录 `implTargets_[&impl] = target`；
4. 设置 `selfType_ = target`；
5. 遍历 impl 项：
   - `ImplFunction`：`collectFunction(f, target)`；
   - `ImplConst`：
     - 解析类型；
     - key = `target->structName::name`；
     - 与已有 associated 项重名检查；
     - 存入 `associated_`；
6. 恢复 `selfType_`。

**关键设计**：所有 impl 关联项放在一个扁平 map `associated_` 中，key 是
`Struct::name`。这样 `checkCall`/`checkMethodCall` 只需一次查找，不需要遍历 impl。

### 5.4 类型解析：`resolveType` / `resolveTypePath`

`checker.cpp:407`：

- `UnitType` → `unit`；
- `ParenType` → 递归内层；
- `PathType` → `resolveTypePath`；
- `RefType` → `refTo(inner, mut)`；
- `ArrayType` → `arrayOf(elem, evalConstAsUsize(len))`；
- 其他 → `unsupported type`。

`resolveTypePath`（`checker.cpp:435`）：

1. 只支持单段路径（`S`、`Box`、`Vec`、`Self` 等）；
2. 非 `Box/Vec` 的类型带 `TypeArg` → 报 `type arguments are not supported`；
3. `Self`：
   - 必须在 impl 上下文中；
   - 返回 `selfType_`；
4. `Box`/`Vec`：
   - 必须恰好一个 `TypeArg`；
   - 递归解析元素类型；
   - 调 `types_.boxOf/vecOf`；
5. 普通类型名：
   - `global_->lookupType(name)`；
   - 未找到报 `unresolved type`；
   - 返回 `sym->type`。

**目的**：把语法层面的 `TypeRefNode` 统一归一为 `SemaType*`；之后所有检查只比较指针。

### 5.5 全局检查

#### 5.5.1 `checkDerives`

`checker.cpp:2328`：

1. 对每个 `StructDef`：
   - `seen` 检测重复 derive；
   - 计算 `copy/clone/partialEq/eq` 四个布尔；
2. 规则：
   - `Copy` 必须同时 `Clone`；
   - `Eq` 必须同时 `PartialEq`；
3. 对每个字段递归检查：
   - `Copy` → `isCopy(field.type)`；
   - `Clone` → `isClone(field.type)`；
   - `PartialEq` → `isPartialEq(field.type)`；
   - `Eq` → `isEq(field.type)`；
4. 不满足时给出字段级错误。

递归谓词在 `checker.cpp:1913` 起：

- `isCopy`：
  - 标量/unit/never/unknown → true；
  - 数组 → 元素；
  - `&T` → 仅共享引用（`!mut_`）；
  - 结构体 → 是否 derive `Copy`；
  - `Box`/`Vec` → false；
- `isClone`：
  - 标量/数组/引用/Box/Vec 递归；
  - 结构体 → 是否 derive `Clone`；
  - `&mut T` → false；
- `isPartialEq`/`isEq`：
  - 标量/数组/引用/Box/Vec 递归；
  - 结构体 → 对应 derive。

**注意**：结构体的 `isClone` 只检查 derive 标志，不检查字段；字段检查由
`checkDerives` 单独做。这样避免递归类型（`Node { children: Vec<Node> }`）在谓词里无限递归。

#### 5.5.2 `checkLayouts`

`checker.cpp:2274`：

- 对每个 Struct 做 DFS：
  - `visiting` 检测当前路径是否回到自己；
  - `done` 缓存已确认合法的结构体；
  - `Array` 递归元素；
  - `Struct` 递归字段；
  - `Ref`/`Box`/`Vec` 直接返回 true（指针打断内联布局）；
- 发现环 → `struct S has an infinite inline layout`；
- 每个结构体使用独立的 `visiting/done`，因此互递归 A→B→A 会分别报错。

**目的**：在 codegen 前拒绝无限大小类型。数组是内联的，所以 `[Bad; 1]` 也视为环。

#### 5.5.3 `evaluateAllConstants`

`checker.cpp:1890`：

- 收集 `consts_` 中所有 key；
- 对每个 key 调 `evalConstByKey`；
- 该函数是“按需求值 + 状态机”：
  - state 2 → 直接返回缓存；
  - state 3 → 失败；
  - state 1 → 检测到循环依赖，报错并标记失败；
  - state 0 → 标记 1，解析声明类型，求值 initializer，校验类型，写回 2/3。
- `evalConstValue` 处理：
  - `IntConst`：后缀/类型/范围/进制；
  - `BoolConst`；
  - `PathConst`：单段或 `Owner::NAME`，查 `consts_`；
  - `NegConst`：只允许有符号类型；
  - `ParenConst`。
- `evalConstAsUsize` 用于数组长度/重复次数：要求结果类型必须是 `usize`。

**目的**：支持常量前向引用、循环检测、数组长度和关联常量。

#### 5.5.4 `checkEntry`

`checker.cpp:495`：

- 找第一个顶层 `Function` 名为 `main`；
- 无 main → `an executable needs a top-level main`；
- main 不能有泛型参数；
- main 不能有参数；
- main 返回类型必须是显式 `UnitType` 或省略；
- 否则报错。

**注意**：main 的重复声明由 `declareItem` 的顶层函数重名检查负责。

### 5.6 函数体检查

#### 5.6.1 `checkBody`

`checker.cpp:620`：

1. 保存 `selfType_/currentHasSelf_/currentReturnType_`；
2. 设置当前函数上下文：
   - 找 `SelfParam`，计算 `selfValueType`（`T` / `&T` / `&mut T`）；
   - `currentHasSelf_ = hasSelf`；
   - `currentReturnType_` 解析返回类型；
3. 清空 `loopStack_`；
4. 创建参数 `Scope params(global_.get())`：
   - `self` → Param Symbol（mut 标记 `mut self`）；
   - 普通参数 → Param Symbol；
5. `checkExpr(*f.body, params, currentReturnType_)`；
6. `expectType(bodyType, currentReturnType_, *f.body)`；
7. 恢复上下文。

**作用**：把“函数签名上下文”注入检查器；参数作用域以全局作用域为父。

#### 5.6.2 `checkBlock`

`checker.cpp:545`：

- 创建 `Scope scope(&parent)`，实现块级作用域；
- 遍历语句：
  - 最后一条无分号 `ExprStmt` 且无 tail → 作为块值；
  - 其他语句 → `checkStmt`；
  - 若表达式类型为 `Never`，标记 `diverged`；
  - 非最后、无分号、非 unit/never → 报错；
- 有 tail → `checkExpr(*tail, expected)`；
- 否则返回最后值；如果 `diverged` → `Never`，否则 `Unit`。

**作用**：把 Rx 的“块尾表达式/无分号表达式”规则集中在一处，并传播 `Never`。

#### 5.6.3 `checkStmt`

`checker.cpp:590`：

- `EmptyStmt` → unit；
- `LetStmt`：
  - 解析声明类型（可为空）；
  - `checkExpr(init, expected)`；
  - `expectType`；
  - `checkMutableRefUse`（处理 `let target: &mut T = values[0]` 这类重借用）；
  - 保护值名检查；
  - `scope.defineValue(name, Symbol{Local, type, mut_})`；
- `ExprStmt` → 检查表达式；
- 其他 → unit。

#### 5.6.4 `checkExpr` 总入口

`checker.cpp:667`：

```cpp
const SemaType* checkExpr(const ExprNode& e, Scope& scope,
                          const SemaType* expected) {
    const SemaType* t = checkExprImpl(e, scope, expected);
    exprTypes_[&e] = t; // 记录最终类型
    return t;
}
```

`checkExprImpl` 是大型 switch，分派到：

- 字面量/路径/结构体/数组/引用/二元/赋值/转换/调用/方法/字段/索引；
- `if`/`loop`/`while`/`break`/`continue`/`return`/块。

**重要**：`exprTypes_` 记录的是“检查后的最终类型”，包括 `Unknown`；后续 codegen
应以它为准，但需过滤 `Unknown`（semantic 失败时不会进入 codegen）。

### 5.7 表达式检查规则

#### 5.7.1 字面量与路径

- `checkIntLit`：
  - 后缀 `i32/u32/isize/usize` 决定类型；
  - 无后缀：若 expected 是整数则采用 expected，否则 `i32`；
  - 范围检查：`literalFits`，负数最小幅度特殊处理；
  - 后缀与 expected 不匹配报错。
- `BoolLit`：expected 必须是 bool 或空；
- `Path`：
  - `findValue` 解析局部/参数/常量/函数；
  - 函数/Builtin 作为值返回 `Unknown`（只有调用位置有意义）；
  - 变量返回其 Symbol 类型。

#### 5.7.2 一元/二元/赋值/转换

`checkUnary`：

- `NEG`：只允许有符号整数；字面量允许 `-2147483648` 的幅度；
- `NOT`：bool 或整数；
- `DEREF`：操作数必须是 `Ref`/`Box`，返回 elem；
- `REF/REF_MUT/REF2/REF2_MUT`：
  - 计算引用深度；
  - `&mut` 对 place 要求 `placeWritable`；
  - 临时值（非 place）允许 `&mut 20`；
  - 返回 `refTo(...)`，必要时再包一层。

`checkBinary`：

- 算术/位/移位：
  - 算术要求整数；
  - 位运算允许整数或 bool；
  - 移位要求两侧整数；
  - 算术/位/移位会先 `derefOneShared`（自动解引用一次共享引用）；
  - 可变引用参与算术 → 报错；
- 比较：
  - `==/!=` 要求同类型 + `isPartialEq`；
  - 排序允许 `r` 强制到 `l`（`canCoerce(r,l)`），可变左操作数不能变成共享；
- `&&/||` 要求 bool。

`checkAssign`：

1. 检查 LHS 是 place；
2. `isMutablePlace` 检查可写；
3. `ASSIGN`：RHS 以 LHS 类型为 expected；
4. 复合赋值：
   - RHS 自动 `derefOneShared`（支持 `x -= &2`）；
   - 移位要求整数；
   - bool 只允许 `&= |= ^=`；
   - 其他复合赋值要求整数；
5. 返回 unit。

`checkCast`：

- 源/目标都必须是整数或 bool；
- 整数 → bool 明确禁止（`integer-to-bool cast is unsupported`）；
- 其他合法组合返回目标类型。

#### 5.7.3 结构体/数组/字段/索引

- `checkStructExpr`：
  - 解析结构体；
  - 未知字段、重复字段、缺失字段；
  - 每个字段按字段类型检查；
  - 返回结构体类型。
- `checkArrayLit`：
  - 有 expected array 时检查长度；
  - 无 expected 时对元素做 `lub`；
  - 返回 `arrayOf(elem, count)`。
- `checkArrayRepeat`：
  - 检查元素；
  - `evalConstAsUsize(count)`；
  - 与 expected 长度比较；
  - `N > 1` 时元素必须 `isCopy`。
- `checkField`：
  - `stripDeref` 去掉引用/Box；
  - 必须是结构体；
  - 按字段名查 `Symbol.fields`；
  - 找不到 → `unknown field`。
- `checkIndex`：
  - 索引必须是 `usize`；
  - `stripDeref` 后必须是数组/Vec；
  - 返回 elem。

#### 5.7.4 调用与方法

`checkCall`（`checker.cpp:1085`）分为：

1. **多段路径**：
   - `Box::new` / `Box::clone`；
   - `Vec::new/push/remove/len/clone`；
   - `Struct::assoc`；
   - `Struct::clone` derive 兜底；
   - `Self::...`；
2. **单段路径**：
   - 检查函数泛型参数（禁止）；
   - `findValue(..., asCallee=true)`；
   - 参数个数、逐个 `expectType`、`checkMutableRefUse`；
3. 其他 callee：只检查子表达式。

`checkMethodCall`（`checker.cpp:1318`）的查找顺序非常关键：

```text
1. 求 receiver 类型
2. 检查 turbofish（禁止）
3. refBase = stripRefs(recv)
   - refBase 是 Vec → Vec 内建方法
   - refBase 是 Box 且 name == clone → Box clone
4. base = stripDeref(recv)
   - base 是 Struct → 找 Struct::name 的用户方法
   - base 是 Vec → Vec 内建方法
   - base 是 Array 且 name == len → usize
5. clone 兜底：
   - Struct 且 isClone → base
   - 共享引用 → clone 引用自身
   - 可变引用 → 拒绝
   - 其他 isClone 类型 → 自身
6. 否则 no matching method
```

这个顺序解决了几个真实 bug：

- `&Box<T>.clone()` 不能被 `stripDeref` 直接剥成 `T`，否则错过 Box clone；
- `Vec` 的 clone 应优先于解引用后的用户方法；
- derive clone 与固有 clone 必须由语义阶段决定优先级，IR 不再猜。

`checkArgs` 负责参数个数/类型；`receiverMutable` 负责 `&mut self`/push/remove 的接收者可写性。

#### 5.7.5 if/loop/while/break/continue/return

- `checkCondition`：
  - 临时清空 `loopStack_`，防止在条件里用 `break/continue`；
  - 检查条件表达式；
  - 恢复循环栈。
- `checkIf`：
  - 条件必须 bool；
  - then 分支用 `checkBlock`；
  - 无 else 时 then 必须是 unit/never；
  - 有 else 时用 expected 或 `lub` 合并分支类型。
- `checkLoop`：
  - push `LoopCtx{isWhile=false, expected}`；
  - body 必须 unit/never；
  - 无 break → `Never`；
  - 有 break → 对所有 break 类型做 `lub`。
- `checkWhile`：
  - body 必须 unit/never；
  - 不接受 break value；
  - 返回 unit。
- `Break`：
  - loopStack 空 → 报错；
  - while + value → 报错；
  - 记录 break 类型到 `ctx.breakTypes`；
  - 返回 Never。
- `Continue`：loopStack 空 → 报错；返回 Never。
- `Return`：
  - 有值：以 `currentReturnType_` 为 expected 检查；
  - 无值：返回类型必须是 unit/never；
  - 返回 Never。

### 5.8 引用与可变性实现

这是 Semantic 中最复杂的部分之一，相关函数：

```text
isPlaceExpr(e)
  ├─ Path / FieldExpr / Index / Unary(DEREF) → true
  └─ 其他 → false

isMutablePlace(e)
  └─ placeWritable(e)

placeWritable(e)
  ├─ Path      → Symbol.mut_
  ├─ Field/Index → containerWritable(receiver)
  └─ Unary(DEREF) → derefWritable(operand)

containerWritable(e)
  ├─ Unknown → true
  ├─ Ref(mut) → refUsable(e)
  ├─ Ref(shared) → false
  ├─ Box → placeWritable(e) 或临时值 true
  └─ 其他 place → placeWritable(e)

derefWritable(e)
  ├─ Ref(mut) → refUsable(e)
  ├─ Ref(shared) → false
  ├─ Box → containerWritable(e)
  └─ 其他 → false

refUsable(e)
  ├─ 共享引用 → false
  ├─ Path → true
  ├─ Field/Index → containerWritable(receiver)
  └─ Unary(DEREF) → 根据 operand 的 Ref/Box 递归
```

`checkMutableRefUse(e, actual, expected)`：

- 只在 actual 是 `&mut` 且 expected 也是 `&mut` 时检查；
- 如果 `e` 是 place，要求 `refUsable(e)`；
- 用于：
  - `let target: &mut T = values[0]`；
  - 函数/方法/关联函数实参中的 `&mut` 重借用；
- `&mut T` 到 `&T` 的强制是“读取”，不要求容器可写。

**直观例子**：

```rust
fn f(values: Vec<&mut i32>) {
    *values[0] = 1; // 拒绝
}
```

检查路径：

```text
checkAssign
→ isMutablePlace(*values[0])
→ placeWritable(Deref(Index))
→ derefWritable(Index)
→ refUsable(Index)
→ containerWritable(values Path)
→ placeWritable(values)
→ Symbol.mut_ == false
→ false → "cannot assign to an immutable place"
```

而 `values: &mut Vec<&mut i32>` 时：

```text
containerWritable(values Path)
→ type Ref(mut)
→ refUsable(values Path) == true
→ 允许
```

这正是 S7 的 `vec-index-mutability` 规则。

### 5.9 常量与布局的交互

- Struct 字段的数组长度在 `collectStruct` 时通过 `resolveType` → `evalConstAsUsize`
  立即求值；
- 常量求值支持按需递归，因此常量可以前向引用；
- `checkLayouts` 在所有字段收集完之后执行，用 `SemaType` 图检测内联环；
- `Box`/`Vec`/`Ref` 字段在布局检查中直接视为“打断环”；
- 数组元素是内联的，所以数组环也会被检测。

---

## 6. 具体实现了哪些规则（按 review 维度）

| 维度 | 已实现规则 | 主要函数 |
| --- | --- | --- |
| 名称/作用域 | 全局/局部作用域、遮蔽、值/类型命名空间、未定义/重复、保护名、`self`/`Self` 上下文 | `declareItem`、`collect*`、`findValue`、`findStructSymbol` |
| 类型解析 | 基础类型、引用、数组、结构体、`Box`/`Vec`、`Self`、禁止用户类型泛型 | `resolveType`、`resolveTypePath`、`TypeTable` |
| 整数 | 后缀、进制、下划线、范围、负最小幅度、i32/u32/isize/usize | `parseIntegerLiteral`、`literalFits`、`checkIntLit` |
| 运算 | 算术/位/移位/比较/短路/一元/复合赋值/cast | `checkUnary`、`checkBinary`、`checkAssign`、`checkCast` |
| 控制流 | if/loop/while/break/continue/return、尾表达式、Never、break 值 LUB | `checkBlock`、`checkIf`、`checkLoop`、`checkWhile` |
| 结构体 | 字段声明、重复/缺失/未知字段、字段访问 | `collectStruct`、`checkStructExpr`、`checkField` |
| impl | 目标必须是结构体、关联函数/常量、重名、self 形态、方法调用 | `collectImpl`、`collectFunction`、`checkMethodCall` |
| 容器 | `Box::new/clone`、`Vec::new/push/remove/len/is_empty/clone`、数组 `len` | `checkCall`、`checkMethodCall`、`vecMethods` |
| 引用 | `&/&mut/&&`、解引用、共享引用自动解引用、`&mut -> &` 强制、引用比较/排序 | `checkUnary`、`checkBinary`、`canCoerce` |
| 可变性 | place 识别、可写性传播、`&mut` 借用、重借用、Vec 索引可写性 | `isMutablePlace`、`placeWritable`、`refUsable`、`checkMutableRefUse` |
| derive | Copy/Clone/PartialEq/Eq 依赖关系、字段递归支持、重复 derive | `checkDerives`、`isCopy/isClone/isPartialEq/isEq` |
| 布局 | 结构体/数组内联环、Box/Vec/Ref 打断 | `checkLayouts` |
| 常量 | 顶层/关联常量、前向引用、循环依赖、数组长度/重复次数 | `recordConst`、`evalConstValue`、`evalConstByKey` |
| 入口 | 顶层 main、无参数、无泛型、返回 unit | `checkEntry` |
| Use | 解析后忽略（不参与名称解析） | `collectItem` 的 `UseDecl` 分支 |

---

## 7. 关键实现细节与代码审查重点

### 7.1 两阶段收集与前向引用

`declareItem` 只登记名字，`collectItem` 才解析签名/字段。这样：

```rust
fn a() { b(); }  // a 先出现
fn b() {}        // b 后声明
```

在 `checkBody(a)` 时，`b` 已在 `global_` 中有完整签名。

Review 关注：

- `declareItem` 与 `collectItem` 必须保持“同名同 kind”；
- 新增顶层 Item 类型时，两个 switch 都要补，否则会出现“名字存在但签名为空”；
- `collectFunction` 的参数类型解析失败时只跳过 push，可能造成后续“参数个数不匹配”
  的级联诊断；这是可接受的错误恢复，但 review 时要确认不会崩溃。

### 7.2 指针相等的类型系统

`SemaType` 通过 `TypeTable::intern` 唯一化，所有类型比较都用 `l == r`：

- 优点：快、简单、结构体/容器递归类型不会重复分配；
- 风险：任何在 `TypeTable` 之外构造的 `SemaType` 都会破坏指针相等；
- Review 建议：未来 codegen/typed model 只能持有 `TypeTable` 产生的指针，
  或者提供统一的 `typeEquals`，不要手写 `SemaType{...}`。

### 7.3 `canCoerce` 与 `lub`

`canCoerce(actual, expected)`（`checker.cpp:145`）：

1. 相同指针 → true；
2. 任一侧 Unknown → true（错误恢复）；
3. actual 为 Never → true；
4. expected 非引用 → false；
5. actual 非引用 → false；
6. expected 是 `&mut` 而 actual 是 `&` → false；
7. 对 actual 的元素递归：
   - Box 自动剥一层；
   - Ref 如果 `mut && !expected.mut` → false（`&mut -> &` 不允许在深层反向）；
   - 否则继续；
8. 指针相等 → true。

`lub(a,b)`（`checker.cpp:181`）：

- null/Unknown/Never 特判；
- 相同指针 → 相同；
- 两个引用且 elem 相同 → `refTo(elem, a.mut && b.mut)`（共享优先）；
- 否则 null（调用方报错）。

Review 关注：

- `canCoerce` 只处理 actual 侧的 Box/Ref 剥离，expected 侧结构必须完全匹配；
- `lub` 只合并引用，不合并 `if` 分支的结构体/数组；测试中的分支类型要么相同，
  要么通过引用 LUB；如果未来要支持更宽泛的 LUB，需要扩展；
- `Never` 强制规则要与控制流检查一致。

### 7.4 方法查找顺序与 `stripRefs/stripDeref`

`checkMethodCall` 的两个辅助函数：

```cpp
stripRefs(t)   // 只剥引用，保留 Box/Vec
stripDeref(t)  // 剥引用和 Box
```

顺序：

1. `refBase = stripRefs(recv)`：先看 `Vec`/`Box` 容器方法；
2. `base = stripDeref(recv)`：再看用户结构体方法；
3. array `len`、clone 兜底。

Review 关注：

- `stripDeref` 会剥掉所有 Box/Ref 层，不适合单独用于“判断容器方法”；
- Box clone 必须在 `stripDeref` 之前处理，否则 `&Box<T>` 会被剥成 T；
- Vec dot clone 的优先级高于用户结构体方法；
- 任何新增容器方法（例如 `Vec::is_empty`）都要同时改
  `vecMethods`（点调用）与 `checkCall`（显式 `Vec::is_empty(&v)`）；
- 显式 `Vec::push` 的参数检查当前没有调用 `checkMutableRefUse`，review 时确认
  是否与普通函数的 `&mut` 重借用规则保持一致。

### 7.5 place/可变性传播

函数调用关系：

```text
checkAssign
→ isMutablePlace
→ placeWritable
→ containerWritable
→ refUsable
→ containerWritable / derefWritable（递归）
```

Review 关注：

- `placeWritable(Path)` 只看 `Symbol.mut_`；参数 `mut x` 的 `mut_` 在 `checkBody`
  中由 `Binding.mut_` 设置；
- `FieldExpr/Index` 的可写性由“容器是否可写”决定；
- `Box` 直接拥有元素，`Box<T>` 为不可变 place 时仍不能写；
- `Vec` 索引要求整个 Vec 可写；
- `&mut` 重借用只在 expected 也是 `&mut` 时检查（`&mut -> &` 是读取）；
- `refUsable` 对共享引用直接返回 false，防止通过 `&` 外层写目标；
- 这套逻辑是 S7 最容易回归的部分，修改后至少跑：
  `references-and-mutability`、`scalar-reference-operators`、`vec-index-mutability`。

### 7.6 常量求值状态机

`ConstInfo.state`：

```text
0 未解析
  → 1 解析中
      → 2 完成
      → 3 失败（类型错/循环/无效）
```

- 嵌套求值时若遇到 state=1，报“constant dependency cycle”并置 3；
- `evalConstByKey` 会临时设置 `selfType_`/`currentConstOwner_`，支持 `Self::N`；
- `evaluateAllConstants` 遍历所有 key，确保未被引用的常量也被检查；
- 数组长度/重复次数使用 `evalConstAsUsize`，要求类型必须是 `usize`。

Review 关注：

- `evalConstValue` 与 `checkIntLit` 有重复的字面量处理逻辑；规则变化时需要同步；
- `PathConst` 的 key 解析支持单段/两段，`Self::` 依赖 `currentConstOwner_`；
- 关联常量的 owner 设置是否在所有解析路径上正确恢复；
- `const_eval.cpp/hpp` 目前为空，建议后续把常量求值迁移到独立文件，降低
  `checker.cpp` 体积。

### 7.7 结构体布局 DFS

`checkLayouts` 对每个结构体新建 `visiting/done`：

- 检测直接/互相/数组内联环；
- 每个结构体单独报错，所以 A↔B 会报两次；
- Box/Vec/Ref 直接返回 true，符合“指针打断布局”；
- 空结构体/空数组：数组长度为 0 时递归元素仍会访问（`visit(t->elem)`），
  但元素类型若为结构体仍会参与布局检查；这是安全的。

Review 关注：

- 布局检查只覆盖 `StructDef`，不检查非法 `impl`；
- 互递归的重复诊断是否可接受；如需去重，可在 crate 级共享 `done`；
- 直接内联 `Self` 字段会被 `resolveType` 解析为自身，DFS 检测环。

### 7.8 `checkBlock` 的尾表达式与 Never

- 无 tail 且最后一条是无分号 ExprStmt → 作为块值；
- 有 tail → tail 是块值；
- 最后一条无分号但非最后 → 必须是 unit；
- `Never` 会传播 `diverged`，使整个块类型为 Never（无 tail 时）。

Review 关注：

- `checkStmt` 对 `Return`/`Break`/`Continue` 的处理在 `checkExprImpl` 中（它们是 ExprNode）；
- `checkBlock` 的 `diverged` 只记录 Never，不记录“所有路径都 return”的复杂情况；
  这与 Rx 的块类型规则一致，但 review 时要确认 never 测试覆盖；
- `loop` 的 body 必须是 unit/never，break 值通过 `LoopCtx` 收集。

### 7.9 错误恢复与诊断

- 大多数失败返回 `types_.unknown()`；
- `expectType` 在 mismatch 时返回 nullptr，但很多调用方忽略返回值；
- 只要 `diags_` 非空，最终拒绝；
- 这种设计能继续收集多个错误，但可能产生级联诊断；
- `Unknown` 在 `canCoerce`/`isCopy`/`isClone` 中通常放行，避免二次报错。

Review 关注：

- 新增检查时，错误路径必须至少产生一个诊断，不能“返回 Unknown 但不报错”；
- 不要让 Unknown 进入 `isMutablePlace` 的 false 分支导致误拒合法程序；
  `isMutablePlace` 对 Unknown 返回 true（放行）是刻意的；
- 诊断行列来自 AST Span，parser 的 Span 正确性依赖前端。

---

## 8. 测试覆盖与验证

### 8.1 当前验证命令

```sh
cd /home/lmc123456/rx-compiler
make -C compiler
make -C compiler selftest
make test FILTER=official:semantic
```

结果（2026-11-08）：

```text
self-test: 146 passed, 0 failed
official:semantic: 236 passed
```

### 8.2 覆盖结构

- 45 个 semantic 套件；
- 69 个 acc（必须接受）；
- 167 个 rej（必须拒绝）；
- 覆盖主题包括：
  - 基础类型/整数/移位/转换/布尔；
  - 名称/命名空间/保护名/入口；
  - 结构体/impl/方法/self；
  - Box/Vec/数组/索引；
  - 引用/强制/可变性/place；
  - clone/equality/derive；
  - 常量/数组长度/递归布局；
  - 综合程序（quicksort、Dijkstra、stack machine、owned tree 等）。

### 8.3 建议的 review 验证顺序

1. 全量 236：
   ```sh
   make test FILTER=official:semantic
   ```
2. 高风险子集：
   ```sh
   make test FILTER=official:semantic:references-and-mutability
   make test FILTER=official:semantic:vec-index-mutability
   make test FILTER=official:semantic:scalar-reference-operators
   make test FILTER=official:semantic:recursive-layout
   make test FILTER=official:semantic:copy-clone-and-equality
   ```
3. 手写/构造边界用例：
   - `&mut` 重借用；
   - `Vec<&mut T>` 索引写；
   - `Self`/关联常量；
   - 递归类型；
   - 常量循环依赖。

---

## 9. Code Review 检查清单

### 9.1 正确性

- [ ] 新增表达式/语句时，`checkExprImpl` 的 switch 是否有分支？
- [ ] 新增顶层 Item 时，`declareItem` 和 `collectItem` 是否都处理？
- [ ] 新增类型构造时，是否通过 `TypeTable` interning？
- [ ] `canCoerce/lub` 是否能覆盖新类型的引用/容器组合？
- [ ] 所有错误路径是否至少产生一个 `diags_`？
- [ ] 返回 `Unknown` 的路径是否可能被误当成合法类型？
- [ ] `break/continue/return` 是否在所有上下文正确限制？
- [ ] `Never` 是否正确传播？
- [ ] `main` 签名/入口规则是否保持？
- [ ] `derive` 依赖和递归谓词是否一致？

### 9.2 可变性

- [ ] 新增 place 形式是否加入 `isPlaceExpr`？
- [ ] 新增容器类型是否加入 `containerWritable`/`derefWritable`/`refUsable`？
- [ ] `&mut` 借用是否对 temporary 和 place 区分？
- [ ] `&mut -> &` 强制是否只作为读取处理？
- [ ] `Vec` 索引/Box 解引用链是否保持“共享外层阻断”？

### 9.3 可维护性

- [ ] `checker.cpp` 是否继续膨胀？考虑拆出：
  - `const_eval.cpp`（当前为空）；
  - `layout.cpp`；
  - `derive.cpp`；
  - `mutability.cpp`；
  - `type_resolution.cpp`；
- [ ] `checker.hpp` 是否有重复/未使用声明？
- [ ] `Symbol::fields/paramTypes/derives` 是否被过度复用？
- [ ] `exprTypes_` 是否需要 public/`SemanticModel` 接口供 codegen 使用？
- [ ] `checker.hpp` 中 `#include "types.hpp"` 是否重复？

### 9.4 测试

- [ ] 新增规则是否至少有一个 acc + 一个 rej？
- [ ] 是否覆盖 `Unknown` 错误恢复路径？
- [ ] 是否覆盖共享/可变引用/Box/Vec 的组合？
- [ ] 是否跑全量 semantic + selftest？

---

## 10. 已知扩展点与 M3 交接

Semantic 目前已经完成官方 semantic 验收，但 codegen（M3）还需要：

1. **公开表达式类型**：
   - `exprTypes_` 目前是 private；
   - 建议提供 `const SemaType* typeOf(const ast::ExprNode&) const`，
     或构建 `SemanticModel`；
2. **记录解析结果**：
   - 目前 IRGen 若要知道 `Call` 调的是哪个函数、`MethodCall` 是 Vec 还是用户方法、
     `FieldExpr` 的字段下标，需要重新查找；
   - 建议在检查时记录 `Resolution{kind, symbol, function, fieldIndex}`；
3. **函数签名导出**：
   - `Symbol` 已有 `paramTypes/type/self*`，但 `Symbol*` 只在 checker 生命周期内有效；
   - codegen 在 checker 存活期间使用即可，或复制签名；
4. **常量值导出**：
   - `consts_` 是 private，数组长度/关联常量需要读取；
5. **拆文件**：
   - 在 M3 前或 M3.1 时把 `const_eval` 真正落地，避免 IRGen 依赖巨大的 checker。

这些扩展点不改变当前语义规则，只是把“检查结果”变成“可查询模型”。

---

## 附录 A：关键函数索引

| 函数 | 位置（约） | 作用 |
| --- | --- | --- |
| `check` | checker.cpp:89 | 语义检查总流程 |
| `seedBuiltins` | 221 | 内建函数/类型 |
| `declareItem` | 235 | 顶层名字声明 |
| `collectItem` | 285 | 分发收集 |
| `collectFunction` | 305 | 函数签名/self/关联项 |
| `collectStruct` | 352 | 字段/derive |
| `collectConst` | 372 | 常量声明类型 |
| `collectImpl` | 378 | impl 目标/关联项 |
| `resolveType` | 407 | TypeRef → SemaType |
| `resolveTypePath` | 435 | 类型路径/Box/Vec/Self |
| `checkEntry` | 495 | main 规则 |
| `checkBlock` | 545 | 块/尾表达式/Never |
| `checkStmt` | 590 | let/expr 语句 |
| `checkBody` | 620 | 函数体上下文 |
| `checkExpr` | 667 | 记录 exprTypes_ |
| `checkExprImpl` | 673 | 表达式分派 |
| `checkIntLit` | 784 | 整数字面量 |
| `checkUnary` | 821 | 一元/引用/解引用 |
| `checkBinary` | 903 | 二元运算/比较 |
| `checkAssign` | 1011 | 赋值/复合赋值 |
| `checkCast` | 1063 | cast |
| `checkCall` | 1085 | 函数/关联/Box/Vec 内建 |
| `checkMethodCall` | 1318 | 方法查找/接收者 |
| `checkStructExpr` | 1466 | 结构体初始化 |
| `checkArrayLit` | 1501 | 数组字面量 |
| `checkArrayRepeat` | 1529 | 数组重复 |
| `checkField` | 1557 | 字段访问 |
| `checkIndex` | 1576 | 索引 |
| `checkCondition` | 1592 | 条件/循环栈隔离 |
| `checkIf` | 1601 | if 表达式 |
| `checkLoop` | 1625 | loop/break 类型 |
| `checkWhile` | 1650 | while |
| `findValue` | 1664 | 值解析 |
| `findStructSymbol` | 1705 | 结构体解析 |
| `recordConst` | 1723 | 常量登记 |
| `evalConstValue` | 1733 | 常量表达式求值 |
| `evalConstByKey` | 1810 | 常量状态机 |
| `evaluateAllConstants` | 1890 | 批量常量求值 |
| `evalConstAsUsize` | 1900 | 数组长度/重复次数 |
| `isCopy/isClone/isPartialEq/isEq` | 1913–2084 | derive 谓词 |
| `isPlaceExpr` | 1949 | place 判定 |
| `isMutablePlace` | 1961 | 可写 place |
| `receiverMutable` | 2085 | 方法接收者可写性 |
| `placeWritable` | 2102 | place 可写性 |
| `containerWritable` | 2130 | 容器可写性 |
| `derefWritable` | 2151 | 解引用可写性 |
| `refUsable` | 2166 | 引用能否提供可变访问 |
| `checkMutableRefUse` | 2251 | `&mut` 重借用检查 |
| `checkLayouts` | 2274 | 递归布局检查 |
| `checkDerives` | 2328 | derive 校验 |

> 行号会随代码改动变化；review 时以函数名为主。

## 附录 B：一句话记忆

```text
Semantic =
  声明名字（declare）
  + 收集签名/字段/关联项（collect）
  + 全局性质（derive/layout/const/main）
  + 递归检查表达式（type/control/place）
  + 汇总诊断（diags）
```
