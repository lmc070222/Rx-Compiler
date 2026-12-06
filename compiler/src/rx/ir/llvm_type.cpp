#include "rx/ir/llvm_type.hpp"
#include "rx/sema/types.hpp"
namespace rx::ir {
std::string llvmStructName(const std::string& name) {
  return "%rx.struct." + name;
}
bool isAggregateType(const sema::SemaType* t) {
    if (t == nullptr) {
        return false;
    }
    return t->kind == sema::TypeKind::Struct ||
           t->kind == sema::TypeKind::Array ||
           t->kind == sema::TypeKind::Vec;
}
std::string llvmValueType(const sema::SemaType *t) {
  if (t == nullptr) {
    return "i32";
  }
  switch (t->kind) {
  case sema::TypeKind::Unit:
    case sema::TypeKind::Never:
        return "void";
    case sema::TypeKind::Bool:
        return "i1";
    case sema::TypeKind::I32:
    case sema::TypeKind::U32:
    case sema::TypeKind::Isize:
    case sema::TypeKind::Usize:
        return "i32";
    case sema::TypeKind::Ref:
    case sema::TypeKind::Box:
        return "ptr";
    case sema::TypeKind::Struct:
     return llvmStructName(t->structName) ;
    case sema::TypeKind::Array:
        return "[" + std::to_string(t->arrayLen) + " x " +
               llvmMemType(t->elem) + "]";
    case sema::TypeKind::Vec:
        return "%rx.Vec";
    default:
        return "i32";
  }
}
std::string llvmMemType(const sema::SemaType* t) {
    if (t == nullptr) {
        return "i32";
    }
    if (t->kind == sema::TypeKind::Bool) {
        return "i8";
    }
    if (t->kind == sema::TypeKind::Unit) {
        return "{}";
    }
    return llvmValueType(t);
}
}