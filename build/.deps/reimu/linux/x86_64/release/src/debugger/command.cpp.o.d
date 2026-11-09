{
    depfiles_format = "gcc",
    files = {
        "src/debugger/command.cpp"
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
    depfiles = "command.o: src/debugger/command.cpp include/riscv/command.h  include/declarations.h include/fmtlib.h include/riscv/register.h  include/simulation/debug.h include/assembly/storage/immediate.h  include/assembly/forward.h include/interpreter/memory.h  include/interpreter/forward.h include/utility/deleter.h  include/interpreter/register.h include/libc/libc.h  include/libc/forward.h include/riscv/abi.h include/utility/magic.h  include/linker/layout.h include/utility/ustring.h\
"
}