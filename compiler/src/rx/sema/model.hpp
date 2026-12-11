#pragma once
#include "rx/ast.hpp"
#include "rx/sema/symbols.hpp"
#include "rx/sema/types.hpp"
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>
namespace rx::sema {
enum class ResolutionKind {
  Value,         // 局部变量/参数
  Const,         // 顶层或关联常量
  Function,      // 顶层函数
  AssocFunction, // S::f 形式的关联函数
  Method,        // 点调用/显式方法调用
  BuiltinIo,     // print_i32 / println_i32 / get_i32
  BoxNew,        // Box::<T>::new
  VecNew,        // Vec::<T>::new
  VecMethod,     // Vec 的 len/is_empty/push/remove/clone
  BoxClone,      // Box::clone / .clone() 的 Box 分支
  ArrayLen,      // 数组 .len()
  DerivedClone,  // derive(Clone) 生成的 clone
  Field,         // 字段访问
  StructInit     // Structure { ... }
};
struct Resolution {
  ResolutionKind kind = ResolutionKind::Value;
  const Symbol *symbol = nullptr;
  const ast::Function *function = nullptr;
  const ast::StructDef *structDef = nullptr;
  int fieldIndex = -1;
  std::string name;
};
struct FunctionInfo {
  std::string owner;
  const SemaType *selfType = nullptr;
  const SemaType *returnType = nullptr;
  std::vector<const SemaType *> paramTypes;
  bool hasSelf = false;
  bool selfRef = false;
  bool selfMut = false;
};
struct ConstValue {
  const SemaType *type = nullptr;
  int64_t intValue;
  bool boolValue = false;
  bool isBool = false;
};
class SemanticModel {
public:
  const SemaType *typeOf(const ast::ExprNode &e) const {
    auto it = exprTypes.find(&e);
    return it == exprTypes.end() ? nullptr : it->second;
  }
  const Resolution *resolutionOf(const ast::Node &n) const {
    auto it = resolutions.find(&n);
    return it == resolutions.end() ? nullptr : &it->second;
  }
  const FunctionInfo *functionInfo(const ast::Function &f) const {
    auto it = functions.find(&f);
    return it == functions.end() ? nullptr : &it->second;
  }
  const Symbol *structSymbol(const std::string &name) const {
    auto it = structs.find(name);
    return it == structs.end() ? nullptr : &it->second;
  }
  const SemaType *boolType() const { return boolTypePtr; }
  const SemaType *usizeType() const { return usizeTypePtr; }
  const SemaType *unitType() const { return unitTypePtr; }
  const SemaType *i32Type() const { return i32TypePtr; }
  const ConstValue *constValue(const std::string &key) const {
    auto it = consts.find(key);
    return it == consts.end() ? nullptr : &it->second;
  }
  const SemaType *letType(const ast::LetStmt &let) const {
    auto it = letTypes.find(&let);
    return it == letTypes.end() ? nullptr : it->second;
  }
  // 表达式被隐式强制（如 &Box<T> -> &U 的解引用强制）前的原始类型。
  const SemaType *coercedTypeOf(const ast::Node &n) const {
    auto it = coercedTypes.find(&n);
    return it == coercedTypes.end() ? nullptr : it->second;
  }
  std::unordered_map<const ast::ExprNode *, const SemaType *> exprTypes;
  std::unordered_map<const ast::LetStmt *, const SemaType *> letTypes;
  std::unordered_map<const ast::Node *, const SemaType *> coercedTypes;
  std::unordered_map<const ast::Node *, Resolution> resolutions;
  std::unordered_map<const ast::Function *, FunctionInfo> functions;
  std::unordered_map<std::string, Symbol> structs;
  std::unordered_map<std::string, ConstValue> consts;
  const SemaType *boolTypePtr = nullptr;
  const SemaType *usizeTypePtr = nullptr;
  const SemaType *unitTypePtr = nullptr;
  const SemaType *i32TypePtr = nullptr;
};
} // namespace rx::sema