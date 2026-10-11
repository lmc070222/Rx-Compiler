# asttype.md — Rx 编译器 AST 节点类型总表

> 依据：`compiler/src/rx/ast.hpp`（C++ 实现）、`grammar/Parser.g4`（文法）与
> [Rx 语言规范](https://acmclasscourse-2025.github.io/rx-compiler-specification/)。
>
> 命名约定：
> - 所有节点继承基类 `Node`（含 `NodeKind kind` 判别枚举 + `Span span` 源码位置）；
>   子节点一律用 `std::unique_ptr` 持有（树所有权随根节点走）。
> - 每个节点表格中标注了对应的 g4 文法规则（解析树上下文）与语义含义。
> - 「可丢弃」= 规范允许解析后丢弃、后续阶段（语义检查/IR 生成）不使用的语法。

---

## 0. 基础设施（非节点，但贯穿全部节点）

| 类型 | 含义（注释） |
| --- | --- |
| `Span` | 源码位置：`startLine/startCol/endLine/endCol`（1 基行列）。每个节点都带，用于报错定位。 |
| `NodeKind` | 节点类型判别枚举（约 50 个取值，每个具体节点结构体一个），遍历时 switch 分发。 |
| `Node` | 所有 AST 节点的公共基类：`NodeKind kind; Span span;` + 虚析构（支持 `unique_ptr` 多态删除）。 |
| `UnOp` | 一元运算符：`NEG(-) NOT(!) DEREF(*) REF(&) REF_MUT(&mut) REF2(&&) REF2_MUT(&&mut)`。 |
| `BinOp` | 二元/比较运算符（见 §8 表）：`OROR ANDAND EQ NE LT LE GT GE SHR SHREQ BITOR BITXOR BITAND SHL ADD SUB MUL DIV REM`。 |
| `AssignOp` | 赋值运算符（见 §8 表）：`ASSIGN ADD SUB MUL DIV REM BITAND BITOR BITXOR SHL SHR`。 |

---

## 1. 项（Item，crate 的直接子节点）

对应 g4 规则 `item: useDeclaration | functionDefinition | structDefinition | constantItem | inherentImpl`。

| 节点 | 字段（注释） | g4 规则 | 含义与示例 |
| --- | --- | --- | --- |
| `Crate` | `items: vector<unique_ptr<ItemNode>>` | `crate` | 整个编译单元（根节点）。示例：整个 `.rx` 文件。 |
| `UseDecl` | `tree: unique_ptr<UseTree>` | `useDeclaration` | `use` 声明。**可丢弃**：解析后语义阶段直接忽略（规范：不解析导入）。示例：`use rx::core::*;` |
| `UseTree` | `path: vector<string>`（前缀段，原样文本）；`glob: bool`（是否 `*`）；`group: vector<unique_ptr<UseTree>>`（花括号分组子树）；`alias: optional<string>`（`as` 别名，`_` 记作 `"_"`） | `useTree` | use 树。三种互斥形态：通配 `a::*`、分组 `a::{b, c}`、普通路径（可带别名 `a::b as c`）。**可丢弃**。 |
| `Function` | `name: string`；`params: vector<unique_ptr<ParamNode>>`；`returnType: unique_ptr<TypeRefNode>`（可空=省略返回类型，默认 `()`）；`body: unique_ptr<Block>` | `functionDefinition` | 函数定义。泛型参数（仅生命周期）与 `where` 子句**解析后丢弃**。示例：`fn add(a: i32, b: i32) -> i32 { a + b }` |
| `ValueParam` | `binding: Binding`；`type: unique_ptr<TypeRefNode>` | `functionParam` | 普通值参数。示例：`a: i32`、`mut x: Vec<i32>` |
| `SelfParam` | `reference: bool`（是否有 `&`）；`mut_: bool` | `selfParam` | 方法接收者。示例：`self` / `mut self` / `&self` / `&mut self`（生命周期标注丢弃）。 |
| `StructDef` | `derives: vector<string>`（derive 名，`Copy/Clone/PartialEq/Eq`）；`name: string`；`fields: vector<unique_ptr<FieldNode>>` | `structDefinition` | 结构体定义（带名域）。示例：`#[derive(Clone, Copy)] struct S { x: i32 }` |
| `FieldNode` | `name: string`；`type: unique_ptr<TypeRefNode>` | `structField` | 结构体字段声明。示例：`x: i32` |
| `ConstItem` | `name: string`；`type: unique_ptr<TypeRefNode>`；`value: unique_ptr<ConstValueNode>` | `constantItem` | 常量项。示例：`const N: usize = 4;` |
| `ImplBlock` | `type: unique_ptr<TypeRefNode>`（impl 目标类型）；`items: vector<unique_ptr<ImplItemNode>>` | `inherentImpl` | 固有 impl 块。示例：`impl S { fn new() -> Self { ... } }` |
| `ImplConst` | `constant: unique_ptr<ConstItem>` | `associatedItem` 之 constantItem | impl 内的关联常量。示例：`impl S { const N: i32 = 1; }` |
| `ImplFunction` | `function: unique_ptr<Function>` | `associatedItem` 之 functionDefinition | impl 内的关联函数（方法，可有 self 参数）。示例：`impl S { fn get(&self) -> i32 { ... } }` |

---

## 2. 类型引用（TypeRef）

对应 g4 规则 `typeRef: LPAREN typeRef RPAREN | LPAREN RPAREN | typePath | referenceType | arrayType`。

| 节点 | 字段（注释） | g4 规则 | 含义与示例 |
| --- | --- | --- | --- |
| `TypeRefNode` | （抽象基类） | `typeRef` | 所有类型引用的基类。 |
| `UnitType` | 无 | `LPAREN RPAREN` | 单元类型。示例：`()` |
| `ParenType` | `inner: unique_ptr<TypeRefNode>` | `LPAREN typeRef RPAREN` | 括号类型。示例：`(i32)` |
| `PathType` | `path: TypePath` | `typePath` | 路径类型（含泛型实参）。示例：`i32`、`Vec<i32>`、`Self`、`Vec::<Box<i32>>` |
| `RefType` | `depth: int`（1 或 2 层 `&`）；`mut_: bool`；`inner: unique_ptr<TypeRefNode>` | `referenceType` | 引用类型；生命周期标注**丢弃**。示例：`&i32`、`&mut Box<i32>`、`&&i32`（一个 `&&` token = 两层） |
| `ArrayType` | `elem: unique_ptr<TypeRefNode>`；`len: unique_ptr<ConstValueNode>` | `arrayType` | 定长数组类型。示例：`[i32; 4]` |

路径辅助节点（既在类型中、也在表达式路径中复用）：

| 节点 | 字段（注释） | g4 规则 | 含义与示例 |
| --- | --- | --- | --- |
| `TypePath` | `segments: vector<TypePathSegment>` | `typePath` / `pathInExpression` | 由 `::` 连接的路径。示例：`a::b::C`、`Vec::<i32>::new` |
| `TypePathSegment` | `ident: string`；`args: vector<unique_ptr<GenericArgNode>>`（可为空） | `typePathSegment` / `pathExprSegment` | 路径的一段，可带泛型实参（类型中 `<i32>`，表达式中 turbofish `::<i32>`）。示例：`Vec<i32>`、`new` |
| `LifetimeArg` | `name: string` | `genericArg` 之 lifetime | 生命周期实参。**可丢弃**。示例：`View<'_>` 中的 `'_` |
| `TypeArg` | `type: unique_ptr<TypeRefNode>` | `genericArg` 之 typeRef | 类型实参。示例：`Vec<i32>` 中的 `i32` |

---

## 3. 常量值（ConstValue，受限常量上下文求值）

对应 g4 规则 `constValue` / `magnitude`。只出现在：数组长度、常量初始化、`[elem; N]` 重复次数等。

| 节点 | 字段（注释） | 含义与示例 |
| --- | --- | --- |
| `ConstValueNode` | （抽象基类） | 常量值基类。 |
| `IntConst` | `literal: string`（**原文保留**：进制前缀、`_` 分隔、后缀 `i32/u32/isize/usize`） | 整数字面量。示例：`0xff_ffu32`、`0b1010`、`123`（值解析留待语义阶段） |
| `BoolConst` | `value: bool` | 布尔常量。示例：`true` / `false` |
| `PathConst` | `path: TypePath` | 命名另一常量的路径。示例：`COUNT`、`A::B` |
| `NegConst` | `magnitude: unique_ptr<ConstValueNode>` | 取负。注意 `-2147483648i32` 解析为「对幅值取负」，幅值可超过 i32。示例：`-(2147483648isize)` |
| `ParenConst` | `inner: unique_ptr<ConstValueNode>` | 括号常量。示例：`(1)`、`((true))` |

---

## 4. 语句（Stmt，块体成员）

对应 g4 规则 `statement: SEMI | letStatement | expressionWithBlock SEMI? | statementExpression SEMI`。

| 节点 | 字段（注释） | 含义与示例 |
| --- | --- | --- |
| `StmtNode` | （抽象基类） | 语句基类。 |
| `EmptyStmt` | 无 | 空语句。示例：`;` |
| `LetStmt` | `binding: Binding`（模式，仅 `mut? ident`）；`type: unique_ptr<TypeRefNode>`（可空=类型推断）；`init: unique_ptr<ExprNode>` | 变量声明。示例：`let mut v = Vec::<i32>::new();`、`let x: i32 = 1;` |
| `ExprStmt` | `expr: unique_ptr<ExprNode>` | 表达式语句（含带/不带分号的表达式，如块、if、调用）。示例：`println_i32(x);`、`{ f() }` |

辅助：

| 节点 | 字段（注释） | 含义与示例 |
| --- | --- | --- |
| `Binding` | `mut_: bool`；`name: string` | 绑定模式（let/参数共用）。示例：`mut x`、`x` |

---

## 5. 表达式（Expr）

### 5.1 字面量与基本值

| 节点 | 字段（注释） | g4 规则 | 含义与示例 |
| --- | --- | --- | --- |
| `ExprNode` | （抽象基类） | `expression` | 表达式基类（Block 也是表达式）。 |
| `IntLit` | `literal: string`（原文保留） | `literalExpression` 之 INTEGER_LITERAL | 整数字面量。示例：`42`、`0x10u32` |
| `BoolLit` | `value: bool` | `literalExpression` 之 TRUE/FALSE | 布尔字面量。示例：`true` |
| `Path` | `path: TypePath` | `pathInExpression` | 表达式路径（变量/函数/关联项引用，可含 turbofish 段）。示例：`x`、`Vec::<i32>::new` |
| `Unit` | 无 | `LPAREN RPAREN` | 单元值。示例：`()` |

### 5.2 复合构造

| 节点 | 字段（注释） | 含义与示例 |
| --- | --- | --- |
| `StructExpr` | `path: TypePath`（被构造的结构体名）；`fields: vector<unique_ptr<StructFieldInit>>` | 结构体构造表达式。示例：`S { x: 1, y: 2 }`、`Self { value }` |
| `StructFieldInit` | `name: string`；`value: unique_ptr<ExprNode>` | 构造时的字段初始化。示例：`x: 1` |
| `ArrayLit` | `elems: vector<unique_ptr<ExprNode>>`（可为空） | 数组字面量。示例：`[1, 2, 3]`、`[]` |
| `ArrayRepeat` | `elem: unique_ptr<ExprNode>`；`count: unique_ptr<ConstValueNode>` | 重复数组。示例：`[0; 4]` |

### 5.3 运算符与赋值

| 节点 | 字段（注释） | 含义与示例 |
| --- | --- | --- |
| `Unary` | `op: UnOp`；`operand: unique_ptr<ExprNode>` | 一元运算。示例：`-x`、`!flag`、`*p`、`&mut values[0]` |
| `Binary` | `op: BinOp`；`lhs/rhs: unique_ptr<ExprNode>` | 二元运算与比较（左结合，由 builder 折叠成树；优先级已在解析期消解）。示例：`a + b * c` → `+(a, *(b, c))` |
| `Assign` | `op: AssignOp`；`lhs/rhs: unique_ptr<ExprNode>` | 赋值/复合赋值（右结合）。示例：`x = 1`、`v[i] += 2` |
| `Cast` | `expr: unique_ptr<ExprNode>`；`type: unique_ptr<TypeRefNode>` | 类型转换。示例：`b as i32` |

### 5.4 调用、成员访问与索引（后缀链）

| 节点 | 字段（注释） | 含义与示例 |
| --- | --- | --- |
| `Call` | `callee: unique_ptr<ExprNode>`；`args: vector<unique_ptr<ExprNode>>` | 函数调用。示例：`mark(1)`、`S::new()` |
| `MethodCall` | `receiver: unique_ptr<ExprNode>`；`name: string`；`turbofish: vector<unique_ptr<GenericArgNode>>`（可空）；`args: vector<unique_ptr<ExprNode>>` | 方法调用（`.`）。示例：`v.push(1)`、`x.f::<i32>()` |
| `FieldExpr` | `receiver: unique_ptr<ExprNode>`；`name: string` | 字段访问。示例：`s.x` |
| `Index` | `receiver: unique_ptr<ExprNode>`；`index: unique_ptr<ExprNode>` | 下标访问。示例：`a[0]`、`v[i]` |

### 5.5 控制流

| 节点 | 字段（注释） | 含义与示例 |
| --- | --- | --- |
| `If` | `cond: unique_ptr<ExprNode>`；`then_: unique_ptr<Block>`；`else_: unique_ptr<ExprNode>`（可空；为 Block 或嵌套 If） | 条件分支（表达式）。示例：`if flag { a } else { b }`、`else if` 链 → 嵌套 If |
| `Loop` | `body: unique_ptr<Block>` | 无限循环。示例：`loop { break 3; }` |
| `While` | `cond: unique_ptr<ExprNode>`；`body: unique_ptr<Block>` | 条件循环。示例：`while i < n { ... }` |
| `Break` | `value: unique_ptr<ExprNode>`（可空） | 跳出循环，可带值。示例：`break;`、`break 3;` |
| `Continue` | 无 | 继续下一轮循环。示例：`continue;` |
| `Return` | `value: unique_ptr<ExprNode>`（可空） | 函数返回。示例：`return;`、`return x;` |
| `Block` | `stmts: vector<unique_ptr<StmtNode>>`；`tail: unique_ptr<ExprNode>`（可空=无尾表达式，值为 `()`） | 块表达式（自身是表达式）。示例：`{ let x = 1; x + 1 }`、函数体 |

---

## 6. 模式（Binding）

| 节点 | 字段（注释） | 含义 |
| --- | --- | --- |
| `Binding` | `mut_: bool`；`name: string` | 唯一支持的绑定模式：`ident` 或 `mut ident`（Rx 无解构/模式匹配）。用于 let 与参数。 |

---

## 7. 解析后完全丢弃的语法（不生成 AST 节点）

以下 g4 规则**必须被解析**（语法错误仍拒绝），但按规范不进入 AST：

| g4 规则 | 说明 |
| --- | --- |
| `genericParams` / `lifetimeParam` / `lifetime` | 函数/结构体/impl 上的泛型参数——Rx 仅含生命周期参数，全部丢弃。 |
| `lifetimeBounds` / `typeParamBounds` | `'a: 'b + 'c` 形式的生命周期界，丢弃。 |
| `whereClause` / `whereClauseItem` | `where` 子句（生命周期界或类型的生命周期界），丢弃。 |
| 各处的生命周期标注 | `referenceType`/`selfParam`/`LifetimeArg` 中除 `&`/`&mut` 之外的 `'a` 标注，丢弃（引用深度与 mut 保留）。 |
| `use` 声明 | 保留最小表示 `UseDecl`/`UseTree`（便于调试打印），语义阶段直接忽略。 |

---

## 8. 运算符枚举全表

### `BinOp`（二元与比较）

| 枚举值 | 符号 | 来源（含组合标点拆解） | 优先级层 |
| --- | --- | --- | --- |
| `OROR` | `\|\|` | `OROR` | 逻辑或 |
| `ANDAND` | `&&` | `ANDAND` | 逻辑与 |
| `EQ` | `==` | `EQEQ` | 比较 |
| `NE` | `!=` | `NE` | 比较 |
| `LT` | `<` | `LT` | 比较 |
| `LE` | `<=` | `LE` | 比较 |
| `GT` | `>` | `genericClose` 之 `GT` | 比较 |
| `GE` | `>=` | `GT GE_EQ`（`>` `=` 两个 token 还原） | 比较 |
| `SHR` | `>>` | `shiftRight`（`GT GT_SECOND`）；`genericClose` 之 `GT_SECOND`（不可达） | 移位 |
| `SHREQ` | `>>=` | `GT_SECOND SHR_EQ` 出现在比较层（语法保留，实际不可达） | 比较 |
| `BITOR` | `\|` | `PIPE` | 位或 |
| `BITXOR` | `^` | `CARET` | 位异或 |
| `BITAND` | `&` | `AMP` | 位与 |
| `SHL` | `<<` | `SHL` | 移位 |
| `ADD` | `+` | `PLUS` | 加减 |
| `SUB` | `-` | `MINUS` | 加减 |
| `MUL` | `*` | `STAR` | 乘除模 |
| `DIV` | `/` | `SLASH` | 乘除模 |
| `REM` | `%` | `PERCENT` | 乘除模 |

优先级（低→高）：赋值 → `\|\|` → `&&` → 比较 → `\|` → `^` → `&` → 移位 → 加减 → 乘除模 → cast → 一元 → 后缀 → 基本。

### `AssignOp`（赋值）

| 枚举值 | 符号 | 来源 |
| --- | --- | --- |
| `ASSIGN` | `=` | `ASSIGN`；或 `equalsSign` 的 `GE_EQ`/`SHR_EQ`（紧跟泛型闭合 `>` 后的 `=` 片段） |
| `ADD` | `+=` | `PLUS_ASSIGN` |
| `SUB` | `-=` | `MINUS_ASSIGN` |
| `MUL` | `*=` | `STAR_ASSIGN` |
| `DIV` | `/=` | `SLASH_ASSIGN` |
| `REM` | `%=` | `PERCENT_ASSIGN` |
| `BITAND` | `&=` | `AMP_ASSIGN` |
| `BITOR` | `\|=` | `PIPE_ASSIGN` |
| `BITXOR` | `^=` | `CARET_ASSIGN` |
| `SHL` | `<<=` | `SHL_ASSIGN` |
| `SHR` | `>>=` | `GT GT_SECOND SHR_EQ`（三个 token 还原） |

### `UnOp`（一元）

| 枚举值 | 符号 | 来源 |
| --- | --- | --- |
| `NEG` | `-` | `MINUS` |
| `NOT` | `!` | `NOT` |
| `DEREF` | `*` | `STAR` |
| `REF` | `&` | `AMP` |
| `REF_MUT` | `&mut` | `AMP MUT` |
| `REF2` | `&&` | `ANDAND`（一个 token = 两层引用） |
| `REF2_MUT` | `&&mut` | `ANDAND MUT` |

---

## 9. 节点统计

- 全部 `NodeKind` 取值：**53 个**（见 `ast.hpp` 的 `NodeKind` 枚举），与具名节点结构体一一对应：
  项 12 + 类型 9 + 常量 5 + 语句/模式 4 + 表达式 23 = 53。
- 抽象基类（仅作类型分组，无对应 NodeKind）：`ItemNode`、`ParamNode`、`ImplItemNode`、
  `TypeRefNode`、`GenericArgNode`、`ConstValueNode`、`StmtNode`、`ExprNode`。
