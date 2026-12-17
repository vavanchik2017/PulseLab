# Общие пути для Bash-скриптов PulseLab.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."
root=$PWD
out="$root/outputs"
linux=PulseLab-linux-x86_64.tar.gz
windows=PulseLab-windows-x86_64.zip

fail() { echo "$*" >&2; exit 1; }

revision() {
    if ! git rev-parse --verify HEAD >/dev/null 2>&1; then
        echo unversioned
    elif [[ -n $(git status --porcelain --untracked-files=normal) ]]; then
        echo dirty
    else
        git rev-parse HEAD
    fi
}

begin_build() {
    mkdir -p "$out"
    commit=$(revision)
    tmp=$(mktemp -d "$out/.package.XXXXXXXX")
    trap 'rm -rf -- "$tmp"' EXIT
    mkdir "$tmp/PulseLab"
    cp README.md "$tmp/PulseLab/"
}

compile() {
    local build=$1
    shift
    cmake -S . -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release "$@"
    cmake --build "$build" --target PulseLab
}

finish_build() {
    local name=$1
    [[ $(revision) == "$commit" ]] || fail "Исходники изменились во время сборки. Повторите сборку."
    (cd "$tmp"; echo "$commit"; sha256sum "$name") > "$tmp/$name.meta"
    mv -f "$tmp/$name" "$out/"
    mv -f "$tmp/$name.meta" "$out/"
    echo "Готово: $out/$name ($commit)"
}
