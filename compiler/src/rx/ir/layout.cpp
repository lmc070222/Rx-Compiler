#include "rx/ir/layout.hpp"
#include "rx/sema/symbols.hpp"
#include "rx/sema/types.hpp"
#include <algorithm>
#include <cstdint>
#include <set>
namespace rx::ir {
namespace {
int64_t alignTo(int64_t value, int align) {
  return (value + align - 1) / align * align;
}
Layout layoutImpl(const sema::SemaType *t, const sema::SemanticModel &model,
                  std::set<std::string> &active) {
  if (t == nullptr) {
    return {4, 4};
  }
  using sema::TypeKind;
  switch (t->kind) {
  case TypeKind::Unit:
  case TypeKind::Never:
    return {0, 1};
  case TypeKind::Bool:
    return {1, 1};
  case TypeKind::I32:
  case TypeKind::U32:
  case TypeKind::Isize:
  case TypeKind::Usize:
    return {4, 4};
  case TypeKind::Ref:
  case TypeKind::Box:
    return {4, 4};
  case TypeKind::Vec:
    return {12, 4};
  case TypeKind::Array: {
    Layout elem = layoutImpl(t->elem, model, active);
    return {elem.size * t->arrayLen, elem.align};
  }
  case TypeKind::Struct: {
    const std::string &name = t->structName;
    if (active.count(name) != 0) {
      return {4, 4};
    }
    const sema::Symbol *sym = model.structSymbol(name);
    if (sym == nullptr) {
      return {4, 4};
    }
    active.insert(name);
    int64_t offset = 0;
    int maxAlign = 1;
    for (const auto &field : sym->fields) {
      Layout fl = layoutImpl(field.type, model, active);
      offset = alignTo(offset, fl.align);
      offset += fl.size;
      maxAlign = std::max(maxAlign, fl.align);
    }
    active.erase(name);
    return {alignTo(offset, maxAlign), maxAlign};
  }
  default:
    return {4, 4};
  }
}
} // namespace
Layout layoutOf(const sema::SemaType *t, const sema::SemanticModel &model) {
  std::set<std::string> active;
  return layoutImpl(t, model, active);
}
int64_t fieldOffset(const sema::Symbol &symbol, int index,
                    const sema::SemanticModel &model) {
  int64_t offset = 0;
  for (int i = 0; i < static_cast<int>(symbol.fields.size()); i++) {
    Layout fl = layoutOf(symbol.fields[i].type, model);
    offset = alignTo(offset, fl.align);
    if (i == index) {
      return offset;
    }
    offset += fl.size;
  }
  return 0;
}
} // namespace rx::ir