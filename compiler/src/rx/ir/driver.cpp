#include "rx/ir/driver.hpp"

#include <cstdio>   
#include <cstdlib>     
#include <filesystem> 
#include <fstream>   
#include <sstream>
#include <unistd.h>    
namespace rx::ir {
namespace {

// 把路径包成 shell 单引号字符串，避免路径中的空格/特殊字符破坏命令。
std::string shellQuote(const std::string& s) {
    std::string out = "'";
    for (char c : s) {
        if (c == '\'') {
            out += "'\\''"; // 结束单引号、转义单引号、重新开始
        } else {
            out += c;
        }
    }
    out += "'";
    return out;
}

std::string resolveClang(const std::string& explicitPath) {
    if (!explicitPath.empty()) {
        return explicitPath;
    }
    if (const char* env = std::getenv("RXC_CLANG")) {
        if (*env != '\0') {
            return env;
        }
    }
    return "clang";
}
} // namespace

bool emitAssembly(const std::string& ir, const DriverOptions& options,
                  std::string& error) {
    if (options.outputPath.empty()) {
        error = "missing output path";
        return false;
    }

    // 临时 IR 路径：
    // - --keep-ir 时放在输出旁边，方便人工检查；
    // - 否则放系统临时目录，并用 pid 避免并发覆盖。
    std::filesystem::path irPath;
    try {
        if (options.keepIR) {
            irPath = std::filesystem::path(options.outputPath + ".ll");
        } else {
            irPath = std::filesystem::temp_directory_path() /
                     ("rxc-" + std::to_string(::getpid()) + ".ll");
        }
    } catch (const std::exception& e) {
        error = std::string("cannot create temp path: ") + e.what();
        return false;
    }

    {
        std::ofstream out(irPath);
        if (!out) {
            error = "cannot write IR file: " + irPath.string();
            return false;
        }
        out << ir;
        if (!out) {
            error = "failed while writing IR file: " + irPath.string();
            return false;
        }
    }

    const std::string clang = resolveClang(options.clang);
    std::ostringstream cmd;
    cmd << shellQuote(clang)
        << " -target riscv32-unknown-elf"
        << " -march=rv32im -mabi=ilp32 -O0 -S"
        << " -Wno-override-module" // M3.0 实测 triple 会被规范化
        << " " << shellQuote(irPath.string())
        << " -o " << shellQuote(options.outputPath);

    const int rc = std::system(cmd.str().c_str());
    if (!options.keepIR) {
        std::remove(irPath.string().c_str()); // 无论成功失败都清理临时文件
    }

    if (rc != 0) {
        error = "clang failed (exit " + std::to_string(rc) + "): " + cmd.str();
        return false;
    }
    return true;
}

} // namespace rx::ir
