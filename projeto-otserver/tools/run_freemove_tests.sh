#!/usr/bin/env bash
# Roda os testes autônomos do Free Movement (sem precisar compilar o TFS nem o OTClient).
# Uso: tools/run_freemove_tests.sh [--sanitize]
# Saída: PASSOU / FALHOU / NÃO EXECUTADO por teste. Código de saída != 0 se algum falhar.
set -u
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT
CXX="${CXX:-g++}"
FLAGS=(-std=c++17 -Wall -Wextra -Werror)
[[ "${1:-}" == "--sanitize" ]] && FLAGS+=(-O1 -g -fsanitize=undefined,address -fno-sanitize-recover=all)

pass=0; fail=0; skip=0; known=0
run() { # nome | diretório | fontes... (-I e demais flags já em FLAGS_EXTRA)
  local name="$1" dir="$2"; shift 2
  local id="${name//\//_}"
  if ! (cd "$ROOT/$dir" && "$CXX" "${FLAGS[@]}" "$@" -o "$OUT/$id") 2>"$OUT/$id.log"; then
    echo "FALHOU (compilação)  $name"; sed 's/^/    /' "$OUT/$id.log" | head -5; fail=$((fail+1)); return
  fi
  if "$OUT/$id" >"$OUT/$id.out" 2>&1; then
    echo "PASSOU               $name  ($(tail -1 "$OUT/$id.out"))"; pass=$((pass+1))
  else
    echo "FALHOU (execução)    $name"; tail -5 "$OUT/$id.out" | sed 's/^/    /'; fail=$((fail+1))
  fi
}

# Servidor
run server/physicalposition        server -Isrc tests/physicalposition_test.cpp
run server/physicalposition_compat server -Isrc tests/physicalposition_compat_test.cpp
run server/physicsbody             server -Isrc tests/physicsbody_test.cpp src/physicsbody.cpp
run server/freemoveprotocol        server -Isrc tests/freemoveprotocol_test.cpp
# Cliente (agora com o próprio freemoveprotocol.h, sem depender do diretório do servidor)
run client/physicalposition        client -Isrc/client tests/physics/physicalposition_test.cpp
run client/freemoveinput           client -Isrc/client tests/freemove/freemoveinput_test.cpp
run client/freemoverender          client -Isrc/client tests/freemove/freemoverender_test.cpp
run client/freemove_sim            client -Isrc/client -I../server/src tests/freemove/freemove_sim_test.cpp ../server/src/physicsbody.cpp

# Testes que dependem do engine completo ou de Lua: não rodam aqui.
echo "EM OUTRO RUNNER       server/freemove_netmessage e server/freemove_network (precisam do engine: tools/run_engine_tests.sh <build> freemove_netmessage_test.cpp freemove_network_test.cpp)"
if command -v luajit >/dev/null 2>&1; then
  if (cd "$ROOT/client" && luajit tests/freemove/walk_lua_test.lua >"$OUT/walk_lua.out" 2>&1); then
    echo "PASSOU               client/walk_lua"; pass=$((pass+1))
  elif ! grep -q "freeMove\|FreeMove\|freemove" "$ROOT/client/modules/game_walk/walk.lua"; then
    # O teste espera um walk.lua com modo free-move; o deste repositório ainda não tem (Fase 4).
    echo "FALHA CONHECIDA      client/walk_lua (walk.lua sem modo free-move: Fase 4)"; known=$((known+1))
  else
    echo "FALHOU               client/walk_lua"; tail -3 "$OUT/walk_lua.out" | sed 's/^/    /'; fail=$((fail+1))
  fi
else
  echo "NÃO EXECUTADO        client/walk_lua (luajit ausente)"; skip=$((skip+1))
fi

echo "---- passou=$pass falhou=$fail não-executado=$skip falha-conhecida=$known"
[[ $fail -eq 0 ]]
