#pragma once
#include <string>
#include "rx/sema/types.hpp"
namespace rx::ir {
// 值在 SSA 中的类型：bool 用 i1，整数 i32，引用/Box 用 ptr。
std::string llvmValueType(const sema::SemaType* t);

// 值在内存中的类型：bool 用 i8，其余同值类型；聚合返回结构/数组类型。
std::string llvmMemType(const sema::SemaType* t);

// 结构体/数组/Vec 需要按“内存对象”传递。
bool isAggregateType(const sema::SemaType* t);

// 结构体 S 的 LLVM 具名类型：%rx.struct.S
std::string llvmStructName(const std::string& name);

} // namespace rx::ir
