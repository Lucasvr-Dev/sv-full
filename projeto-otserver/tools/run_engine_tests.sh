#!/usr/bin/env bash
# Testes de INTEGRAÇÃO do Free Movement contra o engine real do TFS (Game/Map/Tile/Player/itens).
# Precisa de um build do servidor já feito (ninja) em <diretório-de-build>, gerado com o CMake do
# servidor. O teste é compilado com as mesmas flags e linkado com os objetos do servidor, menos
# otserv.cpp (que tem o main). Executa a partir de server/ (usa config.lua e data/).
# Uso: tools/run_engine_tests.sh <diretório-de-build> [teste.cpp ...]
set -eu
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BUILD="$(cd "${1:?uso: $0 <diretório-de-build> [teste.cpp ...]}" && pwd)"; shift || true
TESTS=("$@"); [[ ${#TESTS[@]} -eq 0 ]] && TESTS=(physicssystem_engine_test.cpp)
OUT="$(mktemp -d)"; trap 'rm -rf "$OUT"' EXIT

COMPILE="$(cd "$BUILD" && ninja -t commands tfs | grep -m1 'src/weapons.cpp.o -c')"
LINK="$(cd "$BUILD" && ninja -t commands tfs | tail -1)"
[[ -n "$COMPILE" && -n "$LINK" ]] || { echo "build do tfs não encontrado em $BUILD (rode o ninja antes)"; exit 2; }

rc=0
for t in "${TESTS[@]}"; do
  name="${t%.cpp}"
  c="$(sed -E "s# -MD -MT [^ ]+ -MF [^ ]+##; s# -o [^ ]+ -c [^ ]+# -I$ROOT/server/src -o $OUT/$name.o -c $ROOT/server/tests/$t#" <<<"$COMPILE")"
  l="$(sed -E "s#^: && ##; s# && :\$##; s# -o tfs # -o $OUT/$name #; s# [^ ]*otserv\.cpp\.o##; s#\$# $OUT/$name.o#" <<<"$LINK")"
  echo "--- compilando $t"
  if ! log="$(cd "$BUILD" && eval "$c" 2>&1)"; then
    echo "$log" | grep -E "error" | head -20; echo "FALHOU (compilação)  $name"; rc=1; continue
  fi
  if ! log="$(cd "$BUILD" && eval "$l" 2>&1)"; then
    echo "$log" | grep -E "error|undefined reference" | head -20; echo "FALHOU (link)  $name"; rc=1; continue
  fi
  [[ -n "${KEEP_BINARY_DIR:-}" ]] && cp "$OUT/$name" "$KEEP_BINARY_DIR/" # p/ depurar com gdb
  echo "--- executando $name"
  if (cd "$ROOT/server" && "$OUT/$name"); then echo "PASSOU               $name"; else echo "FALHOU (execução)    $name"; rc=1; fi
done
exit $rc
