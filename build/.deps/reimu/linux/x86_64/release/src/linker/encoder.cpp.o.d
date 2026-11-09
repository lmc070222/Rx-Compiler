{
    depfiles_format = "gcc",
    files = {
        "src/linker/encoder.cpp"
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
    depfiles = "encoder.o: src/linker/encoder.cpp include/assembly/forward.h  include/riscv/register.h include/assembly/storage/command.h  include/assembly/storage/immediate.h include/declarations.h  include/assembly/storage/visitor.h include/general.h  include/assembly/storage/static.h include/fmtlib.h include/libc/libc.h  include/interpreter/forward.h include/libc/forward.h include/riscv/abi.h  include/utility/magic.h include/linker/estimate.h  include/linker/evaluate.h include/assembly/immediate.h  include/utility/ustring.h include/linker/exception.h  include/linker/linker.h include/utility/any.h include/utility/cast.h  include/utility/error.h include/linker/layout.h include/linker/visitor.h  include/riscv/command.h\
"
}