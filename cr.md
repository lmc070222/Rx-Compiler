# Rx 编译器 CR 备考手册（M1：词法 + 语法 + AST）

> 本文件是 Code Review 备考资料，不是交付物的一部分；所有结论都对照当前工作区代码
> （`compiler/src/rx/*`、`compiler/Makefile`、`compiler/scripts/*`、`config.mk`）逐个核实过。
> 用法：先读第 0、1 章建立全局观 → 过第 2 章（原清单答案）→ 用第 3、4 章深挖原理与实现 →
> 最后用第 5、6 章自测（现场挑刺/AI 鉴定题）。凡是标「实测」的结论都在这台机器上跑过命令验证。

## 重要结论速览（先记这两个，评审大概率会问）

1. **分号信息丢失（语义阶段的坑）**：`fn a() -> i32 { if true {1} else {2} }` 与加 `;` 的版本
   构建出的 AST 完全相同（都是 `stmts=[ExprStmt(If)]`、`tail=null`）。规范要求块末尾
   不带分号的块状表达式是尾表达式、带分号是语句；官方用例
   `semantic/never-and-tail/acc-both-parser-representations-of-tails-and-return-as-never.rx`
   专门考这个。修法见第 8 章。
2. **`--dump-ast` 生命周期实参双引号**：实测 `Vec<'_>` 打印成 `Vec<''_>`。
   原因：`builder.cpp` 存的名字自带 `'`，`dumper.cpp:82` 又拼了一个 `'`。

---

## 第 0 章 一页代码地图

### 文件职责

| 文件 | 职责 | 关键位置 |
| --- | --- | --- |
| `compiler/src/rx/ast.hpp` | AST 数据模型：`Span`、`NodeKind`、运算符枚举、53 个节点结构体 | `Span` 7-12；`NodeKind` 13-23；`Node` 34-40 |
| `compiler/src/rx/builder.hpp/.cpp` | `AstBuilder`：解析树 → AST（继承 `RxParserBaseVisitor`） | `anyPtr` 195-204；`fold*` 30-76；各 `visit*` |
| `compiler/src/rx/frontend.hpp/.cpp` | `ErrorListener` + `parseSource`（词法→语法→非法 token 扫描→AST） | `parseSource` 9-51 |
| `compiler/src/rx/dumper.hpp/.cpp` | `--dump-ast` 缩进打印 | `visit` 117-368 |
| `compiler/src/main.cpp` | CLI：`--stage`、`--dump-ast`、`-o`；退出码 | 25-75 |
| `compiler/gen/rx/frontend/*` | ANTLR 生成的 C++ Lexer/Parser/Visitor（入库） | — |
| `compiler/vendor/antlr4-runtime/` | ANTLR 4.13.2 C++ 运行时源码（BSD-3，入库） | `tree/ParseTree.h` 89-107 |
| `compiler/scripts/gen-parser.sh` | 改 g4 后重新生成解析器（需要 java） | sed 改名 25-31 |
| `compiler/scripts/selftest.sh` | 146 用例自测（77 reject + 69 accept） | — |
| `grammar/*.g4` | 官方文法（不改动） | — |
| `config.mk` | BUILD / SEMANTIC / CODEGEN / RUN 四个命令 | — |

### 数据流（背下来）

```
source(.rx)
  → antlr4::ANTLRInputStream（UTF-8 解码为内部 UTF-32）
  → RxLexer（词法，含 3 个 mode；非法 token 留在默认 channel）
  → CommonTokenStream（惰性缓冲）
  → RxParser::crate()（ALL(*) 预测，构解析树；解析树挂在 Parser 的 ParseTreeTracker 上）
  → ErrorListener 收集语法错误
  → 扫描 tokens 找 INVALID_*/ERROR_CHAR/UNTERMINATED_BLOCK_COMMENT
  → 若无错误：AstBuilder(visitor) 走解析树，std::any 里传 Node* 裸指针，父子 unique_ptr 接管
  → ast::Crate（unique_ptr 根）
  → AstDumper（--dump-ast）/ main 退出码 0/1
```

### 所有权图

```
Parser 对象 ──拥有──> ParseTreeTracker ──拥有──> 所有 ParseTree 节点（含 token 引用）
（parseSource 返回时 Parser 析构 → _tracker.reset() → 解析树全部释放，Parser.cpp:100-103）

unique_ptr<Crate>
  └── vector<unique_ptr<ItemNode>> items
        └── …（每个子节点都是 unique_ptr；TypePath/Binding 是值语义成员）
任何 std::any 里出现的 Node*：生命周期只到「调用方 anyPtr 取走为止」，取走即由 unique_ptr 接管。
```

---

## 第 1 章 原理速讲（理解代码前必须懂）

### P1 ANTLR 五件套

CharStream → Lexer（产 Token）→ TokenStream（缓冲）→ Parser（产 ParseTree）→ Visitor/Listener（遍历）。
C++ target 里 visitor 的返回类型固定是 `std::any`，这是后面「裸指针通道」设计的根源。

### P2 词法：maximal munch、channel、mode

- **最左最长匹配 + 规则顺序打破平局**：输入 `12i64` 时 `INTEGER_LITERAL` 匹配 `12` 而
  `INVALID_NUMBER` 匹配整个 `12i64`，后者更长所以胜出 → 整个 token 非法 → 拒绝。
  `0xffu32` 两者等长（8 字符），`INTEGER_LITERAL` 声明在前 → 合法。
- **channel(HIDDEN)**：空白/注释不进默认 channel，Parser 看不到；但 `CommonTokenStream::getTokens()`
  仍会返回它们，所以 frontend 扫描时能检查（对着类型白名单过滤）。
- **lexer mode**：`GT: '>' -> mode(AFTER_GT)`——单独的 `>` 无法在一次 match 里知道后面是不是
  `>`,`=`,`>>`，所以先输出 `GT`，进入 AFTER_GT 看下一个字符：
  - 下一个是 `>` → `GT_SECOND`（进 AFTER_SECOND_GT）；
  - 下一个是 `=` → `GE_EQ`；
  - 其他一切字符由 `AG_*` 别名按原类型输出并回 DEFAULT_MODE。
  因此：`>=` = tokens `GT GE_EQ`；`>` = `GT`；`>>` = `GT GT_SECOND`；`>>=` = `GT GT_SECOND SHR_EQ`。
  **注意空格会打断**：`a >= b` 是 `GT GE_EQ`，`a > = b` 是 `GT` + `ASSIGN`（词法模式只吞紧邻字符）。

### P3 语法：分层规则编码优先级与结合性

- 优先级 = 从低到高每层一个规则（assignment→||→&&→比较→|→^→&→移位→加减→乘除模→cast→一元→后缀→primary）。
- **左结合** = 循环 `e (OP e)*`（builder 用 `fold*` 折叠成左倾二叉树）；
  **右结合** = 右递归 `lhs (OP rhs)?` 且 rhs 是整条 expression（赋值如此，builder 只需建一个节点，递归由文法完成，不需要 fold）。
- **比较不可结合**：文法至多一个比较符（`e (cmp e)?`），`a == b == c` 是语法错误（实测拒绝）。
- `closed*` / `condition*` / `statement*` 三族规则是官方为 `>`、`<`、裸块歧义做的上下文消歧变体：
  结构相同、只是收尾方式不同；builder 把它们全部折叠成同一套规范节点。
- 为什么条件表达式禁裸结构体：`if x {}` 里的 `{}` 必须是 then 块，所以条件里
  `conditionPrimary → pathInExpression`（不带 `{...}`），要写结构体得加括号（实测
  `if S { x: 1 } {}` 语法错误，`if (S { x: 1 }).x > 0 {}` 合法）。

### P4 解析树的 children 布局（fold 的依据）

ANTLR 的 `ctx->children` 按源码顺序放「每个被匹配的终结符和规则引用」。所以：

- `logicalOrExpression: logicalAndExpression (OROR logicalAndExpression)*`
  → children = `[e0, OROR, e1, OROR, e2, …]` → `fold` 用 `acc=kids[0]; for (i=2; i<n; i+=2)`。
- `shiftExpression: (… SHL | … shiftRight)* additiveExpression`
  → children = `[e0, op1, e1, op2, e2, …, 末尾additive]`（第一个 op 在 index 1）
  → `foldShift` 用 `i=1; i+1<n; i+=2`。
- `castExpression: unaryExpression (AS typeRef)*` → `[e, AS, t, AS, t…]` → `foldCast` i=2。

### P5 两棵树：解析树 vs AST

解析树完整保留文法形状（closed/condition/statement 变体、被丢弃的生命周期/where/use 细节）；
AST 是**规范化**后的语义载体：合并三族、丢生命周期与 where、只留语义。后续语义/IR 阶段只依赖 AST，
文法改动的影响被限制在 builder；`--dump-ast` 读的也是 AST。

### P6 Visitor 与 std::any 协议（含大坑）

- 生成的 `RxParserBaseVisitor::visitX` 默认实现是 `return visitChildren(ctx);`；
  `visitChildren` 的 `aggregateResult` 默认**返回最后一个孩子的 any**（运行时
  `AbstractParseTreeVisitor.h:35-45, 95-97`）。所以「忘写某个 visit」不一定返回空 any，
  可能把最后一个孩子的 `Node*` 原样传上去，被上层 anyPtr 收走 → 类型不符则 bad_cast，
  类型恰好相符则**静默错树**。这是本项目所有访问都必须显式 override 的原因。
- `std::any` 要求可拷贝，装不了 `unique_ptr` → builder 用「`Node*` 裸指针 + 立即接管」：
  `makeAny`（new 后 static_cast 到 Node* 装箱）、`anyOfPtr`（release 后装箱）、
  `anyPtr`（any_cast 取出 → dynamic_cast 到具体类型 → 包 unique_ptr；不匹配则 delete + throw）。

### P7 错误恢复：为什么解析器报错后还能继续

`DefaultErrorStrategy` 会做单 token 插入/删除等恢复动作（`reportMatch`），所以 `parser.crate()`
通常能跑完并返回一棵（部分恢复的）树，错误只记录在 listener。**是否拒绝不能看「解析是否完成」，
只能看 listener 是否有错误**（`frontend.cpp:41`）。

### P8 为什么还要单独扫非法 token

`INVALID_LIFETIME / INVALID_CHARACTER_LITERAL / INVALID_NUMBER / ERROR_CHAR /
UNTERMINATED_BLOCK_COMMENT` 是 lexer 规则，**故意留在默认 channel**（Lexer.g4:46-47 注释）：
它们语义上是词法错误（比如 `'break`、`12i64`、未闭合块注释），解析器未必报错、
而且「非法数字/非法字符」这类错误不该被任何语法恢复吞掉。所以解析完再全量扫描 token 类型。
时序证据：`BufferedTokenStream::getTokens()` 只返回**已缓冲**的 token（BufferedTokenStream.cpp:199-204），
解析跑完后（`crate: item* EOF` 消费到 EOF）缓冲才完整；若在 parse 之前扫描会漏 token
（除非显式 `tokens.fill()`）。

### P9 内存模型

- 解析树：`Parser::_tracker`（`ParseTreeTracker`）持有，`Parser::~Parser()` 里 `_tracker.reset()`
  统一 delete（Parser.cpp:100-103）。**AST 不得引用解析树里的任何对象**；本项目 AST 只存
  string（拷贝）和 int span，天然安全。
- AST：`Crate` 为根，子节点 `unique_ptr`；跨层所有权转移点就是 `anyPtr`（任何路径都必须被取走一次）。
- `Node` 有虚析构 → `unique_ptr<Node>` 删除派生对象时能完整析构（整树释放）。

### P10 语句边界与尾表达式（结合 0.1）

- `blockExpression: LBRACE statement* statementExpression? RBRACE`：
  分号结尾/块状表达式都是 statement；**不带分号的尾表达式单独走 `statementExpression`**。
- `statementExpression` 族故意不能以裸块开头（`statementPostfixExpression` 第二备选是
  `expressionWithBlock dotSuffix postfixSuffix*`，必须跟点），保证 `{ {1} }`、`if` 这类在语句位置被
  当成语句而不是尾表达式——**语义上**再由「块末尾无分号的块状表达式 = 尾表达式」的规则兜底
  （规范 statements.html 明文），这就要求 AST 记住分号位；当前没记 → 0.1。

### P11 组合标点还原表（builder 对应代码）

| 源 | tokens | 还原 | builder |
| --- | --- | --- | --- |
| `>` | GT | 比较 GT / 泛型闭合 | `compOp` genericClose 分支（builder.cpp:146） |
| `>=` | GT GE_EQ | 比较 GE | `compOp` GE_EQ（:140-142） |
| `>>` | GT GT_SECOND | 移位 SHR（`shiftRight` 规则） | `foldShift`（:43-44） |
| `>>=` | GT GT_SECOND SHR_EQ | 复合赋值 SHR | `assignOp` 兜底（:118） |
| `=` 紧跟泛型闭合 | GE_EQ 或 SHR_EQ 单 token | 赋值 ASSIGN（`equalsSign`） | `assignOp` equalsSign（:88-90） |

### P12 构建链

`gen-parser.sh`：sed 把文法改名为 `RxLexer`/`RxParser`、`tokenVocab=RxLexer` → 先生成 Lexer、
再 `-lib` 同目录生成 Parser（Parser 需要 lexer 的 .tokens）→ `-visitor -no-listener`。
生成物入库，`make` 不需要 Java；只有改 g4 才需要跑脚本。改名原因：避免与运行时基类
`antlr4::Lexer/Parser` 混淆（Java target 时代更严重：同名会导致循环继承编译错误）。

---

## 第 2 章 原清单问题与答案（Q1–Q86）

### A. 总体架构与流程

**Q1 讲完整前端流水线。**
`parseSource`（frontend.cpp:9-51）：读入 `std::string` → ANTLRInputStream（内部 UTF-32）→
RxLexer + ErrorListener（先 remove 默认 listener）→ CommonTokenStream → RxParser + ErrorListener →
`parser.crate()`（解析树挂在 parser 的 tracker 上）→ 扫描非法 token → 无错才用 AstBuilder 建
`Crate`（unique_ptr）→ 返回 `ParseResult{ok, crate, errors}`。

**Q2 为什么要解析树 + AST 两棵树？**
解析树忠实反映文法（含 closed/condition/statement 变体和已丢弃语法），AST 规范化、去掉
非语义信息、让后续阶段与文法解耦；顺带减内存。官方手册的 ASTBuilder 思路就是这样。

**Q3 `--stage` 各档行为？**
`parse`/`semantic` 现在等价：解析成 AST 后按 ok 返回 0/1（main.cpp:66-68）；`codegen` 未实现返回 2
（main.cpp:69-72）；未知 stage 也先解析再返回 2（main.cpp:73-74）。注意 codegen 返回 2 与
测试契约（只接受 0/1）冲突（见第 8 章）。

**Q4 退出码契约？**
0 = 接受，1 = 拒绝，2 = 用法/内部错误。test.py 要求退出码恰好等于期望值，其他（panic、信号、
缺工具）都算失败（scripts/test.py:299-302）。

**Q5 为什么 C++17 + ANTLR C++ runtime？**
官方手册推荐 ANTLR 路线；C++ 无 JVM 启动开销（实测官方 semantic 全量从 Java 版 49.5s 降到 7.8s）；
WSL 自带 g++13；runtime 源码入库后构建零外部依赖（PLAN.md §2）。

**Q6 main 参数解析细节。**
手写循环（main.cpp:30-43）：`--stage` 检查 i+1；`--dump-ast` 置位；`-o` 直接 `i++` 跳过（未使用、
不检查是否越界）；其余当源文件路径（多个则最后一个生效）；无源文件打印 usage 返回 2。

### B. AST 数据模型

**Q7 为什么 Node + NodeKind + static_cast 分发，而不是 variant/虚函数？**
- variant：AST 强递归，需要 recursive_wrapper 之类包装，代码繁琐；
- 虚函数 accept/visitor 双重分发：也可以，但每加一个「操作」要给所有节点加方法/或建 visitor 基类；
- 本项目：switch(kind) + static_cast 一处集中分发（dumper 就是范例），O(1)、`-Wswitch` 帮忙查漏。
代价：kind 与类型不一致时 static_cast 是 UB——由「每个具体节点手写构造函数写死 kind」防住。

**Q8 kind 一致性怎么保证？**
具体节点构造函数把 kind 写死（如 `UnitType(Span s) : TypeRefNode(NodeKind::UnitType, s)`）。
例外：抽象中间类用 `using Node::Node`（ast.hpp:56-58），理论上能构出错误 kind 的中间对象，
但 builder 从不直接构造抽象类，属于可接受的约定。

**Q9 unique_ptr 子节点 + TypePath/Binding 值语义的原因？**
树是独占所有权、单一父节点 → unique_ptr 语义正确且自动整树释放。
`TypePath`/`TypePathSegment`/`Binding` 无「回指父节点」的递归（TypePath 的循环边靠
`unique_ptr<GenericArgNode>` 断在堆上），值语义移动便宜、代码简单。
节点因此不可拷贝（unique_ptr 成员），只有 `UnitType/Continue` 等空节点可拷贝——没人拷贝它们。

**Q10 Span 设计。**
4 个 int（起止行列，1 基）；start = `token.getCharPositionInLine()+1`；
endCol = `stop 列 + stop 文本长度 + 1`（builder.cpp:16-28）。
不足：多行 token（未终止块注释）的 endLine 不对；EOF 的文本是 `<EOF>` 导致 crate 的 endCol 无意义；
`getText().length()` 是字节数而列号是 code point（非 ASCII 有偏差）。只用于诊断，可接受。

**Q11 NodeKind 53 个取值/分组；抽象基类为什么没有 kind？**
枚举一一对应具体节点（项12+类型9+常量5+语句4+表达式23）。抽象基类只做类型分组
（ItemNode/ExprNode…），从不实例化，不需要判别值。

**Q12 三个运算符枚举为什么分开？**
UnOp（一元）在 Unary；BinOp（二元/比较）在 Binary；AssignOp 独立因为赋值右结合、
左端必须是 place、复合赋值有读-改-写展开语义，语义检查规则完全不同。
`REF2/REF2_MUT` 独立于 `REF/REF_MUT`：词法上 `&&` 是一个 token；`BinOp::SHREQ` 保留是为
`comparisonExceptLt` 里的 `GT_SECOND SHR_EQ` 备选（语法可达性极低，注释里标不可达）。

**Q13 RefType 的 depth+mut_ 怎么理解？**
`(AMP|ANDAND) lifetime? MUT? typeRef`：`&T`→depth1 mut0；`&mut T`→depth1 mut1；
`&&T`→depth2 mut0；`&&mut T`→depth2 mut1（文法注释：mut 属于内层）。
`&mut &T` 则是 RefType(1,mut=1){RefType(1,mut=0)}——形状与 `&&mut T` 不同，语义阶段能区分。

**Q14 ConstValue 与 Expr 为什么分族？**
常量上下文（数组长度、`[e; N]`、const 初始化）只允许字面量/路径/取负/括号，不许调用等；
分开后语义阶段的常量求值器只需处理 5 种节点。`IntConst/IntLit`、`BoolConst/BoolLit`、
`PathConst/Path` 字段相同但语义规则不同，分族避免混用。

**Q15 NegConst/magnitude。**
`-2147483648i32` 在常量里是 `NegConst(IntConst("2147483648i32"))`（保留幅值原文，求值才能
正确处理 i32::MIN）；在表达式里是 `Unary(NEG, IntLit("2147483648i32"))`（实测）。语义阶段
对字面量做范围检查时要知道「负号 + 超范围幅值」是一个整体，所以字面量原文和取负结构都要在。

**Q16 Block 是 Expr 的理由？**
块有值（尾表达式）；出现在任何表达式位置。`stmts`/`tail` 分开是因为语义处理完全不同
（尾表达式决定块值与类型；中间语句的表达式值必须是 unit/never）。0.1 的缺口在于
「块状表达式结尾」不经过 statementExpression。

**Q17 Binding/SelfParam。**
Binding 复用 let 与参数（`mut? ident`）；SelfParam 两 bool 表达 4 种接收者：
`self`(0,0)、`mut self`(0,1)、`&self`(1,0)、`&mut self`(1,1)（本文件语法里 self 只能是单个 `&`）。
`params` 是 `vector<unique_ptr<ParamNode>>`，grammar 保证 self 在最前，语义阶段再校验。

**Q18 UseTree 三形态。**
glob：`glob=true`；group：`group` 非空；普通：path + 可选 alias（`as _`→`"_"`）。
保留 use 节点是为了 dump/调试和语法完整性（语义阶段直接忽略）。保真损失：`use ::*` 与
`use *` 的 AST 相同（path 都为空）——无害，因为语义忽略。

**Q19 为什么保留 LifetimeArg？**
统一泛型实参列表的类型（`vector<unique_ptr<GenericArgNode>>` 里必须有东西占位），
dump 可回显；语义阶段按规范忽略即可。注意名字自带 `'`（0.2 的 dump bug 由此而来）。

**Q20 ImplConst/ImplFunction 包装节点。**
`impl` 内的关联项统一放 `vector<unique_ptr<ImplItemNode>>`；两项的判别靠 kind；
包装让 span 与「关联项」这层语义有落点。

**Q21 returnType 的 nullptr vs UnitType。**
nullptr = 省略 `->`（默认 `()`，`fn f() {}`）；显式 `-> ()` 建 `UnitType` 节点。
规范对 main 的返回类型有特判，语义阶段需要区分。

**Q22 derives 的处理。**
`outerAttribute*` 每条属性里的 `deriveName` 逐个收集文本（builder.cpp:349-363），
**不去重不校验**；语义阶段负责查重复/未知 derive。文法只允许 derive 属性，无需过滤其他属性。

### C. Builder 机制

**Q23 std::any 通道协议。**
`any` 装不了 move-only → visitor 返回 `Node*`：`makeAny<T>` new 后装箱；调用方
`expr()/stmt()/type()/anyPtr()` 立刻把所有权收进 unique_ptr；`anyOfPtr` 用于「手里已有
unique_ptr 要返回 any」。全项目每个指针恰好被取走一次。

**Q24 anyPtr 为什么要 dynamic_cast / throw？**
`any_cast<Node*>` 只证明是 Node；dynamic_cast<T*> 验证具体类型与期望一致（kind 出错的最后防线）。
不匹配时 delete raw 再 `throw std::bad_cast`（builder.hpp:198-202）。没人 catch——
论证：所有被 accept 的规则都有对应 override 且 kind 由构造保证，理论上不可达；
真发生时进程 terminate，比静默错树好。空 any（未覆盖规则）会先抛 `std::bad_any_cast`，同样无人接。

**Q25 makeAny/anyOfPtr 的所有权点。**
`makeAny`：`new T(...)` → `static_cast<Node*>` → `std::any`（构造参数完美转发）。
`anyOfPtr`：`p.release()` 后装箱。理论瑕疵：`new` 成功而 `std::any` 构造抛 bad_alloc 时裸指针会漏
（实际不可达；洁癖写法可先 make_unique 再 release）。

**Q26 children[0] + dynamic_cast 的写法。**
`visitItem/visitPrimaryExpression/visitConditionPrimary/visitPostfixSuffix` 都是
`dynamic_cast<ParserRuleContext*>(ctx->children[0])->accept(this)`。合法前提：这些规则的
备选都以规则引用开头/构成（没有终结符为首）。`visitPostfixSuffix` 实际**没人调用**（死代码，
applySuffix 直接分派），删掉无影响。

**Q27 span() 实现。**
start/stop 取规则首末默认 channel token；null 时防御性返回 `{0,0,0,0}`。
列号 1 基（+1）；endCol 是「末 token 起始列 + 文本长度 + 1」。

**Q28 fold 家族怎么分工？**
`fold`：`e (op e)*` 布局（or/and/bitor/bitxor/bitand 及 condition/statement 变体）；
`foldShift`：`(… SHL | … shiftRight)* tail` 布局（<< 是单 token，>> 是 GT GT_SECOND 组成
`shiftRight` 规则 context）；`foldMixed`：加减与乘除模共用（children 奇偶布局相同），
按 operator context 类型判 op；`foldCast`：`(AS type)*` 链。

**Q29 assignment/comparison/unary 助手模式。**
`op==nullptr` 时直接 `lhs->accept(this)` 透传（无操作符就是更内层的表达式）；
否则建节点。比较不做循环因为至多一个比较符（不可结合）。

**Q30 span 约定不统一。**
fold 里每层 Binary 都用整条链的 `span(ctx)`；Assign 用 `span(op)`（只有 `=`）；比较用 `span(cmp)`。
诊断时子表达式 span 会偏大或偏小；统一方案：Binary 用 op token 的 span，或首末操作数拼。

**Q31 C++ 函数实参求值顺序。**
未指定顺序（C++17 仍如此），所以 `makeAny<Assign>(op, expr(lhs), expr(rhs), span(op))` 中
lhs/rhs 谁先建不确定。builder 无状态所以结果树相同；若将来有状态（如符号收集计数）要拆成多条语句。

**Q32 怎么确认访问到的规则都有处理？**
被访问的规则只有两类来源：① `accept` 调用（expr/stmt/type/genericArg 等 helper）；
② 各 helper 内部 accept。全部集中在 builder.hpp 声明的 visit 列表，与文法规则名对照即可。
真漏了会在 anyPtr 处抛 bad_any_cast / bad_cast（见 P6 的 visitChildren 陷阱，未必是空 any）。

### D. 运算符、优先级、组合标点

**Q33 四套组合标点还原。** 见 P11 表；重点讲清 `equalsSign` 为什么可能是 `GE_EQ/SHR_EQ`
（`=` 紧跟泛型闭合 `>` 时被词法模式并入同一 token 流），builder 一律还原成 `AssignOp::ASSIGN`。

**Q34 比较不可结合。**
文法 `comparisonExpression: bitOrExpression (comparisonExceptLt bitOrExpression)?`，
只有一个比较符位置。`a == b == c` 实测退出码 1。

**Q35 左结合/右结合各自的实现。**
左结合由 `(op e)*` + fold 折成左倾树；右结合由文法右递归（`logicalOrExpression (op expression)?`）
自然形成。实测 `a = b = c` → `Assign(a, Assign(b, c))`。

**Q36 移位混链。**
`a >> 2 >> 3` 左结合 SHR(SHR(a,2),3)；`a as u32 >> 2` → SHR(Cast(a,u32),2)（cast 更紧）。
`foldShift` 的判定：`dynamic_cast<ShiftRightContext*>(kids[i])` 成功 → SHR，否则 SHL（只要不是
shiftRight 就当成 SHL，依赖文法不变式，可加断言）。

**Q37 `&&` 的二义性。**
词法上 `&&` 永远是 ANDAND 一个 token，解释由语法位置决定：
`a && b` 在逻辑与层被消费（BinOp::ANDAND）；`&&x` 在一元层（UnOp::REF2）；
`a & &b` 是两个 AMP → 位与+引用（实测 BITAND(a, REF(b))）；`a && &b` 是 ANDAND + AMP+…（逻辑与右侧取引用）。
builder 不做任何 lookahead。

**Q38 unOp 判定顺序。**
MINUS→NEG、NOT→NOT、STAR→DEREF；余下 AMP/ANDAND + 可选 MUT：deep?mut→REF2_MUT/REF2，
否则 REF_MUT/REF。7 种组合全覆盖；最后的 REF 是兜底（文法保证不会到这）。

**Q39 cast 链与 closed cast。**
`a as i32 as usize` → 嵌套 Cast（foldCast 左折）。`closedCastExpression` 两备选：
无 cast（`unaryExpression`，closedCastType()==nullptr）与
`castExpression AS closedCastType`（最后一段的类型必须完整吃掉 `>`/`>>` 敏感字符），
builder.cpp:765-770 用 closedCastType 判分支。`visitClosedCastType` 手工拼 TypePath 是因为
它是独立 context 类型且最后一段结构特殊（必须有 genericArgs），不好复用 `typePath()`。

**Q40 优先级为什么不在 AST 里？**
解析树已经把优先级物化为树形（低优先级节点在外层），fold 只是把文法层翻译成 Binary 节点，
树本身已经唯一确定结合顺序；语义/代码生成遍历即可，不需要再查优先级表。

### E. 各语法点映射细节

**Q41 visitTypeRef 判定顺序（builder.cpp:395-409）。**
typePath → PathType；referenceType → 递归 accept；arrayType → accept；
typeRef 非空（LPAREN typeRef RPAREN）→ ParenType；否则 LPAREN RPAREN → UnitType。
备选互斥，顺序不影响正确性。

**Q42 引用类型。**
`(AMP|ANDAND) MUT? typeRef`；depth = ANDAND?2:1；mut = MUT 存在。递归尾部 typeRef 可以再套引用，
形成 `&& &T` 等组合；实测 dump：`&mut &i32` 与 `&&mut i32` 形状可区分。

**Q43 数组三态。**
类型：`[T; constValue]` → ArrayType(elem, len)。
表达式：`[]`（expression 列表为空）→ ArrayLit 空；`[e; N]`（constValue 非空）→ ArrayRepeat(e, N)
（用 expression(0)）；`[a, b,]` → ArrayLit 列表（尾逗号由文法吞掉）。实测三种都正确。

**Q44 常量括号差异。**
`constValue` 有 `LPAREN constValue RPAREN` 备选 → 建 ParenConst；`magnitude` 的括号是
`LPAREN magnitude RPAREN` → builder 直接穿透（visitMagnitude 递归 accept 内层，不建节点）。
所以 `((true))`（const 上下文）→ ParenConst(ParenConst(BoolConst))；
`-(1)` → NegConst(IntConst("1"))（括号没了）。

**Q45 use 三形态（builder.cpp:295-318）。**
STAR 分支：path 可空 + glob=true（`use a::*`、`use *`、`use ::*`）；
LBRACE 分支：path 前缀 + group 递归；否则普通路径 + 可选 alias。实测
`use a::{b::*, c as d, e::{f,g}}` 与 `use *` 正常。group 里裸 `_` 是语法错误（文法不允许），
`as _` 合法记 `"_"`。

**Q46 函数。**
params：`functionParameters?` 可空；selfParam 先、functionParam 后（builder.cpp:322-338）；
returnType 可空；body 必是 Block；genericParams/whereClause 文法里有、builder 不碰（丢弃）。

**Q47 结构体/derive。**
双层循环：outerAttribute × deriveName（一条属性可含多个名字）；fields 逐个 accept。
`#[derive()]` 空列表合法（文法 `(deriveName (COMMA deriveName)* COMMA?)?`），重复名留给语义。

**Q48 impl。**
`inherentImpl: IMPL genericParams? typeRef whereClause? { associatedItem* }` → ImplBlock(type, items)；
associatedItem 二选一：constantItem → ImplConst；functionDefinition → ImplFunction。

**Q49 语句构建（builder.cpp:506-517）。**
letStatement → LetStmt；expressionWithBlock → ExprStmt（**不看分号**，0.1）；statementExpression →
ExprStmt；剩下只有 SEMI 备选 → EmptyStmt。`{x;}` 的 x 在 stmts；`{x}` 的 x 在 tail（实测）。

**Q50 if/else-if。**
`IF cond block (ELSE (block | if))?` → then_ = blockExpression(0)；
`blockExpression().size()>1` 时 else_ = blockExpression(1)（else 块）；
否则 `ifExpression()!=nullptr` 时 else_ = 嵌套 If；都没有则 else_=nullptr（无 else）。

**Q51 loop/while。**
While(conditionExpression, block)；Loop(block)。break 值：普通上下文用 `ctx->expression()`，
条件边界用 `conditionBreakExpression()`。实测 `loop { break 3; }` → Break(IntLit 3)。

**Q52 非块 primary（builder.cpp:557-599）。**
literal→accept；path 且 LBRACE 非空→StructExpr（字段可空 `S {}`）否则 Path；
array→accept；BREAK/RETURN 可空值；CONTINUE；最后 `expression()!=nullptr ? accept : Unit`——
两个分支分别对应 `(e)`（**括号直接丢弃**，实测 `(f)(1)` 变 Call(Path(f))）和 `()`（Unit）。

**Q53 条件里禁裸结构体。**
`conditionPrimaryWithoutBareBlock` 的 pathInExpression 不带 `{...}`；
`if S { x: 1 } {}` 实测语法错误（`{` 被当 then 块，`x` 处报错）；加括号 `if (S{x:1}).x > 0 {}`
才合法。这是官方文法消除「if 条件 vs 结构体构造」歧义的设计。

**Q54 后缀链（builder.cpp:175-214）。**
`applySuffix`：PostfixSuffix → callArguments? Call / dotSuffix? applyDot / 否则 Index；
DotSuffix 直接调 applyDot。`applyDot`：有 callArguments → MethodCall（带 turbofish），否则 FieldExpr。
`S::new()` 是 Path（`new` 是一段）再 Call，**不是** MethodCall；`v.push(1)` 是 MethodCall；
`x.f::<i32>(1)` turbofish 保留（实测 dump `method .f<type i32>`）。

**Q55 三族平行 visit 的原因。**
官方文法为 `>` 消歧把表达式拆成 plain / condition / conditionBreak / statement 四套
（结构一致、末端规则不同），生成四套 context 类型，builder 只能各写一套。
复用点：`fold*`、`assignment`、`comparison`、`unary` 都是共享助手。
`visitConditionBreakUnaryExpression` 递归到 `conditionUnaryExpression`、`visitStatementUnaryExpression`
递归到 `unaryExpression` 都是**文法规定**，不是笔误。

**Q56 Vec 与 Vec<> 不可区分。**
`genericArgs: LT (genericArg…)? genericClose` 允许空列表；builder 只有 `vector<unique_ptr<GenericArgNode>>`
（空 = 无参数）。语义阶段若需区分需另存标志；Rx 里 `Vec<>` 罕见，当前无害。

**Q57 上下文关键字。**
`identifier: IDENTIFIER | DERIVE | COPY | CLONE | PARTIAL_EQ | EQ`，所以 `let clone = 1;` 合法；
builder 统一 `getText()`。`Self`/`self` 是不同 token，最终都以字符串进 Path（语义阶段区分）。

**Q58 literalExpression 判定。**
只有 INTEGER_LITERAL / TRUE / FALSE 三备选；代码先 INTEGER，否则
`BoolLit(ctx->TRUE() != nullptr)`——FALSE 自然落到 false。依赖文法不变式，可读但可加注释。

### F. 错误处理与 CLI

**Q59 ErrorListener。**
先 `removeErrorListeners()` 再挂自己的（去掉默认 ConsoleErrorListener 的重复输出）；
格式 `line:col: msg`，列 +1 转 1 基（frontend.hpp:18-23）。

**Q60 非法 token 单独扫描的原因。**
见 P8：五种 token 故意留默认 channel、语义是词法错误、不能被解析器的恢复吞掉；
`UNTERMINATED_BLOCK_COMMENT` 尤其典型（词法状态错误）。

**Q61 错误条数与顺序。**
`parser.crate()` 期间 listener 收集语法错误；随后 token 扫描追加非法 token 错误；
同一个 token 可能既触发 parser 错误又触发扫描错误 → 可能重复，无害（只影响输出条数）。

**Q62 ok=false 不建 AST。**
有错误直接拒绝，不做错误恢复的 AST（对本课程「有错即拒绝」的契约足够，也避免半成品树）。

**Q63 frontend 的 any_cast + static_cast。**
`std::any_cast<ast::Node*>` 是必须的（箱子里是 Node*）；`static_cast<Crate*>` 不做检查——
builder 的 visitCrate（唯一根规则的 accept）保证类型正确；加 dynamic_cast 也行，纯防御。

**Q64 错误只在 --dump-ast 时打印。**
main.cpp:57-64：不给 `--dump-ast` 时拒绝是「静默」的。对评测无影响（看退出码），
对人工调试不友好；建议把错误打印挪到 dump 判断之外。

**Q65 退出码 2 与测试契约。**
test.py 只接受 0/1（scripts/test.py:300-302）；codegen 阶段现在固定 exit 2 → codegen 用例必 fail；
CI 里 `make test` 无 FILTER 会跑全部用例 → codegen 全挂（0.1 之外的工程问题，见第 8 章）。

**Q66 readFile/-o/未知 stage。**
readFile 失败 → 报错返回 2；`-o` 吃掉下一个 arg 但不校验/不用（M3 才用）；
未知 stage：先解析、再报 unknown 返回 2——注意解析失败时返回的是 1 而不是 2（顺序如此）。

### G. 内存与 C++ 语言点

**Q67 解析树生命周期。**
`Parser::_tracker`（vendor runtime ParseTree.h:89-107）持有一切 `createInstance` 出来的节点；
`~Parser()` 调 `_tracker.reset()`（Parser.cpp:100-103）统一 delete。parseSource 返回后树已释放；
AST 只存拷贝，没有悬垂引用。

**Q68 AST 所有权链。**
`unique_ptr<Crate>` 根；所有子节点 unique_ptr；`anyPtr` 是跨层唯一接管点；
虚析构保证通过基类指针删除时派生析构执行。

**Q69 异常安全。**
唯一显式抛异常处是 anyPtr（bad_cast）与空 any 的 bad_any_cast。展开路径上，局部 unique_ptr
正常析构，不泄漏；已装进 any 但未取走的裸指针只在「抛异常前那一刻」存在——而抛异常的动作本身
就在取走点。结论：要么不可达，要么干净。可补充说 `throw std::bad_cast` 换成自定义异常类型更清晰。

**Q70 前向声明与不完整类型。**
`unique_ptr<不完整类型>` 合法（析构函数在使用的翻译单元才实例化为完整类型），
所以 ast.hpp 先前向声明再任意排列定义顺序、互相引用。`#pragma once` 防重复包含。

**Q71 explicit/移动/拷贝。**
`explicit UnitType(Span)` 等防止隐式转换；节点普遍含 unique_ptr → 隐式拷贝被删、移动可用；
空节点仍可拷贝（无害）。`Node(NodeKind, Span)` 非 explicit（两个参数）。

**Q72 编译质量。**
Makefile 没有 `-Wall -Wextra`（只有 `-O2`）；建议加上。`(int)` 强转 size_t→int 多处
（builder.cpp:23-26、dumper 等），Span/列号在小文件无溢出风险。

### H. 构建、测试、工程

**Q73 compiler/Makefile。**
`RUNTIME_SRCS=$(shell find vendor/… -name '*.cpp')` 等三组源（:12-17），`patsubst` 映射到
`build/` 同路径 objs（:20），`%.o: %.cpp` 规则（:26-28），一条命令链接全部（:30-32）。
`clean` 删 build+rxc。**没有头文件依赖**：只改 `ast.hpp` 不会触发重编（本地易拿旧二进制）。

**Q74 gen-parser.sh。**
sed 改名 + tokenVocab（:25-27）；先生成 Lexer，再 `-lib ../rx/frontend` 生成 Parser
（Parser 依赖 Lexer.tokens）；`-visitor -no-listener`；jar 缺失自动从 Maven Central 下载（:18-21）。

**Q75 生成物入库。**
构建完全不需要 Java/网络、CI 稳定、评审可 diff 生成代码；代价：仓库大，改 g4 要记得重跑脚本。

**Q76 selftest。**
146 = 77 个 parser/reject（必须 exit 1）+ 69 个 semantic acc-*（必须 exit 0）。
parser/accept 是 rust-analyzer 片段（单表达式），不是完整 crate，无法作为整程序测试。
semantic rej-* 需要语义阶段，现在必失败，不算入 selftest。

**Q77 test.py 契约。**
manifest 驱动；`{source}`/`{output}` 展开（:241-244）；退出码必须等于期望（:299-302）；
compile 超时 30s（COMPILE_TIMEOUT）、run 10s；`RX_TEST_BUILD` 先构建编译器（:364-371）。

**Q78 config.mk。**
BUILD/SEMANTIC/CODEGEN/RUN 被根 Makefile export 给 test.py。注意注释还写着
「Java 21 + ANTLR」（config.mk:3），已过时。

**Q79 .gitignore 与 CI。**
忽略 `compiler/build/`、`rxc`、`lib/`（jar）；保留 `gen/`、`vendor/`。
CI 直接 `make test`（无 FILTER）→ codegen 用例失败（见 Q65）。

**Q80 astcopy.hpp/asttype.md。**
人工维护的注释副本（astcopy.hpp 明确说不参与编译），好处是学习友好，风险是与
ast.hpp 脱节；评审若问，说明它们只是文档，编译用的是 `compiler/src/rx/ast.hpp`。

### I. 语义阶段衔接（预答）

**Q81 语义阶段要用到的 AST 信息。**
span（诊断）、Binding::mut_（可变性）、RefType::depth/mut_（借用/自动解引用）、
整数字面量原文（进制/后缀/范围）、derives（trait 能力）、UseDecl 与 LifetimeArg（忽略）、
`Assign::lhs` 任意 Expr（place 检查）、`break/return` 可空值（控制流检查）。

**Q82 break/continue/return 与循环类型。**
Break 带值 → 最近 loop 的结果类型；无值 → ()；`loop` 无 break 值 → !（never）；
while 恒 ()。Continue 只检查在循环内。这些都能从现有 AST 直接做。

**Q83 place 检查。**
`1 = 2` 的 lhs 是 IntLit → 报错；`*p` 是 Unary(DEREF) → place；`(x)` 因为括号被丢，
lhs 是 Path → 仍 place（符合规范：parenthesized place 是 place——丢括号恰好没破坏语义）。

**Q84 main 特判。**
依赖 `returnType==nullptr` 区分「省略」与显式 `()`；main 无参数、返回类型规则在语义阶段做。

**Q85 常量求值预热。**
`PathConst` 走常量依赖图（名称→常量项）并做环检测（规范要求报依赖环）；
`NegConst` 的幅值可能超 i32 正范围，需按边界规则处理（如 `-2147483648i32` 合法）。

**Q86 0.1 的处理方案。**
见第 8 章（给 ExprStmt 加 hasSemi 或把末尾无分号块状表达式挪进 tail）。

---

## 第 3 章 新增：原理题（R1–R22）

**R1 为什么词法要用 mode 才能处理 `>`？**
`>` 后面紧跟的字符决定它是不是 `>=`/`>>`/`>>=` 的开头，而最大匹配在一次 match 里看不到「后文」。
mode 方案：`GT: '>' -> mode(AFTER_GT)` 先把 `>` 输出，再在 AFTER_GT 里看下一个字符：
`>`→`GT_SECOND`、`=`→`GE_EQ`、其他→按别名规则输出后回默认模式。
好处：`shfitRight: GT GT_SECOND`、`comparisonExceptLt: ... | GT GE_EQ` 等**语法规则组合**消费这些碎片，
语法层保留了上下文判断权。坏处：token 流里 `>=`/`>>` 不是单 token，所有相关访问器要考虑组合
（builder 的 `compOp`/`assignOp`/`foldShift` 就是在还这笔债）。

**R2 泛型嵌套闭合 `Vec<Vec<i32>>` 是怎么被拆/收的？**（实测）
无空格：`Vec<Vec<i32>>=...` 词法为 `… GT GT_SECOND SHR_EQ`。内层 `genericArgs` 的 `genericClose` 吃 `GT`，
外层吃 `GT_SECOND`；`equalsSign` 吃 `SHR_EQ` 并还原成 `ASSIGN`。所以
`let v: Vec<Vec<i32>>= Vec::new();` 合法（实测 exit 0）。
有空格 `> >` 是两个 `GT`，外层 genericClose 吃第二个 `GT`，`=` 是 `ASSIGN`，也合法（实测）。

**R3 最大匹配 + 规则顺序的实例。**
`12i64`、`0b12` → `INVALID_NUMBER` 更长 → 拒绝；`0xffu32` 与 `INVALID_NUMBER` 等长，
`INTEGER_LITERAL` 声明在前 → 合法。`'a'` → `INVALID_CHARACTER_LITERAL` 比 `LIFETIME` 长 → 拒绝。
**结论**：词法错误在词法层被"整 token 化"，所以 frontend 必须按 token 类型扫一遍。

**R4 DefaultErrorStrategy 与 BailErrorStrategy 的区别。**
默认策略恢复（单 token 插入/删除、同步集），**不抛异常**，解析树可能带恢复痕迹（ErrorNode），
错误只报给 listener；Bail 策略遇错即抛，解析立即中止。本项目选默认策略是为了**一次收集多条错误**；
是否有错由 listener 判定（不能看"解析完成与否"）。

**R5 ALL(*) 是什么？**
ANTLR4 的解析算法：基于 ATN 的自适应预测，在运行时用模拟执行决定备选，支持任意上下文、
左递归改写等；不需要手写回溯。对我们的意义：`closed*/condition*/statement*` 这类复杂预测都由
生成代码处理，builder 完全不用管歧义。
（对比：LL(k) 固定前瞻不够用；LR 需要另一套语法写法；递归下降手写工作量大。）

**R6 为什么 C++ target 的 visitor 返回 `std::any`？**
生成代码要一套统一的 visitor 接口，不能用模板（接口在运行时基类固定）；C++ 没有 Java 的
`Object`，类型擦除容器就是 `std::any`（早期版本用 `antlrcpp::Any`）。代价：不能装 move-only 类型，
于是有了裸指针协议。

**R7 漏写一个 visit override 会发生什么？**
生成的 `BaseVisitor` 默认 `return visitChildren(ctx);`，而 `visitChildren` 的聚合规则是
**返回最后一个孩子结果**（AbstractParseTreeVisitor.h:95-97）。最后一个孩子可能是别的
visit 返回的 `Node*` → 上层 `anyPtr` 可能拿到"意外的树"，类型恰好匹配时静默错树。
所以 builder 必须覆盖所有会被 accept 的规则（评审可以用这个问"你怎么保证"）。

**R8 为什么优先级不存 AST？与 Pratt 解析对比。**
文法分层已经把优先级物化进树形状（低优先级节点在外层）；builder 的 fold 只是把
`e (op e)*` 翻译成左倾 Binary。Pratt 解析器则用 binding power 现场决定结合，最后同样产出树。
两种做法的产物一致，AST 里都不需要优先级字段。

**R9 结合性的文法两种写法。**
左结合：`e (op e)*`（builder 循环折叠）；右结合：`left (op right)?`，right 递归回整条表达式
（赋值、`break`/`return` 的"吞掉后续表达式"也类似）。比较在文法上是 `e (cmp e)?`，至多一次 →
不可结合（`a == b == c` 实测拒绝）。

**R10 语句边界规则（spec 三例）。**
`let x = if true {10} else {20} - 1;` 初始化器里 `if` 继续吃 `- 1`（普通表达式上下文）；
`if true {} else {} -1;` 里 `if` 是语句、`-1` 是下一条语句（块状表达式在语句位置立即终止，
只有 `dotSuffix` 可以续）；
`(if true {10} else {20}) - 1;` 括号强制普通表达式上下文。
builder 对这一切"不判断"——文法已经定好树形，builder 只是翻译。

**R11 尾表达式的两套表示（0.1 的理论背景）。**
规范：块末尾的 `ExpressionWithBlock` 无分号 = 尾表达式（任意类型）；带分号 = 语句（丢弃值，
非 unit 且不 diverge 时无分号是错误）。文法上第一种被解析成 `statement`（`expressionWithBlock SEMI?`），
不是 `statementExpression`。所以语义层要根据"是否带分号 + 是否在块末尾"重解释这条语句；
**必须记住分号位**，当前 AST 没记。

**R12 `&&` 一个 token vs `& &` 两个 token。**
最大匹配下 `&&` 永不拆开；`a && b`（逻辑与）、`a & &b`（位与+取引用）是不同源码。
`a & & b`（两个单 & 中间空格）也是位与+引用。builder 不需要 lookahead，因为它们在文法不同层。

**R13 place/value 与丢括号。**
规范：括号 place 还是 place；`(x) = 1` 合法。builder 把 `(e)` 直接返回 `e`（丢括号），
恰好保持 place 语义；`()` 才是 Unit。若以后打印/回显源码需要括号信息，则要加 ParenExpr——
当前不需要。

**R14 为什么保留 RefType 的 depth 与 mut？**
语义：`&T` 与 `&mut T` 的读写权限不同；`&&T` 自动解引用层数不同（一层 vs 两层）；
`&&mut T` 与 `&mut &T` 的 mut 在内/外层不同（形状可区分，实测 dump 可看出）。
这些信息类型检查/代码生成都要用，不能像生命周期那样丢。

**R15 字面量为什么保留原文？**
进制前缀（`0x/0o/0b`）、`_` 分隔、后缀（`i32/u32/isize/usize`）影响值和类型；
`-2147483648i32` 的幅值 `2147483648` 超出 i32 正范围但整体合法——必须在语义阶段结合符号求值。
词法只保证"这是合法整数字面量"。

**R16 为什么 Span 存行列而非 token 指针？**
token 归 ParseTree/token 流所有，parseSource 返回后可能被释放；行列是纯值，拷贝即可、
诊断格式直接可用。代价：多行 token 的 end 位置算法简单化（见 Q10）。

**R17 unique_ptr vs shared_ptr/arena。**
树是独占所有权（每个节点一个父），shared_ptr 的引用计数和环问题都不需要；
arena 更快但把节点生命周期绑到 arena，语义阶段改造树时麻烦。当前规模 unique_ptr 最合适。

**R18 RTTI 的代价。**
`static_cast` 零成本；`dynamic_cast` 需要 RTTI 比较（anyPtr 每节点一次，量级无关紧要）；
`typeid` 未用。kind 判别 = 手写 tag + O(1) switch，避免了遍历型 dynamic_cast 链。

**R19 注释/隐藏 token 与 span。**
规则首末 token 取的是默认 channel 的 token，注释（HIDDEN）不参与 span；
`UNTERMINATED_BLOCK_COMMENT` 是默认 channel 的例外，可成为 stop token → span 可能跨行（Q10）。

**R20 CommonTokenStream 的惰性缓冲（为什么扫描要放 parse 后）。**
`BufferedTokenStream::getTokens()` 直接返回 `_tokens`（只含已取过的，BufferedTokenStream.cpp:199-204），
不做 fill。parse 到 EOF 后全部 token 已缓冲，此时扫描最完整；若提前扫，需先 `tokens.fill()`。
（这题答"惰性 + 时序"就满分，能说出 `fill()` 是加分项。）

**R21 用到的 C++17 特性。**
`std::any`、`std::optional`（UseTree::alias）、`std::make_unique`、模板完美转发、
`dynamic_cast`、`= default` 析构、`#pragma once`、`enum class`。
没用：structured bindings、if constexpr、string_view、filesystem（探针程序用了，正式代码没有）。

**R22 测试为什么用 77 reject + 69 accept？**
77 个 parser/reject 是语法负例金标准（全拒绝 = 词法/语法/拒绝策略都正确）；
69 个 semantic acc-* 是"解析层面必须接受"的正例（保证没有误杀合法程序）；
parser/accept 是片段（如整个文件只有 `f`），不能当整 crate；
semantic rej-* 需要语义检查，M2 前无法通过。**注意 167 个 rej 在 runner 里是 fail 不是 skip**，
CR 演示时别跑无 FILTER 的全量。

---

## 第 4 章 新增：实现细节逐函数走查（D1–D48）

> 读法：每个条目 = 函数 + 输入（context 形状）+ 分支判断 + 产物 + 风险。现场被要求
> "逐行解释"时按这个模板说。

**D1 `span(ctx)`（builder.cpp:16-28）**
取 `getStart()/getStop()`；null → 全 0；列 +1；endCol = stop 列 + 文本长度 + 1。
注意 stop 可能是 SEMI/EOF，跨度比语义节点大（ExprStmt 会含分号）。

**D2 `anyPtr<T>(std::any)`（builder.hpp:195-204）**
`any_cast<Node*>` → `dynamic_cast<T*>` → 成功包 unique_ptr；失败 `delete raw` + `throw bad_cast`。
*按值收 any*：从 accept 的返回值移动进来。

**D3 `anyOfPtr<T>`（builder.hpp:206-209）**
`p.release()` → static_cast 到 Node* → 装箱。用于 visitor 已经拿着 unique_ptr 的收尾。

**D4 `makeAny<T>(args...)`（builder.hpp:211-214）**
`new T(完美转发)` → static_cast → any。所有中间节点都从这里出生。

**D5 `expr/stmt/type` 小助手（builder.hpp:216-226）**
`t->accept(this)` 后立刻 anyPtr。区别只在目标类型；`type` 收的是 ParserRuleContext*。

**D6 `fold(ctx, op)`（builder.cpp:30-37）**
布局 `[e0, OP, e1, …]`；`acc=kids[0]`，从 i=2 每步收 `kids[i]` 建 Binary；span 用整条 ctx。

**D7 `foldShift(ctx)`（builder.cpp:39-48）**
布局 `[e0, op1, e1, …, 尾]`；`kids[i]` 是 `ShiftRightContext`（`>>`）或 `SHL` 终结符；
不是 shiftRight 就按 SHL（可加断言）。

**D8 `foldMixed(ctx)`（builder.cpp:50-65）**
同一函数服务 additive/multiplicative 链；先试 `AdditiveOperatorContext`（MINUS?→SUB:ADD），
否则 `MultiplicativeOperatorContext`（STAR/SLASH/PERCENT）。**m 没判空**——依赖文法，
被问就答"这两个 context 类型必有其一，可改成断言防未来文法变更"。

**D9 `foldCast(ctx)`（builder.cpp:67-76）**
`[e, AS, t, AS, t…]`，i=2 步长 2；`kids[i]` 是类型 context，`type()` 收走。

**D10 `assignment(...)`（builder.cpp:78-85）**
op==nullptr → 直接 accept lhs（无赋值）；否则 `Assign(assignOp(op), expr(lhs), expr(rhs), span(op))`。
右结合由文法递归保证，不在这里折叠。span 只用 `=` 的 token。

**D11 `assignOp`（builder.cpp:87-119）**
顺序判断 equalsSign→ASSIGN、`+=`…、兜底 SHR（`GT GT_SECOND SHR_EQ`）。
**equalsSign 覆盖 ASSIGN/GE_EQ/SHR_EQ**，后两者是 `=` 紧跟泛型闭合时的碎片。

**D12 `comparison(...)` / `compOp`（builder.cpp:121-147）**
cmp==nullptr → 透传 lhs；否则 Binary(op, lhs, rhs, span(cmp))。
compOp：EQEQ/NE/LE/GE_EQ/SHR_EQ/genericClose（GT_SECOND→SHR，注释标不可达）。

**D13 `unary(...)` / `unOp`（builder.cpp:149-173）**
op==nullptr → 透传 operand；否则 Unary(op, operand)。unOp 七分支见 Q38。
注意 `&mut` 的 MUT 与 `&&mut` 的 MUT 同用一个 getter。

**D14 `applySuffix`（builder.cpp:175-190）**
`PostfixSuffixContext`：callArguments→Call；dotSuffix→applyDot；否则 Index(expression)。
非 PostfixSuffix（即 `DotSuffixContext`，来自 statement 的 `expressionWithBlock dotSuffix`）→ applyDot。

**D15 `applyDot`（builder.cpp:192-205）**
有 callArguments→MethodCall（name=pathIdentSegment text，turbofish=genericArgs 或空）；
否则 FieldExpr(identifier text)。**`S::new()` 不经过这里**（它是 path + Call）。

**D16 `postfixChain`（builder.cpp:207-214）**
statement 专用：`kids[0]` accept，`kids[1..]` 逐个 applySuffix。
与 `visitPostfixExpression`（:677-683）逻辑重复；区别是 statement 版首孩子可能是
`expressionWithBlock`（`{...}.f`）。

**D17 `args`（builder.cpp:216-223）**
按 `ctx->expression()` 顺序 expr()，reserve 优化。尾逗号由文法吞，不影响。

**D18 `path`/`typePath`（builder.cpp:225-249）**
结构相同（段循环 + genericArgs 可选 + span(段)/span(ctx)），重复是因为
`PathInExpressionContext` 与 `TypePathContext` 是不同类型；可模板化，未做。

**D19 `genericArgs`（builder.cpp:251-259）**
循环 `genericArg()->accept` → anyPtr<GenericArgNode>。空 vector = 无实参。

**D20 `binding`/`usePath`（builder.cpp:261-272）**
binding：`MUT()!=nullptr` + identifier text。usePath：每段 `getText()`（可能是 self/super/crate，
所以不能用 identifier()）。

**D21 `visitCrate`/`visitItem`（builder.cpp:276-287）**
Crate：item* → accept → anyPtr<ItemNode>；Item：`children[0]`（五选一规则）直接 accept。

**D22 `visitUseDeclaration`/`visitUseTree`（builder.cpp:291-318）**
UseDecl 包 tree；UseTree 三分支（STAR/LBRACE/普通+alias）。`use ::*` 的 path 为空（保真损失）。

**D23 `visitFunctionDefinition`（builder.cpp:322-338）**
`functionParameters?`；self 先（`selfParam()->accept` 再包 ParamNode）；functionParam 循环；
returnType 可空；`blockExpression()` 单值 getter（出现一次）；丢弃 genericParams/whereClause。

**D24 `visitFunctionParam`/`visitSelfParam`（builder.cpp:340-347）**
ValueParam(binding, type)；SelfParam(AMP!=null, MUT!=null)。self 的 lifetime 被文法吞。

**D25 `visitStructDefinition`/`visitStructField`（builder.cpp:349-367）**
derive 双层循环（attribute×name）；fields 循环；字段 = name + type。

**D26 `visitConstantItem`（builder.cpp:369-373）**
name + type + constValue（三者都必填）。

**D27 `visitInherentImpl`/`visitAssociatedItem`（builder.cpp:375-391）**
ImplBlock(type, items)；associatedItem 看 constantItem() 是否空。

**D28 `visitTypeRef`（builder.cpp:395-409）**
typePath→PathType；referenceType/arrayType→转发；typeRef 非空→ParenType；否则 UnitType。

**D29 `visitReferenceType`（builder.cpp:411-414）**
depth=ANDAND?2:1；mut=MUT 存在；inner=递归 type(typeRef())（可以是嵌套引用）。

**D30 `visitArrayType`（builder.cpp:416-420）**
elem=type(typeRef)，len=constValue accept。

**D31 `visitClosedCastType`（builder.cpp:422-451）**
LPAREN：typeRef 非空→ParenType，否则 UnitType；arrayType 转发；
AMP/ANDAND→RefType(depth, mut, type(closedCastType()))（递归自己！）；
默认分支手工拼 TypePath：typePathSegment* + 末段 pathIdentSegment + 必有的 genericArgs。

**D32 `visitGenericArg`（builder.cpp:453-458）**
typeRef→TypeArg；否则 lifetime→LifetimeArg（文本含 `'`）。

**D33 `visitConstValue`（builder.cpp:462-481）**
INTEGER→IntConst；TRUE/FALSE→BoolConst；pathInExpression→PathConst；
magnitude（MINUS 备选）→NegConst；最后 LPAREN constValue RPAREN→ParenConst。

**D34 `visitMagnitude`（builder.cpp:483-491）**
INTEGER→IntConst；path→PathConst；LPAREN magnitude RPAREN→**穿透**（返回内层，不建节点）。
与 constValue 的括号策略不同，注意区分。

**D35 `visitBlockExpression`（builder.cpp:495-504）**
`statement*` 全部 stmt() 进 stmts；`statementExpression?` 非空则 expr() 进 tail。
**块状表达式结尾不进 tail（0.1 的根因在此与 visitStatement 的配合）。**

**D36 `visitStatement`（builder.cpp:506-517）**
let→LetStmt；expressionWithBlock→ExprStmt（分号丢失）；statementExpression→ExprStmt；
剩余→EmptyStmt（SEMI 备选）。**修 0.1 就在这里拿 `ctx->SEMI()`。**

**D37 `visitLetStatement`（builder.cpp:519-524）**
typeRef 可空；init 必填。

**D38 `visitExpressionWithBlock`（builder.cpp:526-540）**
if→转 if；WHILE→While(conditionExpression, block)；LOOP→Loop(block)；否则块。

**D39 `visitIfExpression`（builder.cpp:542-553）**
cond；then=blockExpression(0)；else：`blockExpression().size()>1`→(1)，否则 ifExpression，否则 null。
`getRuleContext(i)` 越界返回 nullptr（ParserRuleContext.h:96-110），但 size() 写法更明确。

**D40 `visitNonBlockPrimary`（builder.cpp:557-599）**
literal→accept；path+LBRACE→StructExpr（fields 可空）否则 Path；array→accept；
BREAK/RETURN→可空 expr；CONTINUE；末行：expression 非空→accept（`(e)` 丢括号），否则 Unit。

**D41 `visitConditionPrimary`/`WithoutBareBlock`（builder.cpp:601-645）**
primary 转 children[0]；withoutBareBlock 处理 literal/path/array/if/loop/while/break/return/continue，
其中 break 用 `conditionBreakExpression()`、return 用 `conditionExpression()`（文法规定）。

**D42 `visitLiteralExpression`（builder.cpp:647-652）**
INTEGER→IntLit；否则 BoolLit(TRUE()!=nullptr)。

**D43 `visitArrayExpression`（builder.cpp:654-669）**
expression 空→空 ArrayLit；constValue 非空→ArrayRepeat(expression(0), constValue)；
否则列表 ArrayLit。

**D44 四条优先级链（builder.cpp:673-1130）**
plain（visitAssignmentExpression…visitUnaryExpression）、condition、conditionBreak、statement
四套平铺实现；共享 fold/assignment/comparison/unary/applySuffix；getter 名字按文法对应
（如 conditionBreak 的 unary 递归到 conditionUnaryExpression、statement 的 unary 递归到 unaryExpression）。
`visitPostfixSuffix`（:685-687）是死代码。

**D45 `AstDumper::visit`（dumper.cpp:117-368）**
按 kind switch + static_cast；行格式按节点语义定制；op 名字数组按枚举顺序索引
（244-245/251-253/261-263）；缺 mut/尾表达式等保真信息；`argText` 双引号 bug（:82）。
`pathText` 把泛型打成 `<...>`；`constText` 还原取负/括号。

**D46 `parseSource`（frontend.cpp:9-51）**
listener 挂 lexer+parser → crate() → token 扫描（五种类型）→ ok=errors.empty() →
ok 才建 AST（any_cast/static_cast）→ 返回。时序细节见 R20。

**D47 `main`（main.cpp:25-75）**
参数解析、读文件、parseSource、dump、退出码。错误打印只在 dump 分支（Q64）。

**D48 `compiler/Makefile`**
三组源 → `build/**.o`；无头依赖（Q73）；`selftest` 依赖 `rxc`。

---

## 第 5 章 现场挑刺题 / AI 鉴定题（C1–C30）

> 这类题的共同套路：**删一行 / 改一行 / 找 bug / 加功能**。答题格式：先给结论，再给证据
> （文件行号/文法规则/实测），最后给修法。

**C1 把 `anyPtr` 的 `dynamic_cast` 换成 `static_cast` 会怎样？**
类型不匹配时从"可控报错"变成 UB（错树或崩溃）；dynamic_cast 是最后防线。

**C2 删掉 `anyPtr` 里失败时的 `delete raw` 会怎样？**
抛异常前泄漏该节点（子节点随之泄漏）；现写法保证所有权不成孤儿。

**C3 删掉 frontend 的非法 token 扫描会怎样？**
`'break`、`12i64`、未闭合块注释等若被解析器恢复/接受，就会错误放行；
77 个 parser/reject 用例是回归网。

**C4 去掉 `removeErrorListeners()` 会怎样？**
ANTLR 默认 ConsoleErrorListener 会往 stderr 打一份（格式 `line x:y ...`），
与我们的错误格式重复；不影响退出码。

**C5 `span(op)` 改成 `span(ctx)`（assignment）有什么差别？**
只影响节点 span 覆盖范围（诊断指向），功能无差；建议全项目统一约定并写注释。

**C6 删掉 `visitClosedCastExpression` 的 null 检查会怎样？**
第一个备选（无 cast 的 `unaryExpression`）走到 `ctx->closedCastType()->accept` → 空指针解引用崩溃。

**C7 `visitIfExpression` 的 `size()>1` 能换成 `ctx->blockExpression(1)!=nullptr` 吗？**
可以：`getRuleContext(i)` 越界返回 nullptr（ParserRuleContext.h:96-110）。但语义上
"有第二个 block"就是 size>1，现写法更直白。

**C8 `visitNonBlockPrimary` 最后一行三元删掉会怎样？**
`()` 和 `(e)` 两个输入没有 return → 生成的流程走到函数尾，返回值是空 any →
上层 anyPtr 抛 bad_any_cast（P6 陷阱）。注意 C++ 里非 void 函数缺 return 是 UB，
但这里分支覆盖由文法保证，删掉反而暴露缺陷。

**C9 把 `Block::tail` 也塞进 stmts 会怎样？**
块值语义丢失（所有块都变 unit），且无法区分 `{x}` 与 `{x;}` 的语义差异（后者本来就在 stmts）。

**C10 `BoolLit(ctx->TRUE()!=nullptr)` 改用 `FALSE()` 判会怎样？**
真假反转（TRUE 输入落 false 分支等）——这是依赖"else 只剩 FALSE"的写法。

**C11 `fold` 的 `i=2` 改成 `i=1` 会怎样？**
会把运算符 context 当表达式 accept → `visitShiftRight/…` 之类的 token/规则 context
没有对应类型 → anyPtr dynamic_cast 失败 → bad_cast。**这题用来证明你理解 children 布局。**

**C12 `foldShift` 里不判 `ShiftRightContext`，一律 SHL 会怎样？**
`a >> b` 会被建错成 SHL。`shiftRight` 是规则 context（GT GT_SECOND 两 token），
不能用终结符判断。

**C13 把 `visitConstValue` 的 NegConst 分支挪到最前面会怎样？**
没有影响——文法备选互斥，`magnitude()!=nullptr` 只在 `MINUS magnitude` 备选成立，
但可读性差；说明你理解备选互斥而不用防御性顺序。

**C14 `usePath` 里把 `getText()` 换成 `identifier()->getText()` 会怎样？**
`use self::x;`/`use crate::x;`/`use super::x;` 时 `identifier()` 为 null → 崩溃。
usePathSegment 允许 self/super/crate（Parser.g4:32-34），必须用 getText。

**C15 加一个 derive 名字（比如 `Debug`）要改哪些？**
Lexer.g4 加 `DEBUG: 'Debug';` 与 AFTER_GT/AFTER_SECOND_GT 两个模式的别名；
Parser.g4 的 `deriveName` 加备选、`identifier` 加备选；跑 gen-parser.sh；builder/dumper 不用改
（derive 只存文本）。**这题证明你知道生成代码的工作流。**

**C16 加一个一元运算符 `~` 要改哪些？**
Lexer 加 token（+两个 mode 的别名若需要）、Parser 的 `unaryOperator`；
ast.hpp 的 `UnOp` 加值；builder.cpp `unOp` 加分支；dumper.cpp names 数组同步；
语法层测试（parser/reject 不该受影响）。

**C17 加一个 AST 节点要改哪些？**
ast.hpp：NodeKind + 结构体 + 构造函数写死 kind；builder 在建它的地方 makeAny；
dumper 加 case（否则 default `<node>`）；后续 sema 处理。

**C18 修 0.1（分号位）的最小改动？** 见第 8 章 8.1。

**C19 修 0.2（双引号）的最小改动？** 见第 8 章 8.2。

**C20 `x > > y`（>与>之间空格）会怎样？** 实测拒绝：
GT + GT 两 token 不能组成 shiftRight（那是 GT GT_SECOND），比较层 GT 后 rhs 不能以 `>` 开头。

**C21 `use ::*;` 与 `use *;` AST 相同，有问题吗？**
use 在语义层被忽略，无影响；若以后要保真，需要额外标志（如 leadingPathSep）。

**C22 `Vec` 与 `Vec<>` 不可区分，有问题吗？**
Rx 不使用空泛型实参列表语义；语义阶段按无实参处理即可（需要时加标志）。

**C23 为什么 `a & &b` 不是 `a && b`？**
词法最大匹配：`&b` 前的单个 `&` 后跟空格 → AMP；`&&` 必须是紧邻两字符。
实测 `a & &b` = BITAND(a, REF(b))；`a && b` = ANDAND(a, b)。

**C24 `(if true {1} else {2}) + 1` 能解析吗？**
能：括号里是完整 expression（恢复普通表达式上下文），`+1` 在括号外；
对比 `if true {1} else {2} - 1`（语句位置 if 立即结束，`-1` 是下一条语句）。

**C25 为什么 `if true {} else {} -1;` 里 `-1` 是独立语句？**
statementPostfixExpression 对块状表达式只允许 `dotSuffix` 续；`-` 不在其中 →
if 语句结束；`-1;` 是下一个表达式语句。spec statements.html 的例子。

**C26 `loop { break 1 }` 在 `let x = …;` 里建什么树？**
LetStmt(init=Loop(Block(stmts=[ExprStmt(Break(IntLit 1))])))。break 值决定 loop 的结果，
语义阶段做类型统一。

**C27 `-2147483648i32` 两种上下文。**
表达式：Unary(NEG, IntLit "2147483648i32")；常量：NegConst(IntConst "2147483648i32")。
语义阶段对"负号+幅值"整体检查 i32 范围。

**C28 `*p = 1;` 的 lhs 是 Unary(DEREF, p)，语义阶段怎么判 place？**
Assign.lhs 任意表达式，sema 判别 place（变量/解引用/字段/索引/括号 place）；
`1 = 2` 的 lhs 是 IntLit → 报错。

**C29 现场解释这行：`acc = std::make_unique<ast::Binary>(op, std::move(acc), expr(kids[i]), span(ctx));`**
`std::move(acc)` 把当前累积树的所有权转给新 Binary；RHS 全求值后赋值回 acc；
`expr(kids[i])` 递归建右侧子树；参数求值顺序未指定但互不影响（无状态）；
span 用整条链（Q30 的约定问题）。

**C30 现场解释这行：`for (const auto& t : tokens.getTokens()) { ... }`**
`getTokens()` 返回按序号排列的 `vector<Token*>`（含 HIDDEN），遍历找五种非法类型；
时序上必须在 parse 之后（R20）。`t` 是指针副本，`t->getType()` 安全。

---

## 第 6 章 走查模拟（给输入，说树）

> 已实测的标 ✅；其余为按文法推断，现场可立刻用 `--dump-ast` 验证。

| 输入 | 预期 AST（简写） | 验证 |
| --- | --- | --- |
| `a = b = c` | `Assign(=, a, Assign(=, b, c))` | ✅ |
| `a + b * c - d` | `SUB(ADD(a, MUL(b,c)), d)` | 推断 |
| `a >> 2 >> 3` | `SHR(SHR(a,2),3)` | ✅ |
| `a as u32 >> 2` | `SHR(Cast(a,u32), 2)` | ✅ |
| `a >= b` | `GE(a,b)`（GT GE_EQ 还原） | ✅ |
| `a >>= 1` | `Assign(SHR, a, 1)` | ✅ |
| `true && false` | `ANDAND(true,false)` | ✅ |
| `a & &b` | `BITAND(a, REF(b))` | ✅ |
| `&&mut x`（类型 `&&mut i32`） | `RefType(depth=2, mut=true)` | ✅ |
| `x.f::<i32>(1)` | `MethodCall(receiver=x, name=f, turbofish=[TypeArg i32], args=[1])` | ✅ |
| `(f)(1)` | `Call(Path f, [1])`（括号丢） | ✅ |
| `[0; N]` | `ArrayRepeat(IntLit 0, PathConst N)` | 推断 |
| `S {}` | `StructExpr(S, fields=[])` | 推断 |
| `-2147483648i32`（表达式） | `Unary(NEG, IntLit "2147483648i32")` | ✅ |
| `fn a(){ if true {1} else {2} }` | `Block(stmts=[ExprStmt(If)], tail=null)` | ✅（探针） |
| `fn c(){ 1 }` | `Block(stmts=[], tail=IntLit 1)` | ✅（探针） |

---

## 第 7 章 实测记录（可复现）

| 验证 | 结果 |
| --- | --- |
| `make -C compiler && ./scripts/selftest.sh` | `self-test: 146 passed, 0 failed` |
| reject 样例 exit code | 1 |
| acc 样例 exit code | 0 |
| usage（无参数） | 2 |
| `a == b == c` | 语法错误（reject） |
| `let v: Vec<Vec<i32>> = Vec::new();` / `…>>= …` | 接受（组合标点还原正确） |
| `x > > y` / `a > = b` | 拒绝 |
| `Vec<'_>` dump | `type Vec<''_>`（0.2 bug） |
| 尾表达式探针（a/b/c/d/e 五函数） | a、b 完全相同；c 有 tail；d、e 无 tail（0.1） |
| `if S { x: 1 } {}` | 语法错误；括号版接受 |
| `use a::{b::*, c as d, e::{f,g}}; use *;` | 接受 |
| `loop { break 3; }` | `Break(IntLit 3)` |

---

## 第 8 章 已知问题与修复方案

### 8.1 分号位丢失（0.1，最重要）

**方案 A（推荐）**：`ExprStmt` 加 `bool hasSemi`（默认 false）：
- `visitStatement` 的 `expressionWithBlock` 分支：`hasSemi = ctx->SEMI() != nullptr`；
- `statementExpression` 分支：`hasSemi = true`（该备选分号强制）；
- 语义阶段：块内最后一条无分号且是块状的 ExprStmt → 按尾表达式处理（任意类型）；
  中间无分号块状语句 → 类型必须 unit 或 diverge；带分号 → 丢弃值。
- 优点：信息完整、AST 不掺语义；改动 3 处。

**方案 B**：`visitBlockExpression` 里把"末尾无分号的 expressionWithBlock 语句"move 进 tail：
- 需要能看出末语句来源；可在 `visitStatement` 给 ExprStmt 临时标记，或让 `ExprStmt` 额外存
  `bool blockLike`（因为 kind 只看得到 ExprStmt 的外壳，`expr` 的 kind 是 If/Loop/While/Block）。
- 优点：AST 直接对应语义；缺点：丢掉了"语法上是语句"的事实（对回显不友好）。

**验证**：改完用第 7 章的尾表达式探针 + 官方 `never-and-tail/acc-both-parser-representations…`。

### 8.2 LifetimeArg 双引号（0.2）
`dumper.cpp:82`：`return "'" + name;` → `return name;`（builder 存的名字已含 `'`）；
或 builder.cpp:457 存名字时 `substr(1)` 并同步 dumper/注释。二选一，别两边都动。
验证：`Vec<'_>` dump 应为 `Vec<'_>`。

### 8.3 次级问题（说得出即可，改不改看时间）
1. `main.cpp:57-64`：错误信息只在 `--dump-ast` 时打印 → 建议默认打到 stderr。
2. `compiler/Makefile`：无头依赖 → `-MMD -MP` + `-include $(DEPS)`；顺带 `-Wall -Wextra`。
3. CI/`make test` 无 FILTER → codegen 用例必失败（test.py 只认 0/1）→
   CI 改 `make test FILTER=official:semantic`（或等 M3）。
4. `config.mk:3` 注释「Java 21 + ANTLR」过时 → 改 C++。
5. `visitPostfixSuffix` 死代码 → 删除或注释说明。
6. dumper 保真：`LetStmt`/`ValueParam` 不打印 `mut`；stmts 与 tail 看不出区别 → 调试体验差。
7. `anyPtr` 抛 `std::bad_cast` 无人接 → 换自定义异常或 `assert`，语义更清楚。
8. `makeAny` 的 `new` 与 `std::any` 构造之间理论上有一个 bad_alloc 泄漏窗口（可忽略/可修）。
9. `astcopy.hpp` 与 `ast.hpp` 手工同步风险 → 每次改 AST 记得同步（或干脆删掉）。

---

## 第 9 章 演示与验证命令

```sh
# 构建 + 自测（必演示）
make -C compiler
make -C compiler selftest                 # 期望 146/146

# 单文件：看 AST
cat > /tmp/demo.rx <<'EOF'
fn main() -> i32 {
    let mut a: i32 = 1;
    a = a + 2 * 3;
    a >>= 1;
    if a >= 0 && a < 10 { a } else { 0 }
}
EOF
./compiler/rxc --dump-ast /tmp/demo.rx

# 拒绝路径（exit 1）
printf 'fn main() { let x = ; }\n' > /tmp/bad.rx
./compiler/rxc --stage parse /tmp/bad.rx; echo "exit=$?"

# 官方测试（只跑 semantic，注意 167 个 rej 现在会 fail）
make test FILTER=official:semantic

# 尾表达式探针（0.1 演示/修复后对比）
printf 'fn a() -> i32 { if true { 1 } else { 2 } }\nfn c() -> i32 { 1 }\n' > /tmp/tail.rx
./compiler/rxc --dump-ast /tmp/tail.rx
```

---

## 第 10 章 一页速记（CR 前半小时看这个）

1. 流水线：ANTLRInputStream → RxLexer(3 modes) → CommonTokenStream(惰性) → RxParser::crate()
   → ErrorListener → 非法 token 扫描 → AstBuilder(visitor, std::any 装 Node*) → Crate(unique_ptr)。
2. 有错即拒绝：`result.ok = listener.errors.empty()`；解析完成 ≠ 无错（DefaultErrorStrategy 会恢复）。
3. 解析树归 Parser 的 `_tracker` 所有，Parser 析构时释放；AST 全拷贝（string/int）。
4. `std::any` 装不了 unique_ptr → `makeAny`/`anyOfPtr` 装箱裸指针，`anyPtr` 取出 + dynamic_cast 校验。
5. visitor 默认 `visitChildren` 返回**最后一个孩子**的结果 → 必须覆盖所有被 accept 的规则。
6. 组合标点：`>=`=GT GE_EQ、`>>`=GT GT_SECOND、`>>=`=GT GT_SECOND SHR_EQ、泛型后的 `=`=GE_EQ/SHR_EQ；
   还原在 compOp/assignOp/foldShift。
7. `fold` i=2（e op e），`foldShift` i=1（e op e …尾），`foldCast` i=2（AS 链），
   `foldMixed` 用 dynamic_cast 判 additive/multiplicative。
8. 赋值右结合靠文法右递归；比较不可结合；`a == b == c` 拒绝。
9. `&&` 是单 token；`a && b` 逻辑与、`&&x` 引用、`a & &b` 位与+引用。
10. 条件里禁裸结构体（`if x {}` 的 `{}` 是 then）；括号可破。
11. 块尾：`statementExpression` 进 tail；块状表达式结尾走 statement（**分号位丢失 = 0.1**）。
12. `ExprStmt` 分号位是语义阶段实现尾表达式的必需品（修法见 8.1）。
13. LifetimeArg 名字含 `'`，dumper 再加 `'` → `''_`（0.2）。
14. `-2147483648i32`：表达式 Unary(NEG)，常量 NegConst；字面量保留原文给语义层。
15. `RefType.depth/mut_`：`&&mut T` 与 `&mut &T` 形状可区分；生命周期/where/use 丢弃（LifetimeArg 仅占位）。
16. span 1 基；endCol 有公式近似；多行 token/EOF 有偏差（诊断用，够用）。
17. 退出码 0/1/2；test.py 只认 0/1；codegen 阶段 exit 2 → CI 无 FILTER 会红。
18. 146 = 77 reject + 69 accept；parser/accept 是片段不适用；rej-* 属 M2。
19. 改 g4 → gen-parser.sh（sed 改名、先 Lexer 后 Parser、-lib、-visitor）；生成物入库。
20. Makefile 没有头依赖；只改 ast.hpp 可能不重编——现场改代码前先 `make clean` 或 `touch` 相关 cpp。
21. 开发史五个可讲的坑：PDF 提取（pypdf→pymupdf）、ANTLR 两坑（先 Lexer 后 Parser/-lib；Java 循环继承→sed 改名）、
    std::any move-only→裸指针通道、单值/列表 getter 差异（用 index/size）、
    unary 四变体漏 postfix 分支导致空指针、Make 变量立即求值。
22. 结尾一句话：**「AST 是规范化的语义载体，解析树的歧义与已丢弃语法在 builder 处消失；
    目前已知两个待修点（分号位、dump 引号），修复方案已经明确。」**

