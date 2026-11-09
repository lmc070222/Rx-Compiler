{
    depfiles_format = "gcc",
    files = {
        "src/frontend/immediate.cpp"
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
    depfiles = "immediate.o: src/frontend/immediate.cpp include/assembly/immediate.h  include/assembly/forward.h include/riscv/register.h  include/assembly/storage/immediate.h include/declarations.h  include/utility/ustring.h include/assembly/exception.h include/fmtlib.h  include/assembly/frontend/match.h include/assembly/frontend/parser.h  include/assembly/frontend/token.h include/utility/cast.h  include/utility/error.h\
"
}