#!/usr/bin/env bash
# Lua 5.4.7's release tarball, extracted to third_party/lua-5.4 (or $1).
# `make download-lua` runs it and then patches luaconf.h; release.yml runs
# both steps itself. www.lua.org does not always answer CI runners, so the
# tarball is kept in LUA_TGZ_CACHE (default ~/.cache/picodeck, which the
# workflows persist with actions/cache) and checked against its SHA-256.
# When lua.org fails, the same file comes from Debian's and then Fedora's
# source archives.
set -euo pipefail
# macOS: its sha256sum has no -c, so shasum goes first; minimal Linux images may have only sha256sum.
sha256_check() {
  if command -v shasum >/dev/null 2>&1; then shasum -a 256 -c --quiet; else sha256sum -c --quiet; fi
}
LUA_VERSION=5.4.7
LUA_TGZ_SHA256=9fbf5e28ef86c69858f6d3d34eccc32e911c1a28b4120ff3e84aaa70cfbf1e30
LUA_TGZ_SHA512=98c5c8978dfdf867e37e9eb3b3ec83dee92d199243b5119505da83895e33f10d43c841be6a7d3b106daba8a0b2bd25fe099ebff8f87831dcc55c79c78b97d8b8
dest="${1:-third_party/lua-5.4}"
cache="${LUA_TGZ_CACHE:-$HOME/.cache/picodeck}"
tgz="$cache/lua-$LUA_VERSION.tar.gz"
sources=(
  "https://www.lua.org/ftp/lua-$LUA_VERSION.tar.gz"
  "https://deb.debian.org/debian/pool/main/l/lua5.4/lua5.4_$LUA_VERSION.orig.tar.gz"
  "https://src.fedoraproject.org/repo/pkgs/lua/lua-$LUA_VERSION.tar.gz/sha512/$LUA_TGZ_SHA512/lua-$LUA_VERSION.tar.gz"
)
mkdir -p "$cache"
if ! echo "$LUA_TGZ_SHA256  $tgz" | sha256_check >/dev/null 2>&1; then
  fetched=
  for url in "${sources[@]}"; do
    if curl -fL --retry 2 --retry-delay 5 --retry-all-errors --connect-timeout 20 \
         --speed-limit 1024 --speed-time 60 --max-time 300 "$url" -o "$tgz.part" &&
       echo "$LUA_TGZ_SHA256  $tgz.part" | sha256_check; then
      mv "$tgz.part" "$tgz"
      fetched=1
      break
    fi
    echo "  Lua $LUA_VERSION: $url failed; trying the next source" >&2
  done
  rm -f "$tgz.part"
  if [ -z "$fetched" ]; then
    echo "Lua $LUA_VERSION: every source failed" >&2
    exit 1
  fi
fi
mkdir -p "$dest"
tar -xzf "$tgz" --strip-components=1 -C "$dest"
