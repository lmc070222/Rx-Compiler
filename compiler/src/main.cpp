#include "rx/dumper.hpp"
#include "rx/frontend.hpp"
#include "rx/ir/driver.hpp"
#include "rx/ir/irgen.hpp"
#include "rx/sema/checker.hpp"
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

namespace {

bool readFile(const std::string &path, std::string &out) {
  std::ifstream in(path);
  if (!in) {
    return false;
  }
  std::ostringstream ss;
  ss << in.rdbuf();
  out = ss.str();
  return true;
}

bool writeFile(const std::string &path, const std::string &text) {
  std::ofstream out(path);
  if (!out) {
    return false;
  }
  out << text;
  return static_cast<bool>(out);
}

} // namespace

int main(int argc, char **argv) {
  std::string stage = "parse";
  bool dump = false;
  bool emitIR = false;
  bool keepIR = false;
  std::string sourcePath;
  std::string outputPath;

  for (int i = 1; i < argc; i++) {
    std::string arg = argv[i];
    if (arg == "--stage") {
      if (i + 1 < argc) {
        stage = argv[++i];
      }
    } else if (arg == "--dump-ast") {
      dump = true;
    } else if (arg == "--emit-ir") {
      emitIR = true;
    } else if (arg == "--keep-ir") {
      keepIR = true;
    } else if (arg == "-o") {
      if (i + 1 < argc) {
        outputPath = argv[++i];
      }
    } else {
      sourcePath = arg;
    }
  }

  if (sourcePath.empty()) {
    std::cerr << "usage: rxc [--stage parse|semantic|ir|codegen] [--dump-ast] "
                 "<file.rx>\n";
    return 2;
  }

  std::string text;
  if (!readFile(sourcePath, text)) {
    std::cerr << "rxc: cannot read " << sourcePath << "\n";
    return 2;
  }

  rx::ParseResult result = rx::parseSource(text);
  if (dump) {
    if (result.crate != nullptr) {
      std::cout << rx::AstDumper().dump(*result.crate);
    }
    for (const std::string &e : result.errors) {
      std::cerr << sourcePath << ":" << e << "\n";
    }
  }

  if (!result.ok) {
    return 1; // 语法错误：拒绝，语义检查不启动
  }
  if (stage == "parse") {
    return 0;
  }
  if (stage == "semantic") {
    rx::sema::SemanticChecker checker;
    bool accepted = checker.check(*result.crate);
    for (const auto &d : checker.diagnostics()) {
      std::cerr << sourcePath << ":" << d.line << ":" << d.col << ": "
                << d.message << "\n";
    }
    return accepted ? 0 : 1;
  }
  if (stage == "codegen" || stage == "ir") {
    // codegen/ir 自己再做一次语义检查，确保非法程序不会进入 IR 生成。
    rx::sema::SemanticChecker checker;
    const bool accepted = checker.check(*result.crate);
    for (const auto &d : checker.diagnostics()) {
      std::cerr << sourcePath << ":" << d.line << ":" << d.col << ": "
                << d.message << "\n";
    }
    if (!accepted) {
      return 1;
    }

    rx::ir::IRGenerator gen(*result.crate, checker.model());
    const std::string ir = gen.generate();

    if (stage == "ir" || emitIR) {
      if (outputPath.empty()) {
        std::cout << ir;
        return 0;
      }
      if (!writeFile(outputPath, ir)) {
        std::cerr << "rxc: cannot write IR file: " << outputPath << "\n";
        return 2;
      }
      return 0;
    }
    if (outputPath.empty()) {
      std::cerr << "rxc: --stage codegen requires -o <file.s>\n";
      return 2;
    }

    rx::ir::DriverOptions options;
    options.outputPath = outputPath;
    options.keepIR = keepIR;

    std::string error;
    if (!rx::ir::emitAssembly(ir, options, error)) {
      std::cerr << "rxc: " << error << "\n";
      return 2;
    }
    return 0;
  }

  std::cerr << "rxc: unknown stage `" << stage << "`\n";
  return 2;
}
