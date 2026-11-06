# Rx compiler build (C++17 + ANTLR4 C++ runtime).
#
# Builds the vendored ANTLR runtime (compiler/vendor/antlr4-runtime), the
# generated parser (compiler/gen, regenerable via scripts/gen-parser.sh) and
# our sources into a single `rxc` binary. No Java needed for building.

CXX ?= g++
STD := -std=c++17
CXXFLAGS ?= -O2
DEPFLAGS := -MMD -MP
CPPFLAGS := -I src -I gen/rx/frontend -I vendor/antlr4-runtime/src

RUNTIME_SRCS := $(shell find vendor/antlr4-runtime/src -name '*.cpp')
GEN_SRCS := gen/rx/frontend/RxLexer.cpp \
	gen/rx/frontend/RxParser.cpp \
	gen/rx/frontend/RxParserVisitor.cpp \
	gen/rx/frontend/RxParserBaseVisitor.cpp
SRC_SRCS := $(shell find src -name '*.cpp')

BUILD := build
OBJS := $(patsubst %.cpp,$(BUILD)/%.o,$(RUNTIME_SRCS) $(GEN_SRCS) $(SRC_SRCS))

.PHONY: all clean selftest

all: rxc

$(BUILD)/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(STD) $(CXXFLAGS) $(DEPFLAGS) $(CPPFLAGS) -c $< -o $@

rxc: $(OBJS)
	$(CXX) $(STD) $(OBJS) -o $@
	@echo "Built ./rxc"

selftest: rxc
	./scripts/selftest.sh

clean:
	rm -rf $(BUILD) rxc

-include $(OBJS:.o=.d)
