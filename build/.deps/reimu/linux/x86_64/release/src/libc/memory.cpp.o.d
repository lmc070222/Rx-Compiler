{
    depfiles_format = "gcc",
    files = {
        "src/libc/memory.cpp"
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
    depfiles = "memory.o: src/libc/memory.cpp include/interpreter/memory.h  include/declarations.h include/interpreter/forward.h  include/utility/deleter.h include/interpreter/device.h  include/config/counter.h include/utility/tagged.h  include/interpreter/register.h include/riscv/register.h  include/libc/libc.h include/libc/forward.h include/riscv/abi.h  include/utility/magic.h include/libc/memory.h  include/interpreter/exception.h include/utility/error.h include/fmtlib.h  include/libc/utility.h include/interpreter/hint.h\
"
}