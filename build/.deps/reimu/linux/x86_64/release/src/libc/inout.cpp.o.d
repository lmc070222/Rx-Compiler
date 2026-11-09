{
    depfiles_format = "gcc",
    files = {
        "src/libc/inout.cpp"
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
    depfiles = "inout.o: src/libc/inout.cpp include/declarations.h  include/interpreter/device.h include/config/counter.h  include/utility/tagged.h include/utility/deleter.h  include/interpreter/exception.h include/interpreter/forward.h  include/libc/forward.h include/riscv/abi.h include/interpreter/memory.h  include/interpreter/register.h include/riscv/register.h  include/libc/libc.h include/utility/magic.h include/libc/utility.h  include/fmtlib.h include/interpreter/hint.h\
"
}