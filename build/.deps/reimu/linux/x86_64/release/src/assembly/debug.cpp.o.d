{
    depfiles_format = "gcc",
    files = {
        "src/assembly/debug.cpp"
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
    depfiles = "debug.o: src/assembly/debug.cpp include/assembly/immediate.h  include/assembly/forward.h include/riscv/register.h  include/assembly/storage/immediate.h include/declarations.h  include/utility/ustring.h include/assembly/storage/command.h  include/assembly/storage/visitor.h include/general.h  include/assembly/storage/static.h include/fmtlib.h  include/utility/error.h\
"
}