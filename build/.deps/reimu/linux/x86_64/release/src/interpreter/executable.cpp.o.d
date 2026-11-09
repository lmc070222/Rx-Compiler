{
    depfiles_format = "gcc",
    files = {
        "src/interpreter/executable.cpp"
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
    depfiles = "executable.o: src/interpreter/executable.cpp  include/interpreter/executable.h include/declarations.h  include/interpreter/forward.h include/interpreter/hint.h  include/riscv/register.h include/interpreter/device.h  include/config/counter.h include/utility/tagged.h  include/utility/deleter.h include/interpreter/exception.h  include/libc/forward.h include/riscv/abi.h include/interpreter/memory.h  include/interpreter/register.h include/riscv/command.h  include/simulation/executable.h include/general.h  include/utility/error.h include/fmtlib.h\
"
}