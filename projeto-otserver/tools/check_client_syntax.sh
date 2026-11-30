#!/usr/bin/env bash
# Verificação de COMPILAÇÃO (somente sintaxe/tipos, -fsyntax-only) das unidades do OTClient que o Free
# Movement altera. NÃO linka e NÃO executa o cliente: não substitui o build completo (vcpkg + CMake)
# nem um teste no jogo. Serve para pegar erro de compilação sem montar o ambiente inteiro.
#
# Uso: tools/check_client_syntax.sh [unidade.cpp ...]     (padrão: as unidades alteradas na Fase 4)
# Requer (apt): g++ (C++23, gcc 13+), libasio-dev libabsl-dev libprotobuf-dev protobuf-compiler
#   nlohmann-json3-dev libphysfs-dev libopenal-dev libvorbis-dev libogg-dev libpugixml-dev libfmt-dev
#   liblzma-dev libinih-dev libparallel-hashmap-dev libutfcpp-dev libcpp-httplib-dev libglew-dev
#   libgl-dev uuid-dev libluajit-5.1-dev libssl-dev
# Baixa 3 headers de terceiros (GitHub) para um cache e gera os .pb.h com protoc.
set -u
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
SRC="$ROOT/client/src"
CACHE="${CLIENT_SYNTAX_CACHE:-${TMPDIR:-/tmp}/otc-syntax-cache}"
mkdir -p "$CACHE/stduuid"

fetch() { # arquivo-destino url
  [[ -s "$1" ]] || curl -sSfL -o "$1" "$2" || { echo "ERRO: não consegui baixar $2"; exit 2; }
}
fetch "$CACHE/obfuscate.h"        https://raw.githubusercontent.com/adamyaxley/Obfuscate/master/obfuscate.h
fetch "$CACHE/BS_thread_pool.hpp" https://raw.githubusercontent.com/bshoshany/thread-pool/master/include/BS_thread_pool.hpp
fetch "$CACHE/stduuid/uuid.h"     https://raw.githubusercontent.com/mariusbancila/stduuid/master/include/uuid.h
[[ -s "$CACHE/appearances.pb.h" ]] || protoc --proto_path="$SRC/protobuf" --cpp_out="$CACHE" "$SRC"/protobuf/*.proto || exit 2

UNITS=("$@")
[[ ${#UNITS[@]} -eq 0 ]] && UNITS=(client/creature.cpp client/game.cpp client/localplayer.cpp client/luafunctions.cpp \
  client/map.cpp client/tile.cpp client/mapview.cpp client/protocolgameparse.cpp client/protocolgamesend.cpp client/protocolgame.cpp)

fail=0
for u in "${UNITS[@]}"; do
  # -include memory: no build real o cabeçalho pré-compilado (PCH) já traz <memory>; aqui não há PCH.
  if out=$(cd "$SRC" && g++ -std=c++23 -fsyntax-only -include memory -DCLIENT -DNOMINMAX -DFRAMEWORK_GRAPHICS -DFRAMEWORK_SOUND \
      -DFRAMEWORK_XML -DFRAMEWORK_NET -DASIO_STANDALONE -DENABLE_DISCORD_RPC=0 -DVERSION=\"x\" -DBUILD_TYPE=\"Debug\" \
      -DBUILD_COMMIT=\"x\" -DBUILD_REVISION=\"x\" -I. -Iclient -I"$CACHE" -I/usr/include/luajit-2.1 "$u" 2>&1); then
    echo "OK        $u"
  else
    echo "ERRO      $u"; echo "$out" | grep -E "error" | head -5 | sed 's/^/    /'; fail=1
  fi
done
exit $fail
