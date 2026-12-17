#!/usr/bin/env bash
source "$(dirname "$0")/common.sh"
begin_build
if [[ ${MSYSTEM:-} == MINGW64 ]]; then
    prefix=/mingw64
    dump=objdump
    compile "$out/build-windows"
    exe="$out/build-windows/PulseLab.exe"
    test_runner=()
elif [[ $(uname -s) == Linux ]]; then
    cross=${PULSELAB_CROSS:-"$out/toolchain"}
    [[ -d "$cross/mingw64/lib/pkgconfig" ]] || fail "Укажите PULSELAB_CROSS по инструкции в README.md."
    cross=$(realpath "$cross")
    prefix="$cross/mingw64"
    export PATH="$cross/usr/bin:$PATH"
    export PKG_CONFIG_LIBDIR="$prefix/lib/pkgconfig" PKG_CONFIG_SYSROOT_DIR="$cross"
    unset PKG_CONFIG_PATH
    dump=x86_64-w64-mingw32-objdump
    compile "$out/build-cross" -DCMAKE_SYSTEM_NAME=Windows \
        -DCMAKE_C_COMPILER=x86_64-w64-mingw32-gcc -DCMAKE_CXX_COMPILER=x86_64-w64-mingw32-g++
    exe="$out/build-cross/PulseLab.exe"
    test_runner=(env WINEPREFIX="$out/wine" WINEDEBUG=-all WINEDLLOVERRIDES=mscoree,mshtml= timeout 90 xvfb-run -a wine)
else
    fail "Нужен терминал MSYS2 MINGW64 или Linux с MinGW."
fi

pkg="$tmp/PulseLab"
mkdir -p "$pkg/platforms" "$pkg/licenses/hidapi"
cp "$exe" "$pkg/"
cp "$prefix/share/qt6/plugins/platforms/qwindows.dll" "$pkg/platforms/"
printf '[Paths]\nPlugins=.\n' > "$pkg/qt.conf"
cp third_party/hidapi/LICENSE* "$pkg/licenses/hidapi/"
cp scripts/NOTICE.txt "$pkg/"

# Обходим таблицы импорта EXE и плагина Qt, затем всех найденных DLL.
declare -A dlls=() seen=()
for file in "$prefix"/bin/*.dll; do
    name=${file##*/}
    dlls[${name,,}]=$file
done
queue=("$pkg/PulseLab.exe" "$pkg/platforms/qwindows.dll")
for ((i=0; i<${#queue[@]}; ++i)); do
    LC_ALL=C "$dump" -p "${queue[i]}" > "$tmp/imports"
    while read -r name; do
        key=${name,,}
        [[ -z ${seen[$key]:-} ]] || continue
        seen[$key]=1
        file=${dlls[$key]:-}
        if [[ -z $file ]]; then
            case $key in lib*|qt6*|zlib*) fail "Не найдена DLL: $name" ;; esac
            continue
        fi
        cp "$file" "$pkg/"
        queue+=("$file")
    done < <(awk '/DLL Name:/ {sub(/\r$/, "", $3); print $3}' "$tmp/imports")
done
for dep in qt6-base brotli bzip2 double-conversion freetype gettext-runtime glib2 graphite2 \
    harfbuzz icu libb2 libffi libgcc libiconv libpng libstdc++ libwinpthread md4c pcre2 zlib zstd; do
    if [[ -d "$prefix/share/licenses/$dep" ]]; then
        cp -R "$prefix/share/licenses/$dep" "$pkg/licenses/"
    fi
done
# Проверяем именно переносимый комплект, без DLL из PATH разработчика.
if [[ ${MSYSTEM:-} == MINGW64 ]]; then
    (cd "$pkg"; PATH=/usr/bin:/c/Windows/System32:/c/Windows ./PulseLab.exe --self-test)
else
    (cd "$pkg"; "${test_runner[@]}" ./PulseLab.exe --self-test)
fi
(cd "$tmp"; cmake -E tar cf "$windows" --format=zip PulseLab)
finish_build "$windows"
