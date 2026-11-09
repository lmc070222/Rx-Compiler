{
    depfiles_format = "gcc",
    files = {
        "src/interpreter/midend.cpp"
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
    depfiles = "midend.o: src/interpreter/midend.cpp include/assembly/layout.h  include/assembly/forward.h include/riscv/register.h  include/declarations.h include/config/config.h include/utility/deleter.h  include/interpreter/interpreter.h include/utility/any.h  include/linker/layout.h include/linker/linker.h include/utility/error.h  include/fmtlib.h\
"
}