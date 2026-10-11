# Rx 编译器项目总体规划

> 依据：`计算机系统课程设计_编译器_指导手册(1).pdf`（指导手册）、
> [Rx Compiler Specification](https://acmclasscourse-2025.github.io/rx-compiler-specification/)（语言规范）、
> 本仓库模板 `README-ZH.md`、`grammar/*.g4` 与 `tests/official`（官方测试）。

## 1. 项目概述

为 Rx 语言（Rust 2021 的一个子集）编写一个编译器，将 `.rx` 源文件编译为
RV32IM 汇编，在 REIMU 模拟器中运行并通过官方测试。

指导手册把编译流程划分为六个阶段，并对应三个作业阶段：

| 指导手册阶段 | 内容 | 作业阶段 |
| --- | --- | --- |
| 1. 词法分析 | 源代码 → 词素流 | 语义检查阶段（本阶段目标） |
| 2. 句法分析 | 词素流 → 解析树 → **抽象语法树 (AST)** | 语义检查阶段（本阶段目标） |
| 3. 语义分析 | 符号表、作用域、类型检查、名称解析 | 语义检查阶段（下一里程碑） |
| 4. 中间表示 | AST → LLVM IR（文本形式，可用 clang 校验） | 目标代码生成阶段 |
| 5. 代码优化 | 活跃分析、Mem2Reg、寄存器分配、常量传播 | 寄存器分配阶段 |
| 6. 代码生成 | IR → RV32IM 汇编（指令选择） | 目标代码生成阶段 |

依据语言规范：**必须使用 LLVM IR 作为中间表示并支持以文本形式输出**，用于配合
clang 生成 RV32IM 汇编（见 `config.mk` 中的 `CODEGEN` 注释模板）。

**当前进度**：第 1、2 阶段完成（词法/语法分析 + AST 构建）；第 3 阶段（语义检查）为
下一步工作。`--stage parse` 与 `--stage semantic`（暂只做语法检查）已接入测试框架。

## 2. 语言与工具链选型

**实现语言：C++17（g++ 13，编译器自研部分），前端使用 ANTLR 4.13.2 C++ target。**

理由：

1. **ANTLR 是官方推荐的路线**：指导手册第 2 章以 ANTLR 为例（Yx 编译器即如此实现）；
   仓库提供的 `grammar/Lexer.g4`、`grammar/Parser.g4` 是纯 ANTLR 4.13.2 文法
   （无目标语言相关代码），可直接生成 C++ 词法/语法分析器。
2. **环境可用性**：本机 WSL 自带 g++ 13.3 / cmake / make，无需任何系统级安装；
   GitHub CI（ubuntu-24.04）自带完整 GCC 工具链。
3. **性能与后续阶段**：C++ 编译的 `rxc` 单次运行远快于 JVM 启动（实测官方 semantic
   全量测试 7.8s vs Java 版 49.5s）；后续语义检查与代码生成阶段直接在 AST 上工作，
   无需跨语言。
4. **无外部运行时依赖**：ANTLR 4.13.2 C++ runtime 源码已内置（`compiler/vendor/`，
   BSD-3 许可），构建只需要 g++ + make，不需要 Java。

备选方案（供参考）：

- Java + ANTLR（初版实现即此方案，后按需求迁移至 C++）：迭代快、类型安全，但评测
  机需要 JDK、每次运行有 JVM 启动开销。
- Rust（手写递归下降或 antlr4rust）：性能最好、与模板 `crates/rx` 一致，但需安装
  rustup、antlr4rust 目标不够成熟、手写移植整套 g4（含 `>` 词法模式）工作量大。
- Python + ANTLR：迭代最快，但编译速度慢、评测机支持需向助教确认。

**构建产物**：单二进制 `compiler/rxc`（由 `compiler/Makefile` 用 g++ 编译生成），
`config.mk` 中的 `SEMANTIC`/`CODEGEN` 通过它调用编译器。构建无需 Java；仅当修改
g4 文法后重新生成解析器时才需要 Java 运行 ANTLR 工具（`compiler/scripts/gen-parser.sh`）。

## 3. 目录与文件规划

```
rx-compiler/
├── PLAN.md                  # 本文档：总体规划
├── README.md                # 项目说明（待替换模板说明）
├── Makefile                 # 测试入口（模板自带，无需修改）
├── config.mk                # 已改为调用我们自己的编译器
├── grammar/                 # 官方提供的 ANTLR 文法（不改动）
│   ├── Lexer.g4
│   └── Parser.g4
├── compiler/                # 我们的编译器（C++17）
│   ├── Makefile             # 编译 runtime + 生成代码 + 源码 → rxc 二进制
│   ├── lib/                 # ANTLR 工具 jar（仅 gen-parser.sh 用，自动下载）
│   ├── vendor/antlr4-runtime/  # ANTLR4 C++ runtime 源码（4.13.2，BSD-3）
│   ├── gen/rx/frontend/     # ANTLR 生成的 C++ Lexer/Parser/Visitor（入库）
│   ├── scripts/
│   │   ├── gen-parser.sh    # 修改 g4 后重新生成解析器（需 java）
│   │   └── selftest.sh      # 解析自测（146 用例）
│   └── src/
│       ├── main.cpp                # 命令行入口（--stage、--dump-ast）
│       └── rx/
│           ├── ast.hpp             # 全部 AST 节点 + Span + 运算符枚举
│           ├── builder.hpp/.cpp    # AstBuilder：解析树 → AST
│           ├── dumper.hpp/.cpp     # AST 调试打印（--dump-ast）
│           └── frontend.hpp/.cpp   # ErrorListener + 词法/语法/非法 token 检查
├── scripts/
│   ├── test.py               # 官方测试运行器（模板自带）
│   └── strip_asm_debug.py    # 模板自带
├── tests/
│   ├── official/             # 官方测试（git 子模块，已初始化）
│   └── custom/               # 自定义测试
└── crates/rx, vendor/REIMU   # 模板辅助代码（Rust 参考运行时）/模拟器子模块
```

## 4. 编译流水线与文件职责

```
源文件 .rx
  │  Lexer.g4（ANTLR 生成 RxLexer.cpp/h）        ← 阶段1 词法分析
  ▼
TokenStream ── ErrorListener（INVALID_* / ERROR_CHAR / 词法语法错误 → 拒绝）
  │  Parser.g4（ANTLR 生成 RxParser.cpp/h）      ← 阶段2 语法分析（解析树）
  ▼
ParseTree ── AstBuilder（Visitor）───────────→ AST      ← 阶段2 抽象语法树
  │
  ▼（下一步）
SemanticChecker：符号收集 → 作用域树 → 类型推断/检查 → break/continue 控制流检查
  ▼（后续）
IrGenerator：AST → LLVM IR 文本 → clang → RV32IM 汇编（config.mk 模板）
  ▼（后续）
优化器：活跃分析、Mem2Reg、寄存器分配（图染色/线性扫描）、SCCP
```

各文件职责：

- `ast.hpp`：`Node` 基类（含 `NodeKind` 判别枚举 + `Span` 位置）与全部节点结构体：
  项级节点（`Crate`、`UseDecl`、`Function`、`StructDef`、`ConstItem`、`ImplBlock`
  及参数/字段/derive 等）、类型引用（单元/括号/路径/引用/数组）、常量值、语句与
  全部表达式；子节点用 `std::unique_ptr` 持有所有权。
- `builder.hpp/.cpp`：`AstBuilder` 继承 ANTLR `RxParserBaseVisitor`，递归遍历解析树
  构建 AST（对应指导手册 2.4.2 的 ASTBuilder）。
- `dumper.hpp/.cpp`：`AstDumper` 缩进打印 AST，调试与验收用。
- `frontend.hpp/.cpp`：`ErrorListener`（收集词法/语法错误）+ `parseSource()`
  （词法 → 语法 → 非法 token 检查 → AST）。
- `main.cpp`：读取源文件 → 构建 AST → 按 `--stage` 输出结果；退出码 0=接受、
  1=拒绝（与 `manifest.json` 的 `compilation_success` 对应）。
- `config.mk`：`BUILD`/`SEMANTIC`/`CODEGEN` 指向我们的编译器。

## 5. AST 设计要点（依据指导手册 2.4 与规范）

1. 每个节点继承手册中的 ASTNode 思想：带 `Span`（源码位置）。
2. C++ 实现：基类 `Node` 携带 `NodeKind` 枚举 + `Span`，具体节点为带显式构造函数的
   结构体，子节点用 `std::unique_ptr` 持有；遍历时按 `NodeKind` switch + `static_cast`
   分发（与手册的抽象类 + accept/visitor 模式等价）。
3. **规范化（canonicalization）**：g4 中为消除 `>` 词法歧义而设的
   `closed*` / `condition*` / `statement*` 三族规则在 AST 中折叠为同一节点类型
   （如所有二元运算都是 `Binary(op, lhs, rhs)`），解析期歧义不进入 AST。
4. **解析后即丢弃的语法**（规范 "Syntax that may be discarded after parsing"）：
   - `use` 声明：解析并保留最小表示（`UseDecl`），语义阶段直接忽略；
   - 生命周期语法：`genericParams` 仅含生命周期参数、引用上的生命周期标注、
     `where` 子句——解析时校验语法，不存入 AST（类型引用中的 `&`/`&mut` 必须保留）。
5. 词法组合标点的上下文拆解：`>>`、`>=`、`>>=` 在比较/移位/赋值上下文中分别还原为
   移位右移 `SHR`、比较 `GT/GE`、复合赋值 `SHREQ` 等规范运算符。
6. 运算符优先级（低→高，与 g4 一致）：赋值 → `||` → `&&` → 比较 → `|` → `^` → `&`
   → 移位 → 加减 → 乘除模 → cast → 一元 → 后缀（调用/索引/字段）→ 基本。

## 6. 里程碑与后续工作

| 里程碑 | 内容 | 状态 |
| --- | --- | --- |
| M1 词法+语法+AST | ANTLR 生成 + AST 构建 + `--stage parse` | ✅ 已完成 |
| M2 语义检查 | 符号表/作用域树/符号收集（前向引用）、类型推断与检查、重名/未定义、break/continue 控制流、main 签名、保护名、整数字面量范围等 | ⬜ 下一步 |
| M3 IR 生成 | AST → LLVM IR 15 文本（alloca/store/load 朴素策略），clang → RV32IM 汇编，REIMU 运行 | ⬜ |
| M4 优化 | 基本块/CFG、活跃分析、Mem2Reg(SSA/phi)、图染色或线性扫描寄存器分配、SCCP | ⬜ |

语义检查应逐类落实规范《Language scope and test guarantees》中的编译错误分类；
所有 `rej-*` 语义用例必须退出码 1 拒绝，`acc-*` 必须退出码 0。

## 7. 构建与测试

```sh
# 构建编译器（g++ + make，无需 Java；首次构建会编译 vendored 的 ANTLR runtime）
make -C compiler

# 运行官方测试（本阶段以 semantic 测试为目标）
make test FILTER=official:semantic
make test FILTER=official:codegen        # M3 完成后

# 单独运行编译器（解析单个文件并打印 AST）
./compiler/rxc --stage semantic --dump-ast <file.rx>

# 修改 grammar/*.g4 后重新生成解析器（需要 java 运行 ANTLR 工具，jar 自动下载）
compiler/scripts/gen-parser.sh
```

`make test` 官方运行器默认跳过 `lex`/`parse` 类型用例（g4 由官方提供）；我们可用
`compiler/Makefile` 中的 `selftest` 目标对 `tests/official/parser/reject` 与
`tests/official/semantic/*/acc-*.rx` 全部用例做解析验收（当前 146 用例）。

## 8. 环境说明

- WSL Ubuntu 24.04：g++ 13.3 / cmake / make 系统自带，构建零额外依赖。
- ANTLR 4.13.2 C++ runtime 源码内置于 `compiler/vendor/antlr4-runtime`（BSD-3 许可，
  取自官方仓库 tag 4.13.2）。
- ANTLR 工具 jar（仅重新生成解析器时需要）位于 `compiler/lib/`，缺失时
  `gen-parser.sh` 自动从 Maven Central 下载。
- REIMU 子模块与官方测试子模块已 `git submodule update --init --recursive`。
- 代码生成阶段需要 xmake + C++23 编译器编译 REIMU，以及 clang（IR→汇编）。

## 9. 当前验证结果（M1：词法+语法+AST）

| 验证集 | 结果 | 说明 |
| --- | --- | --- |
| `tests/official/parser/reject/*.rx`（77 个） | 77/77 拒绝 ✓ | 语法错误的负面用例全部以退出码 1 拒绝 |
| `tests/official/semantic/*/acc-*.rx`（69 个） | 69/69 接受 ✓ | 全部合法 Rx 程序解析并成功构建 AST |
| `tests/official/parser/accept/*.rx` | 不适用 | 为 rust-analyzer 上游片段（如 `f`、`x.foo`），非完整 crate |
| `tests/official/semantic/*/rej-*.rx`（167 个） | 待 M2 | 因语义原因（类型/名称解析/可变性等）拒绝，属语义检查里程碑 |
| `make test FILTER=official:semantic` | 69 通过 / 167 待语义检查 | 已接入官方测试运行器 |

`make -C compiler selftest` 可随时复验（当前 146/146 通过）。
