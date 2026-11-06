# semantic 阶段 1（S1）修改记录

> 对应《第一阶段指导文件.md》第 8 步（接入 main.cpp）与第 9 步（验证）。
> 本文件记录本轮对 `rx-compiler` 的全部修改（含为让 S1 通过而修复的问题）。

---

## 1. 概要

| 项目 | 结果 |
| --- | --- |
| S1 任务（任务 0-3：诊断框架 / 类型表示 / 作用域 / 全局符号收集） | ✅ 完成 |
| 第 8 步：semantic 阶段接入 `main.cpp` | ✅ 完成 |
| 第 9 步：构建 + 回归 + 官方 semantic 测试 | ✅ 完成 |
| `make -C compiler` | ✅ 通过 |
| `make -C compiler selftest` | ✅ 146/146 |
| `make test FILTER=official:semantic` | ✅ 80 通过 / 156 失败（69 个 acc 全过 + 11 个 rej 已能拒绝；其余 rej 属 S2-S7） |
| acc 回归 | ✅ 0 个合法程序被误拒 |

**本轮修复的关键问题（6 处）**：

1. `types.hpp` 缺少 `derefOneShared` / `describe` 声明（`types.cpp` 已实现，链接会失败）；
2. `symbols.hpp` 缺少 `lookupTypeMutable` / `lookupValueMutable`（结构体字段回填、第二遍签名填充需要）；
3. `checker.hpp` 使用绝对路径 include（评测机路径不同会编译失败）；
4. `checker.cpp` 缺少 8 个函数定义（链接失败）；
5. `resolveTypePath` 花括号错位：普通类型的兜底查找被包进了 `Box/Vec` 分支，导致走到函数末尾**无返回值（未定义行为）**，出现 `Poi`/`usi` 等乱码诊断；
6. 结构体前向引用与字段中的 `Self` 被误判为错误（收集顺序问题）。

---

## 2. 修改明细（按文件）

### 2.1 `compiler/src/rx/sema/types.hpp`

- 删除重复的 `private:`（`class TypeTable` 里出现了两个）。
- 补上两个已在 `types.cpp` 实现的自由函数声明（原先缺失会导致使用处链接失败）：

```cpp
const SemaType* derefOneShared(const SemaType* t);  // 算术/比较脱一层共享引用
std::string describe(const SemaType* t);            // 诊断/调试用
```

### 2.2 `compiler/src/rx/sema/symbols.hpp`

- include 统一为 `#include "rx/sema/types.hpp"`（项目编译参数为 `-I src`）。
- 增加 `#include <utility>`（`std::move`）。
- 新增两个可变查找接口（收集阶段需要回填符号）：

```cpp
Symbol *lookupTypeMutable(const std::string &name);    // 回填结构体字段表
Symbol *lookupValueMutable(const std::string &name);   // 第二遍填充函数签名/常量类型
```

### 2.3 `compiler/src/rx/sema/checker.hpp`

- 绝对路径 include 改为项目相对路径：

```cpp
#include "rx/ast.hpp"
#include "rx/sema/symbols.hpp"
#include "rx/sema/types.hpp"
```

- 新增声明：

```cpp
void declareItem(const ast::ItemNode& item);
```

### 2.4 `compiler/src/rx/sema/checker.cpp`

#### (1) 两遍收集（修复前向引用）

原实现「一边注册一边解析签名/字段」，导致 `struct A { b: Box<B> }` 在 `B` 尚未注册时
报 `unresolved type B`。`check()` 改为：

```cpp
seedBuiltins();
// 第一遍：只声明全部符号（类型名/函数名/常量名）
for (const auto &item : crate.items) {
  declareItem(*item);
}
// 第二遍：填充签名、字段、impl 关联项（此时所有名字已可见）
for (const auto &item : crate.items) {
  collectItem(*item);
}
```

新增 `declareItem`：结构体只注册类型；函数/常量只注册名字并做重名检查；impl 留到
第二遍（目标类型可能在后文声明）。

#### (2) 补全 8 个缺失函数

- `collectFunction`：解析参数/返回类型填入**已声明**的符号（不再调用 `addValue`，
  否则重复声明会被误报）；方法写入 `associated_`（键 `Struct::name`）。
- `collectStruct`：通过 `lookupTypeMutable` 取回符号并回填字段表；解析字段期间
  临时设置 `selfType_ = 本结构体`，支持字段类型写 `Self`；解析失败的字段跳过，
  避免连锁误报。
- `collectConst`：填充已声明常量的类型；常量求值留到 S5。
- `collectImpl`：解析 impl 目标类型，非用户结构体报错；收集方法与关联常量
  （`selfType_` 在期间指向目标结构体，支持签名中的 `Self`）。
- `resolveType`：单元/括号/路径/引用/数组；数组长度先支持字面量，命名常量
  暂按 0（S5 补）。
- `resolveTypePath`：`Self` → 当前 `selfType_`；`Box`/`Vec` 特判（恰好一个类型实参）；
  其余查类型命名空间。
- `evalConstInt`：整数字面量（含进制/下划线/后缀）、布尔、取负、括号；路径常量留到 S5。
- `debugDump`：`RX_DUMP_SYMBOLS=1` 时打印全局值/类型/关联项，便于验收。

#### (3) 修复 `resolveTypePath` 的未定义行为

原代码把「普通类型查表」的兜底逻辑误放进了 `if (name == "Box" || name == "Vec")`
块内，导致 `i32`/`usize`/`Point` 等普通类型走到函数末尾无 `return`（UB），
产生 `Poi`、`usi` 等乱码诊断。修正后的结构：

```cpp
if (name == "Self") { ... }
if (name == "Box" || name == "Vec") { ...; return ...; }
const Symbol *sym = global_->lookupType(name);
if (sym == nullptr) { error(path, "unresolved type `" + name + "`"); return nullptr; }
return sym->type;
```

### 2.5 `compiler/src/main.cpp`（第 8 步）

- 增加 `#include "rx/sema/checker.hpp"`。
- 阶段处理改为：

```cpp
if (!result.ok) {
    return 1;                       // 语法错误：拒绝，语义检查不启动
}
if (stage == "parse") {
    return 0;
}
if (stage == "semantic") {
    rx::sema::SemanticChecker checker;
    bool accepted = checker.check(*result.crate);
    for (const auto& d : checker.diagnostics()) {
        std::cerr << sourcePath << ":" << d.line << ":" << d.col << ": " << d.message << "\n";
    }
    return accepted ? 0 : 1;
}
```

`--dump-ast`、`codegen`（未实现，返回 2）行为保持不变。

### 2.6 相关接线修复（上一步已完成，此处一并记录）

- `compiler/src/rx/ast.hpp`：删除对 `sema/checker.hpp` 的循环 include；
  `namespace rx::sema { struct SemaType; }` 前向声明移到 `namespace rx::ast` 外，
  避免定义成 `rx::ast::rx::sema`。
- `compiler/Makefile`：增加 `-MMD -MP` 与 `-include $(OBJS:.o=.d)`，
  改头文件后不再复用旧对象文件。

---

## 3. 第 9 步：验证结果

### 3.1 构建与回归

```sh
make -C compiler clean && make -C compiler     # Built ./rxc
make -C compiler selftest                      # self-test: 146 passed, 0 failed
```

### 3.2 官方 semantic 测试

```sh
make test FILTER=official:semantic
# 80 passed / 156 failed
```

- 69 个 `acc-*` **全部通过**（无回归）；
- 11 个 `rej-*` 已能被 S1 拒绝：

```
invalid-impls-and-generics/rej-a-reference-is-not-a-struct-impl-target.rx
invalid-impls-and-generics/rej-impl-target-must-be-a-user-struct.rx
invalid-impls-and-generics/rej-no-array-inherent-impl.rx
invalid-impls-and-generics/rej-no-container-inherent-impl.rx
namespace-errors/rej-duplicate-constant.rx
namespace-errors/rej-duplicate-struct.rx
namespace-errors/rej-duplicate-top-level-function.rx
namespace-errors/rej-function-and-constant-share-the-value-namespace.rx
namespace-errors/rej-self-outside-a-struct-impl.rx
namespace-errors/rej-unresolved-signature-type.rx
protected-names/rej-protected-type-name-i32.rx
```

> 注：`rej-protected-type-name-i32` 目前是因为「结构体名与内建类型 `i32` 重名」被
> 重名检查顺带拒绝；严格意义上的保护名检查在 S2 实现。

### 3.3 符号收集抽查

```sh
RX_DUMP_SYMBOLS=1 ./compiler/rxc --stage semantic /tmp/s1.rx
```

```
[sema] global values:
  value helper : () (fn)
  value N : usize
  value print_i32 : () (fn)
  value main : ()
  value println_i32 : () (fn)
  value get_i32 : i32
[sema] global types:
  type Point { x: i32; y: [i32; 2]; }
  type bool
  type usize
  type isize
  type u32
  type i32
[sema] associated:
  Point::get : &i32
  Point::new : Point
  Point::SCALE : i32
```

前向引用 + 字段中的 `Self` 验证：

```rust
struct A { b: Box<B> }
struct B { a: Box<A>, children: Vec<Box<Self>> }
fn main() {}
```

```
type B { a: Box<A>; children: Vec<Box<B>>; }
type A { b: Box<B>; }
```

### 3.4 未误拒检查

所有 69 个 `acc-*` 逐一运行 `--stage semantic`，**0 个失败**。

---

## 4. 已知限制与下一步

| 限制 | 计划 |
| --- | --- |
| 数组长度使用命名常量（`PathConst`）时暂按 0 处理、不报错 | S5 常量求值 |
| 参数/字段/关联项的重名检查（含跨 impl 块） | S2 |
| 函数体未检查（名称解析、表达式类型、可变性） | S2 / S3 |
| `main` 签名、保护名（值命名空间） | S2 |
| 方法接收者（`self`/`&self`）只记录「有 self」，未细化引用层数 | S6 |
| `derive` 规则 | S6 |
| 递归布局（无限大小/互相包含） | S7 |

**下一步（S2）**：`main` 签名 + 重名/保护名 + 函数体内名称解析；
目标通过 `entry`、`names-and-shadowing`、`namespace-errors`、`protected-names`
四个套件。
