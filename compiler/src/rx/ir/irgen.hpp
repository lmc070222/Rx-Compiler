#pragma once
#include "rx/ast.hpp"
#include "rx/sema/model.hpp"
#include "rx/sema/types.hpp"
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>
namespace rx::ir {
class IRGenerator {
public:
  IRGenerator(const ast::Crate &crate, const sema::SemanticModel &model);
  std::string generate();

private:
  struct Value {
    const sema::SemaType *type = nullptr;
    std::string text; // 标量：text 是 SSA 值；聚合：text 是指向栈槽的 ptr
    bool aggregate = false; // 是否是聚合类
  };
  struct Place {
    const sema::SemaType *type = nullptr;
    std::string addr;
  };
  struct FnSig {
    std::string name; // @"rx.fn.f" / @"rx.impl.S.f"
    const sema::SemaType *ret = nullptr;
    std::vector<const sema::SemaType *> params;
    bool sret = false;
  };
  struct LoopCtx {
    std::string breakLabel;
    std::string continueLabel;
    std::string resultSlot;
    const sema::SemaType *resultType = nullptr;
  };
  std::unordered_map<const ast::StructDef *, std::string> structDecls_;
  void emitTypeDefs();
  void ensureStructType(const std::string &name, std::set<std::string> &done,
                        std::set<std::string> &active);
  Place genFieldPlace(const ast::FieldExpr &e);
  Place genIndexPlace(const ast::Index &e);
  bool isPlaceKind(ast::NodeKind k) const;
  Value genStructExpr(const ast::StructExpr &e);
  Value genArrayLit(const ast::ArrayLit &e);
  Value genArrayRepeat(const ast::ArrayRepeat &e);
  Value genMethodCall(const ast::MethodCall &e);
  Value genCloneValue(const Value &src, const sema::SemaType *t);
  Value genEqValue(const Value &a, const Value &b, const sema::SemaType *t);
  Value emitUserCall(const FnSig &sig, const std::vector<Value> &args);
  const ast::Crate &crate_;
  const sema::SemanticModel &model_;
  std::ostringstream module_;                // 整个IR
  std::string typeDefs_;                     // %rx.struct.* 定义
  std::vector<const ast::Function *> order_; // 函数生成顺序
  std::unordered_map<const ast::Function *, FnSig> sigs_;
  int tempId_ = 0;
  int labelId_ = 0;
  std::string curName_;
  std::string curOwner_;
  FnSig curSig_;
  std::string entryAllocas_;
  std::string body_;
  std::string curBlock_;
  bool terminated_ = false;
  std::string sretPtr_;
  std::vector<std::unordered_map<std::string, std::string>> scopes_;
  std::vector<LoopCtx> loops_;
  void collectStructs();
  void collectFunctions();
  FnSig makeSig(const ast::Function &f, const sema::FunctionInfo &info) const;
  std::string functionName(const ast::Function &f,
                           const sema::FunctionInfo &info) const;
  void emitFunction(const ast::Function &f, const sema::FunctionInfo &info);
  void emitLine(const std::string &line);
  std::string newLabel(const char *hint);
  std::string newTemp();
  std::string newSlot(const sema::SemaType *t, const std::string &hint);
  void pushScope();
  void popScope();
  void declareLocal(const std::string &name, const std::string &slot);
  std::string lookupLocal(const std::string &name) const;
  Value genExpr(const ast::ExprNode &e);
  Place genPlace(const ast::ExprNode &e);
  Place genVecIndexPlace(const ast::Index &e);
  Place genPlaceOrTemp(const ast::ExprNode &e);
  Value derefShared(Value v);
  Value coerceReference(Value v, const sema::SemaType *expected);
  Value loadFrom(const Place &p);
  void storeTo(const Place &p, const Value &v);
  void copyMemory(const std::string &dst, const std::string &src,
                  const sema::SemaType *t);
  Value genIntLit(const ast::IntLit &e);
  Value genBoolLit(const ast::BoolLit &e);
  Value genPath(const ast::Path &e);
  Value genUnary(const ast::Unary &e);
  Value genBinary(const ast::Binary &e);
  Value genAssign(const ast::Assign &e);
  Value genCast(const ast::Cast &e);
  Value genCall(const ast::Call &e);
  Value genIf(const ast::If &e);
  Value genWhile(const ast::While &e);
  Value genLoop(const ast::Loop &e);
  Value genBreak(const ast::Break &e);
  Value genContinue(const ast::Continue &e);
  Value genReturn(const ast::Return &e);
  void genStmt(const ast::StmtNode &s);
  Value genBlock(const ast::Block &b);
  Value genBlockBody(const ast::Block &b);
  std::string vecAddress(const Value &v);
  const sema::SemaType *vecTypeOf(const Value &v);
  std::string vecField(const std::string &vecAddr, int field);
  Value vecLenValue(const std::string &vecAddr);
  std::string vecElemAddr(const std::string &vecAddr,
                          const sema::SemaType *elem, const std::string &index);
  Value genBoxNew(const ast::Call &e);
  Value genVecNew(const ast::Call &e);
  Value genVecLen(const Value &recv);
  Value genVecIsEmpty(const Value &recv);
  Value genVecPush(const Value &recv, const Value &value);
  Value genVecRemove(const Value &recv, const Value &index);
  Value genVecClone(const Value &recv);
  Value receiverAddress(const ast::ExprNode &receiver);
  std::string typeKey(const sema::SemaType *t) const;
  std::string cloneName(const sema::SemaType *t) const;
  std::string eqName(const sema::SemaType *t) const;
  std::map<std::string, const sema::SemaType *> helperTypes_;
  void collectHelperTypes();
  void collectHelperType(const sema::SemaType *t);
  void emitCloneHelper(const sema::SemaType *t);
  void emitEqHelper(const sema::SemaType *t);
};

} // namespace rx::ir
