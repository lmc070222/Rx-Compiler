{
    depfiles_format = "gcc",
    files = {
        "src/assembly/command.cpp"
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
    depfiles = "command.o: src/assembly/command.cpp include/assembly/storage/command.h  include/assembly/forward.h include/riscv/register.h  include/assembly/storage/immediate.h include/declarations.h  include/assembly/storage/visitor.h include/general.h  include/assembly/assembly.h include/assembly/exception.h  include/fmtlib.h include/assembly/frontend/match.h  include/assembly/frontend/parser.h include/assembly/frontend/token.h  include/assembly/immediate.h include/utility/ustring.h  include/utility/error.h include/utility/hash.h\
"
}