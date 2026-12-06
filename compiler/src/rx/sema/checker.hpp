#pragma once
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "rx/ast.hpp"
#include "rx/sema/model.hpp"
#include "rx/sema/symbols.hpp"
#include "rx/sema/types.hpp"
#include "types.hpp"
namespace rx::sema {
struct Diagnostic {
  int line;
  int col;
  std::string message;
};
class SemanticChecker {
public:
  bool check(const ast::Crate &crate);
  const std::vector<Diagnostic> &diagnostics() const { return diags_; }
  const SemanticModel &model() const { return model_; }

private:
  SemanticModel model_;
  std::unordered_map<const ast::Node *, Resolution> resolutions_;
  void annotate(const ast::Node &node, Resolution r) {
    resolutions_[&node] = std::move(r);
  }
  struct LoopCtx {
    bool isWhile;
    const SemaType *expected;
    std::vector<const SemaType *> breakTypes;
    bool sawBreak = false;
  };
  struct ConstEval {
    bool ok = false;
    const SemaType *type = nullptr;
    int64_t intValue = 0;
    bool boolValue = false;
    bool isBool = false;
  };
  struct ConstInfo {
    const ast::ConstItem *item = nullptr;
    std::string owner;
    int state = 0; // 0 未解析 / 1 解析中 / 2 完成 / 3 失败
    const SemaType *type = nullptr;
    int64_t intValue = 0;
    bool boolValue = false;
    bool isBool = false;
  };

  std::vector<Diagnostic> diags_;
  TypeTable types_;
  std::unique_ptr<Scope> global_;
  const SemaType *selfType_ = nullptr;
  bool currentHasSelf_ = false;
  const SemaType *currentReturnType_ = nullptr;
  std::vector<LoopCtx> loopStack_;
  std::unordered_map<const ast::ImplBlock *, const SemaType *> implTargets_;
  std::unordered_map<std::string, Symbol> associated_;
  void error(const ast::Node &node, std::string msg);
  void seedBuiltins();
  void declareItem(const ast::ItemNode &item);
  void collectItem(const ast::ItemNode &item);
  void collectFunction(const ast::Function &f, const SemaType *selfType);
  void collectStruct(const ast::StructDef &s);
  void collectConst(const ast::ConstItem &c);
  void collectImpl(const ast::ImplBlock &impl);
  const SemaType *resolveType(const ast::TypeRefNode &t);
  const SemaType *resolveTypePath(const ast::TypePath &path);
  std::optional<int64_t> evalConstInt(const ast::ConstValueNode &v);
  void debugDump() const;
  void checkEntry(const ast::Crate &crate);
  void checkBody(const ast::Function &f, const SemaType *selfType);
  const SemaType *checkBlock(const ast::Block &b, Scope &parent,
                             const SemaType *expected);
  // 取块尾表达式（显式 tail 或最后一个无分号 ExprStmt）的类型；
  // 没有块尾返回 nullptr。循环体用它检查“不可达的非 unit 尾表达式”。
  const SemaType *blockTailType(const ast::Block &b) const;
  const SemaType *checkStmt(const ast::StmtNode &s, Scope &scope);
  const SemaType *checkCondition(const ast::ExprNode &e, Scope &scope,
                                 const SemaType *expected);
  const SemaType *checkExpr(const ast::ExprNode &e, Scope &scope,
                            const SemaType *expected = nullptr);
  const SemaType *checkExprImpl(const ast::ExprNode &e, Scope &scope,
                                const SemaType *expected);
  const SemaType *checkIntLit(const ast::IntLit &e, const SemaType *expected,
                              bool allowMinMagnitude);
  const SemaType *checkUnary(const ast::Unary &e, Scope &scope,
                             const SemaType *expected);
  const SemaType *checkBinary(const ast::Binary &e, Scope &scope,
                              const SemaType *expected);
  const SemaType *checkAssign(const ast::Assign &e, Scope &scope);
  const SemaType *checkCast(const ast::Cast &e, Scope &scope);
  const SemaType *checkCall(const ast::Call &e, Scope &scope);
  const SemaType *checkMethodCall(const ast::MethodCall &e, Scope &scope);
  const SemaType *checkStructExpr(const ast::StructExpr &e, Scope &scope);
  const SemaType *checkArrayLit(const ast::ArrayLit &e, Scope &scope,
                                const SemaType *expected);
  const SemaType *checkArrayRepeat(const ast::ArrayRepeat &e, Scope &scope,
                                   const SemaType *expected);
  const SemaType *checkField(const ast::FieldExpr &e, Scope &scope);
  const SemaType *checkIndex(const ast::Index &e, Scope &scope);
  const SemaType *checkIf(const ast::If &e, Scope &scope,
                          const SemaType *expected);
  const SemaType *checkLoop(const ast::Loop &e, Scope &scope,
                            const SemaType *expected);
  const SemaType *checkWhile(const ast::While &e, Scope &scope);

  const Symbol *findValue(Scope &scope, const ast::TypePath &p, bool asCallee);
  const Symbol *findStructSymbol(const ast::TypePath &p);
  const SemaType *suffixType(const std::string &suffix);
  const SemaType *expectType(const SemaType *actual, const SemaType *expected,
                             const ast::Node &at);
  const SemaType *lub(const SemaType *a, const SemaType *b);
  bool canCoerce(const SemaType *actual, const SemaType *expected) const;
  static const SemaType *stripDeref(const SemaType *t);
  static bool isUnknown(const SemaType *t);
  static const SemaType *stripRefs(const SemaType *t);
  std::unordered_map<std::string, ConstInfo> consts_;
  std::string currentConstOwner_;
  std::unordered_map<const ast::ExprNode *, const SemaType *> exprTypes_;
  void recordConst(const ast::ConstItem &c, const std::string &owner,
                   const std::string &key);
  ConstEval evalConstValue(const ast::ConstValueNode &v,
                           const SemaType *expected,
                           bool allowMinMagnitude = false);
  ConstEval evalConstByKey(const std::string &key);
  void evaluateAllConstants();
  std::optional<int64_t> evalConstAsUsize(const ast::ConstValueNode &v,
                                          const char *what);
  bool isCopy(const SemaType *t) const;
  bool isClone(const SemaType *t) const;
  bool isPartialEq(const SemaType *t) const;
  bool isEq(const SemaType *t) const;
  static bool isPlaceExpr(const ast::ExprNode &e);
  bool isMutablePlace(const ast::ExprNode &e, Scope &scope);
  void checkDerives(const ast::Crate &crate);
  void checkLayouts(const ast::Crate &crate);
  bool receiverMutable(const ast::ExprNode &receiver, const SemaType *type,
                       Scope &scope);
  bool placeWritable(const ast::ExprNode &e, Scope &scope);
  bool containerWritable(const ast::ExprNode &e, Scope &scope);
  bool derefWritable(const ast::ExprNode &e, Scope &scope);
  bool refUsable(const ast::ExprNode &e, Scope &scope);
  void checkMutableRefUse(const ast::ExprNode &e, const SemaType *type,
                          const SemaType *expected, const ast::Node &at,
                          Scope &scope);
};
} // namespace rx::sema