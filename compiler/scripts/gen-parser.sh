#!/bin/sh
# Regenerate the ANTLR lexer/parser (C++ target) from grammar/*.g4.
#
# Only needed after editing the grammar; the generated sources under gen/ are
# kept in the repository and the normal build (make) does not run this script.
#
# Requires: java (to run the ANTLR tool). The tool jar is downloaded on first
# use into compiler/lib/.
set -eu

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
LIB="$ROOT/compiler/lib"
JAR="$LIB/antlr-4.13.2-complete.jar"
GEN="$ROOT/compiler/gen"

mkdir -p "$LIB" "$GEN/grammar" "$GEN/rx/frontend"

if [ ! -f "$JAR" ]; then
    echo "Downloading ANTLR 4.13.2 ..."
    curl -sL -o "$JAR" https://repo1.maven.org/maven2/org/antlr/antlr4/4.13.2/antlr4-4.13.2-complete.jar
fi

# Grammar names "Lexer"/"Parser" would clash with the ANTLR runtime base
# classes, so generate them as RxLexer/RxParser.
sed 's/^lexer grammar Lexer;/lexer grammar RxLexer;/' "$ROOT/grammar/Lexer.g4" > "$GEN/grammar/RxLexer.g4"
sed -e 's/^parser grammar Parser;/parser grammar RxParser;/' \
    -e 's/tokenVocab=Lexer/tokenVocab=RxLexer/' "$ROOT/grammar/Parser.g4" > "$GEN/grammar/RxParser.g4"

cd "$GEN/grammar"
java -jar "$JAR" -Dlanguage=Cpp -o ../rx/frontend -visitor -no-listener RxLexer.g4
java -jar "$JAR" -Dlanguage=Cpp -o ../rx/frontend -lib ../rx/frontend -visitor -no-listener RxParser.g4

echo "Parser regenerated under $GEN/rx/frontend"
