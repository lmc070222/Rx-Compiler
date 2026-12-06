#pragma once
#include "rx/ast.hpp"
#include "rx/sema/types.hpp"
#include <string>
#include <unordered_map>
#include <vector>
#include <utility>
namespace rx::ast {struct Function;}
namespace rx::sema {
enum class SymbolKind {
  Local,
  Param,
  Const,
  Function,
  Struct,
  BuiltinFn,
  BuiltinType
};
struct FieldInfo {
  std::string name;
  const SemaType *type;
};
struct Symbol {
  SymbolKind kind = SymbolKind::Local;
  const SemaType *type = nullptr;
  bool mut_ = false;
  std::vector<const SemaType *> paramTypes;
  std::vector<FieldInfo> fields;
  std::vector<std::string> derives;
  bool isMethod = false;
  bool hasSelf = false;
  bool selfRef = false;
  bool selfMut = false;
  const ast::Function *decl = nullptr;//指向对应的AST函数
};
struct Scope {
public:
  explicit Scope(Scope *parent = nullptr) : parent_(parent) {}
  bool addValue(const std::string &name, Symbol sym) {
    return values_.emplace(name, std::move(sym)).second;
  }
  bool addType(const std::string &name, Symbol sym) {
    return types_.emplace(name, std::move(sym)).second;
  }
  const Symbol *lookupValue(const std::string &name) const {
    for (const Scope *s = this; s != nullptr; s = s->parent_) {
      auto it = s->values_.find(name);
      if (it != s->values_.end())
        return &it->second;
    }
    return nullptr;
  }
  void defineValue(const std::string &name , Symbol sym) {
    values_[name] = std::move(sym);
  }
  const Symbol *lookupType(const std::string &name) const {
    for (const Scope *s = this; s != nullptr; s = s->parent_) {
      auto it = s->types_.find(name);
      if (it != s->types_.end())
        return &it->second;
    }
    return nullptr;
  }
  Symbol *lookupTypeMutable(const std::string &name) {
    for (Scope *s = this; s != nullptr; s = s->parent_) {
      auto it = s->types_.find(name);
      if (it != s->types_.end())
        return &it->second;
    }
    return nullptr;
  }
  Symbol *lookupValueMutable(const std::string &name) {
    for (Scope *s = this; s != nullptr; s = s->parent_) {
      auto it = s->values_.find(name);
      if (it != s->values_.end())
        return &it->second;
    }
    return nullptr;
  }
  const std::unordered_map<std::string, Symbol> &values() const {
    return values_;
  }
  const std::unordered_map<std::string, Symbol> &types() const {
    return types_;
  }

private:
  std::unordered_map<std::string, Symbol> values_;
  std::unordered_map<std::string, Symbol> types_;
  Scope *parent_;
};
}