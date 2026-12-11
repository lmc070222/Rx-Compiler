#include "rx/ir/runtime.hpp"

namespace rx::ir {

std::string runtimePrelude() {
    // 这是 LLVM IR 文本，不是 C++ 代码。
    // R"(...)" 保留换行和格式，便于直接拼进模块。
    return R"IR(
; ---- runtime declarations ----
@.rx.fmt.d  = private unnamed_addr constant [3 x i8] c"%d\00"
@.rx.fmt.dn = private unnamed_addr constant [4 x i8] c"%d\0A\00"

declare i32 @printf(ptr, ...)
declare i32 @scanf(ptr, ...)
declare ptr @malloc(i32)
declare void @free(ptr)
declare void @llvm.memcpy.p0.p0.i32(ptr, ptr, i32, i1)
declare void @llvm.memmove.p0.p0.i32(ptr, ptr, i32, i1)


; void rx.print_i32(i32 v)
define void @"rx.print_i32"(i32 %v) {
entry:
  %r = call i32 (ptr, ...) @printf(ptr @.rx.fmt.d, i32 %v)
  ret void
}

; void rx.println_i32(i32 v)
define void @"rx.println_i32"(i32 %v) {
entry:
  %r = call i32 (ptr, ...) @printf(ptr @.rx.fmt.dn, i32 %v)
  ret void
}

; i32 rx.get_i32()
define i32 @"rx.get_i32"() {
entry:
  %slot = alloca i32, align 4
  %r = call i32 (ptr, ...) @scanf(ptr @.rx.fmt.d, ptr %slot)
  %v = load i32, ptr %slot, align 4
  ret i32 %v
}
)IR";
}

} // namespace rx::ir
