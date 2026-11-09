{
    depfiles_format = "gcc",
    files = {
        "src/linker/linker.cpp"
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
    depfiles = "linker.o: src/linker/linker.cpp include/linker/linker.h  include/declarations.h include/utility/any.h include/assembly/layout.h  include/assembly/forward.h include/riscv/register.h include/libc/libc.h  include/interpreter/forward.h include/libc/forward.h include/riscv/abi.h  include/utility/magic.h include/utility/error.h include/fmtlib.h\
"
}