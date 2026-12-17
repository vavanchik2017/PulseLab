#!/usr/bin/env bash
source "$(dirname "$0")/common.sh"
tag=${1:-}
mode=${2:---dry-run}
usage="Использование: scripts/release.sh <v1.2|v1.2.3> [--dry-run|--draft|--publish]"
[[ $# -le 2 && $tag =~ ^v[0-9]+\.[0-9]+(\.[0-9]+)?$ ]] || fail "$usage"
case "$mode" in
    --dry-run|--draft|--publish) ;;
    *) fail "$usage" ;;
esac
commit=$(revision)
[[ $commit =~ ^[0-9a-f]{40,64}$ ]] || fail "Нужен чистый Git-репозиторий с коммитом."
cd "$out" || fail "Сначала выполните сборку."
assets=("$linux" "$windows")
for file in "${assets[@]}"; do
    [[ -s $file && -f $file.meta ]] || fail "Не найден $file или $file.meta"
    [[ $(head -1 "$file.meta") == "$commit" ]] || fail "Пересоберите $file из $commit"
    [[ $(sed -n '2p' "$file.meta") == "$(sha256sum "$file")" ]] || fail "Изменён $file"
done
sha256sum "${assets[@]}" > SHA256SUMS
sha256sum -c SHA256SUMS
assets+=(SHA256SUMS)
remote=$(git remote get-url origin 2>/dev/null || true)
if [[ $remote =~ ^(https://github\.com/|git@github\.com:|ssh://git@github\.com/)([a-zA-Z0-9_.-]+/[a-zA-Z0-9_.-]+)$ ]]; then
    repo=${BASH_REMATCH[2]%.git}
else
    fail "Укажите GitHub-репозиторий в origin."
fi
printf 'GitHub %s • %s • %s\n' "$repo" "$tag" "$commit"
if [[ $mode == --dry-run ]]; then
    echo "Локальная проверка завершена. Отправки не было."
    exit 0
fi
command -v gh >/dev/null || fail "Установите GitHub CLI (gh)."
# Для аннотированного тега сравниваем коммит, на который он указывает.
refs=$(git ls-remote --tags origin "refs/tags/$tag" "refs/tags/$tag^{}")
target=$(awk 'NR==1 {rev=$1} /\^\{\}$/ {rev=$1} END {print rev}' <<< "$refs")
[[ $target == "$commit" ]] || fail "На origin нет тега $tag для $commit. Проверьте тег перед публикацией."
args=(--repo "$repo" --verify-tag --title "PulseLab $tag" --generate-notes)
if [[ $mode == --draft ]]; then args+=(--draft); fi
gh release create "$tag" "${assets[@]}" "${args[@]}"
