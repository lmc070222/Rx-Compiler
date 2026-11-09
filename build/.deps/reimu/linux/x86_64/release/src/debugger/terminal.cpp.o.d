{
    depfiles_format = "gcc",
    files = {
        "src/debugger/terminal.cpp"
    },
    values = {
        "/usr/bin/g++",
        {
            "-m64",
            "-fvisibility=hidden",
            "-fvisibility-inlines-hidden",
            "-Wall",
            "-Wextra",
            "-Werror",
            "-Wpedantic",
            "-O3",
            "-std=c++23",
            "-Iinclude",
            "-isystem",
            "/home/lmc123456/.xmake/packages/f/fmt/12.2.0/63ee3836c55c4efba77d98c480b4ecd3/include",
            "-Wswitch-default",
            "-Wno-gnu-zero-variadic-macro-arguments",
            "-DNDEBUG"
        }
    },
    depfiles = "terminal.o: src/debugger/terminal.cpp include/assembly/exception.h  include/fmtlib.h include/assembly/frontend/lexer.h  include/assembly/frontend/token.h include/assembly/frontend/match.h  include/assembly/frontend/parser.h include/assembly/storage/immediate.h  include/assembly/forward.h include/riscv/register.h  include/declarations.h include/assembly/immediate.h  include/utility/ustring.h include/interpreter/exception.h  include/interpreter/forward.h include/libc/forward.h include/riscv/abi.h  include/simulation/debug.h include/interpreter/memory.h  include/utility/deleter.h include/interpreter/register.h  include/libc/libc.h include/utility/magic.h include/linker/layout.h  include/utility/cast.h include/utility/error.h include/utility/hash.h\
"
}