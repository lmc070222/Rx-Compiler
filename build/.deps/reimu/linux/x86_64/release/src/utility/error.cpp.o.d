{
    depfiles_format = "gcc",
    files = {
        "src/utility/error.cpp"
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
    depfiles = "error.o: src/utility/error.cpp include/utility/error.h include/fmtlib.h\
"
}