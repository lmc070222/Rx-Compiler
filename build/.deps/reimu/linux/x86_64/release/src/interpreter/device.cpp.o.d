{
    depfiles_format = "gcc",
    files = {
        "src/interpreter/device.cpp"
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
    depfiles = "device.o: src/interpreter/device.cpp include/interpreter/device.h  include/config/counter.h include/utility/tagged.h include/declarations.h  include/utility/deleter.h include/config/config.h  include/simulation/dcache.h include/utility/error.h include/fmtlib.h  include/simulation/predictor.h  include/simulation/implement/predictor_impl.h  include/simulation/implement/predictor_decl.h include/utility/misc.h\
"
}