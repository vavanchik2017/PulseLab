#!/usr/bin/env bash
source "$(dirname "$0")/common.sh"
[[ $(uname -sm) == 'Linux x86_64' ]] || fail "Нужен Linux x86_64."
begin_build
build="$out/build-linux"
compile "$build"
ctest --test-dir "$build" --output-on-failure
cp "$build/PulseLab" "$tmp/PulseLab/"
tar -czf "$tmp/$linux" -C "$tmp" PulseLab
finish_build "$linux"
