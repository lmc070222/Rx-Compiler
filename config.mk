# Fill in these four commands. See README.md for how to fill in this.

# Build our Rx compiler (Java 21 + ANTLR). See compiler/Makefile.
BUILD = make -C compiler

# Semantic tests: exit 0 to accept {source}, 1 to reject it.
# At the current milestone this runs parse + AST construction; the full
# semantic checker (name resolution, typing, ...) is the next step.
SEMANTIC = ./compiler/rxc --stage semantic {source}

# LLVM IR tests: write LLVM IR to {output}; the runner lowers it with Clang.
IR = ./compiler/rxc --stage ir {source} -o {output}

# Codegen/optimization tests: compile {source} into RV32IM assembly {output}.
CODEGEN = ./compiler/rxc --stage codegen {source} -o {output}

# Required alongside CODEGEN: run RV32IM assembly in REIMU.
RUN = xmake run -P vendor/REIMU reimu --memory=256M --stack=1M \
    -f {output} -o {stdout} -p {profile} 1>&2
