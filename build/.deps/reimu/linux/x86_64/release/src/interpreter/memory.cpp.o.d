{
    depfiles_format = "gcc",
    files = {
        "src/interpreter/memory.cpp"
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
    depfiles = "memory.o: src/interpreter/memory.cpp include/interpreter/memory.h  include/declarations.h include/interpreter/forward.h  include/utility/deleter.h include/interpreter/exception.h  include/libc/forward.h include/riscv/abi.h include/simulation/area.h  include/config/config.h include/interpreter/interval.h  include/libc/libc.h include/utility/magic.h include/linker/layout.h  include/utility/error.h include/fmtlib.h include/utility/misc.h\
"
}