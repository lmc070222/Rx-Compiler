# describe.md — 本次工作过程记录

按时间顺序记录本次会话中完成的工作：阅读指导手册与项目资料、确定技术路线、
创建项目文件、完成语法树（AST）构建、并接入官方测试框架。

---

## 1. 阅读指导手册

1. 尝试直接读取 `计算机系统课程设计_编译器_指导手册(1).pdf`，但当前模型不支持直接
   解析 PDF 内容。
2. 改用命令行方式提取 PDF 文本：
   - 先尝试 `pdftotext`（未安装）；
   - 用 WSL 的 Python 3.12 建虚拟环境 `/tmp/pdfenv`，安装 `pypdf` 提取，但 CJK 字体
     （CFF Type1）解码乱码；
   - 补装 `fontTools` 仍乱码，最终安装 `pymupdf`（fitz）成功提取出完整的 49 页中文
     手册，保存为 `/tmp/manual2.txt` 并通读全文。
3. 手册要点：编译流程六阶段（词法分析 → 句法分析/AST → 语义分析 → 中间表示 →
   优化 → 代码生成），作业分三阶段（语义检查 / 目标代码生成 / 寄存器分配）；
   手册第 2 章以 Java + ANTLR 为例讲解 g4 文法、AST 节点设计（ASTNode 基类、
   Stmt/Expr 抽象类、带位置信息）与 ASTBuilder（继承 BaseVisitor 递归构建）。

## 2. 阅读项目模板

1. 阅读 `README-ZH.md`、`README-EN.md`：Rx 编译器模板（ACMClassCourse-2025），
   目标平台 RV32IM，模拟器 REIMU，测试由 `Makefile` + `config.mk` 驱动。
2. 阅读 `grammar/Lexer.g4`（316 行）与 `grammar/Parser.g4`（697 行）：官方提供的
   纯 ANTLR 4.13.2 文法；词法用 `AFTER_GT`/`AFTER_SECOND_GT` 两个模式拆分
   `>`/`>=`/`>>`/`>>=` 组合标点，语法用 `closed*`/`condition*`/`statement*`
   三族规则消除歧义。
3. 阅读 `config.mk`、`Makefile`、`scripts/test.py`、`.github/workflows/test.yml`、
   `crates/rx/*`（模板自带的 Rust 参考运行时辅助代码）。

## 3. 获取官方测试与语言规范

1. 执行 `git submodule update --init --recursive`，拉取 `tests/official`
   （官方测试用例）与 `vendor/REIMU`（模拟器）子模块。（`spec` 子模块在本次
   检出的仓库中不存在。）
2. 查看 `tests/official`：`manifest.schema.json` 定义测试格式
   （source/stage/compilation_success/io），目录含 `lexer`、`parser`、`semantic`、
   `codegen`、`optimization` 五类用例。
3. 在线抓取 Rx 语言规范（rx-compiler-specification）关键页面：总览、语法约定、
   语言范围与测试保证（undefined-behavior），确认：必须输出 LLVM IR 文本、
   生命周期与 use 声明解析后可丢弃、`>>/>=/>>=` 为上下文拆解的组合标点等。

## 4. 环境侦察与工具准备

1. 检查 WSL 环境：有 JRE 21（`/usr/lib/jvm/java-21-openjdk-amd64`）、Python 3.12、
   make；**没有** javac（JDK）、没有 Rust 工具链、没有 xmake；
   `sudo` 需要密码无法使用。
2. 因无 JDK，下载用户级工具（不修改系统）：
   - Temurin JDK 21 解压到 `~/jdks/jdk-21.0.12.1+1`（`javac` 可用）；
   - ANTLR 4.13.2 complete jar 下载到 `/tmp` 后复制为
     `compiler/lib/antlr-4.13.2-complete.jar`。

## 5. 技术选型（写入 PLAN.md）

综合判断：**实现语言 Java 21，前端用 ANTLR 4.13.2**。理由：手册官方路线即
Java+ANTLR；g4 为纯 ANTLR 文法可直接生成分析器；本机与 CI（ubuntu-24.04）
都有 Java；`javac + Makefile` 构建最简单，无需 Maven/Gradle。

## 6. 编写总体规划文档 PLAN.md

创建 `PLAN.md`，包含：项目概述、六阶段流水线与三作业阶段映射、语言与工具链
选型及备选方案、目录与文件规划、各文件职责、AST 设计要点（规范化折叠、解析后
丢弃语法、组合标点还原、优先级表）、里程碑（M1 词法+语法+AST / M2 语义检查 /
M3 IR 生成 / M4 优化）、构建与测试指南、环境说明、当前验证结果。

## 7. 搭建编译器目录并生成 ANTLR 解析器

1. 创建 `compiler/`（`lib/`、`gen/`、`src/rx/{ast,frontend}`、`scripts/`）。
2. 用 ANTLR 工具从 g4 生成代码时遇到两个问题并解决：
   - 同时生成两个 g4 时报 `cannot find tokens file` → 改为先生成 Lexer、再带
     `-lib` 生成 Parser；
   - 生成的 `class Parser extends Parser` 与运行时基类**循环继承**（javac 报错）
     → 在 Makefile 里用 `sed` 把文法名改为 `RxLexer`/`RxParser`
     （`tokenVocab=Lexer` 同步改为 `RxLexer`）再生成，原 g4 文件保持不动。

## 8. 定义 AST 节点类型

按指导手册 2.4 的 AST 设计思想，用 Java 21 `sealed interface + record` 实现：

- `Span.java`：源码位置（起止行列）。
- `Node.java`：所有 AST 节点的公共密封接口。
- `Items.java`：`Crate`、`UseDecl`/`UseTree`（解析后丢弃）、`Function`、
  `Param`（ValueParam/SelfParam）、`StructDef`（含 derive 列表）、`Field`、
  `ConstItem`、`ImplBlock`/`ImplItem`。
- `Types.java`：`TypeRef`（Unit/Paren/Path/Ref/Array，引用保留深度与 mut）、
  `TypePath`/`TypePathSegment`（含泛型实参）、`GenericArg`（生命周期/类型）、
  `ConstValue`（整数字面量保留原文、布尔、路径、取负、括号）。
- `Exprs.java`：`Binding`、`Stmt`（空语句/let/表达式语句）、`Expr`（字面量、
  路径、结构体构造、数组、单元、一元/二元/赋值/转型、调用/方法调用/字段/索引、
  if/loop/while/break/continue/return/block），以及 `UnOp`/`BinOp`/`AssignOp`
  枚举。

## 9. 实现 ASTBuilder（解析树 → AST）

编写 `AstBuilder.java`（继承 `RxParserBaseVisitor<Node>`），递归遍历解析树：

- 工具方法：`span()` 计算位置、`expr()`/`stmt()`/`type()` 类型化访问、
  `fold()`（统一二元运算左折叠）、`foldShift()`（`<<`/`>>` 混合）、
  `foldMixed()`（加/减、乘/除/模混合）、`foldCast()`（as 链）、
  `assignment()`/`comparison()`/`unary()` 等共享助手。
- 规范化：`closed*`/`condition*`/`statement*` 三族规则全部折叠为同一套规范节点；
  组合标点还原（`GT GE_EQ`→`>=`、`GT_SECOND SHR_EQ`→`>>=`、`equalsSign` 的
  `GE_EQ`/`SHR_EQ`→`=`、`shiftRight`→`>>` 等）；
  生命周期与 where 子句解析后不进入 AST；use 声明保留最小表示。
- 后缀链构建（调用/索引/方法/字段的递归 applySuffix）。

## 10. 前端驱动、错误处理、AST 打印与 CLI

- `ErrorListener.java`：收集词法/语法错误（有错即拒绝）。
- `Frontend.java`：词法 → 语法 → AST 的驱动；除 ANTLR 错误外，额外拒绝
  `INVALID_LIFETIME`/`INVALID_CHARACTER_LITERAL`/`INVALID_NUMBER`/
  `ERROR_CHAR`/`UNTERMINATED_BLOCK_COMMENT` 非法 token（即使解析器能恢复）。
- `AstDumper.java`：`--dump-ast` 缩进打印整棵树，调试与验收用。
- `Main.java`：命令行入口，`--stage parse|semantic|codegen`（codegen 未实现，
  退出码 2），`-o` 占位兼容，退出码 0=接受 / 1=拒绝（对应
  `compilation_success`）。

## 11. 构建系统与测试接入

- `compiler/Makefile`：JDK 自动发现（PATH 或 `~/jdks/jdk-21*`）、ANTLR jar
  缺失时自动下载、sed 改名生成解析器、javac 编译、生成 `rxc` 启动脚本、
  `selftest`/`clean` 目标。
- `compiler/scripts/selftest.sh`：对 `parser/reject`（须拒绝）与
  `semantic/*/acc-*.rx`（须接受）逐一校验退出码。
- 更新 `config.mk`：`BUILD`/`SEMANTIC`/`CODEGEN` 指向自己的编译器。
- 更新 `.gitignore`：忽略 `compiler/out/`、`compiler/gen/`、`compiler/lib/`、
  `compiler/rxc`。

## 12. 编译排错

迭代修复若干编译/运行错误：Make 变量立即求值导致 gen 文件未参与编译、
`rxc` 脚本 classpath 相对路径失效、部分 context 访问器是单值或列表签名不一
（`typeRef()`/`constValue()`/`magnitude()`/`expression()`/
`conditionBitOrExpression()`/`bitOrExpression()` 等）、`unaryExpression` 的
`postfixExpression` 分支未处理导致空指针（四种 unary 变体逐一修复）。

## 13. 验证与测试

1. 冒烟测试：`-2147483648i32` 正确构建为 `unary NEG / int 2147483648i32`。
2. 分桶统计官方用例（parser/accept、parser/reject、semantic acc-*/rej-*）：
   - `parser/accept` 多为 rust-analyzer 上游**片段**（如单个 `f`、`x.foo`），
     不是完整 crate，无法作为整程序接受测试；
   - `parser/reject` 77 个语法错误用例 **77/77 正确拒绝**；
   - `semantic acc-*` 69 个合法程序 **69/69 全部解析并成功构建 AST**；
   - `semantic rej-*` 167 个用例因语义原因拒绝，属于 M2 语义检查范畴（暂未实现）。
3. AST 抽查：结构体+derive、数组类型、impl+生命周期+`&self`、turbofish
   `Vec::<&i32>::new()`、use 分组与别名、if/while/赋值/索引/字段/方法调用链等
   AST 形状均正确。
4. `make -C compiler selftest`：146/146 通过。
5. 官方测试运行器端到端：`make test FILTER=official:semantic` → 69 通过 /
   167 待语义检查（符合当前里程碑预期）。

## 14. 收尾

- 在 `PLAN.md` 补充「当前验证结果」一节。
- 所有构建产物可重复生成：`make -C compiler clean && make -C compiler all`
  从零重建通过。

## 当前状态与下一步

- 已完成：指导手册第 1、2 阶段（词法分析 + 语法分析 + AST 构建），即 PLAN.md
  中的 M1 里程碑，并接入官方测试框架。
- 下一步（M2）：语义检查器——符号收集、作用域树、类型推断与检查、名称解析、
  break/continue 控制流检查等，以通过 167 个 `semantic rej-*` 用例为目标。

---

## 15. 后续：从 Java 整体迁移到 C++

按需求将已完成的编译器代码从 Java 全部改写为 C++。按时间顺序：

1. **环境侦察**：确认 WSL 自带 g++ 13.3 / cmake 3.28 / make（无需安装任何编译器）。
2. **获取 ANTLR C++ runtime**：Maven Central 上 4.13.2 没有 C++ runtime 制品
   （`org/antlr/antlr4` 下只有 Java 工具 jar，GitHub release 也没有 assets），
   最终从官方仓库 tag 4.13.2 的源码包（codeload tarball）中取出
   `runtime/Cpp/runtime`，内置到 `compiler/vendor/antlr4-runtime/`（保留 BSD-3
   LICENSE，移除 VS/Xcode/nuget/tests 等无关文件）。
3. **重新生成解析器（C++ target）**：沿用 `RxLexer`/`RxParser` 改名方案
   （sed 生成中间 g4），`java -jar antlr.jar -Dlanguage=Cpp` 生成
   `gen/rx/frontend/` 下的 .h/.cpp（C++ target 不产生循环继承问题，但仍保留改名
   以统一命名）；生成的代码入库，构建不再依赖 Java。
4. **AST 重写为 C++**（`src/rx/ast.hpp`）：`sealed interface + record` 改为
   「基类 `Node`（`NodeKind` 枚举 + `Span`）+ 具体节点结构体（显式构造函数写死
   正确 kind）+ `std::unique_ptr` 子节点」；`UseTree`/`TypePath`/`TypePathSegment`/
   `Binding` 也改为继承 `Node` 以便统一传输。
5. **AstBuilder 移植**（`src/rx/builder.hpp/.cpp`）：逻辑与 Java 版一一对应；
   遇到并解决三个 C++ 特有问题：
   - `std::any` 不能存放 move-only 类型（`unique_ptr`）→ visitor 返回值改为传递
     `Node*` 裸指针，`anyPtr` 用 `any_cast<Node*>` + `dynamic_cast` 回收所有权；
   - C++ target 对「互斥备选分支中的重复规则引用」只生成单值 getter（返回第一个
     出现），如 `ExpressionWithBlockContext::blockExpression()`、
     `NonBlockPrimaryContext::expression()` —— 按单值 getter 重写；
   - runtime 默认链接 tree/pattern 与 tree/xpath 源码（`Parser.cpp` 引用了
     `ParseTreePatternMatcher`）→ Makefile 不再排除这两个目录。
6. **其余组件移植**：`ErrorListener`/`parseSource`（`frontend.hpp/.cpp`）、
   `AstDumper`（`dumper.hpp/.cpp`，switch 按 kind 分发）、`main.cpp`（参数解析与
   退出码语义与 Java 版一致）。
7. **构建系统**：`compiler/Makefile` 改为 g++ -std=c++17 编译（vendor runtime +
   gen + src → 单一 `rxc` 二进制）；新增 `compiler/scripts/gen-parser.sh`
   （仅修改 g4 后需要）；`config.mk`/`selftest.sh` 无需改动（`rxc` 路径不变）。
8. **清理**：删除全部 Java 源文件与 `out/`；`.gitignore` 改为忽略 `build/`，
   `gen/`（C++ 生成代码）与 `vendor/`（runtime 源码）保留入库。
9. **验证**：
   - `make -C compiler selftest`：146/146 通过（与 Java 版完全一致）；
   - `make test FILTER=official:semantic`：69 通过 / 167 待语义检查，总耗时从
     Java 版的 49.5s 降至 7.8s（约 6 倍提速）；
   - AST dump 抽查与 Java 版输出结构一致。
10. **文档同步**：`PLAN.md` 的语言选型、目录规划、文件职责、构建测试、环境说明
    全部更新为 C++ 版本。
