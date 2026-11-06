#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

#include "rx/dumper.hpp"
#include "rx/frontend.hpp"
#include "rx/sema/checker.hpp"

namespace {

bool readFile(const std::string& path, std::string& out) {
    std::ifstream in(path);
    if (!in) {
        return false;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    out = ss.str();
    return true;
}

} // namespace

int main(int argc, char** argv) {
    std::string stage = "parse";
    bool dump = false;
    std::string sourcePath;

    for (int i = 1; i < argc; i++) {
        std::string arg = argv[i];
        if (arg == "--stage") {
            if (i + 1 < argc) {
                stage = argv[++i];
            }
        } else if (arg == "--dump-ast") {
            dump = true;
        } else if (arg == "-o") {
            i++; // output path: unused until codegen exists
        } else {
            sourcePath = arg;
        }
    }

    if (sourcePath.empty()) {
        std::cerr << "usage: rxc [--stage parse|semantic|codegen] [--dump-ast] <file.rx>\n";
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
        for (const std::string& e : result.errors) {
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
        for (const auto& d : checker.diagnostics()) {
            std::cerr << sourcePath << ":" << d.line << ":" << d.col << ": " << d.message << "\n";
        }
        return accepted ? 0 : 1;
    }
    if (stage == "codegen") {
        std::cerr << "rxc: code generation is not implemented yet\n";
        return 2;
    }
    std::cerr << "rxc: unknown stage `" << stage << "`\n";
    return 2;
}
