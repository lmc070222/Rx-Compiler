#pragma once

#include <string>

namespace rx::ir {

// M3.0 最小运行时：只有 println_i32。
// printf/malloc/free 的声明也一并放入，后续 Box/Vec 可以直接复用。
std::string runtimePrelude();

} // namespace rx::ir
