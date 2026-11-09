{
    depfiles_format = "gcc",
    files = {
        "src/utility/config.cpp"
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
    depfiles = "config.o: src/utility/config.cpp include/config/config.h  include/declarations.h include/utility/deleter.h  include/config/argument.h include/fmtlib.h include/config/counter.h  include/utility/tagged.h include/config/default.h include/utility/cast.h  include/utility/error.h\
"
}