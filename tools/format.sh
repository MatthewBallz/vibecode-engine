#!/usr/bin/env bash
# Check by default. Only --write modifies the working tree.
set -euo pipefail
cd "$(dirname "$0")/.."
formatter=${CLANG_FORMAT:-clang-format}
"$formatter" --version
paths=('app/*' 'src/*' 'tests/*' 'tools/*')
case "${1:---check}" in
  --check) flags=(--dry-run --Werror) ;;
  --write) flags=(-i) ;;
  --staged)
    git diff --cached --name-only --diff-filter=ACMR -z -- "${paths[@]}" |
      while IFS= read -r -d '' path; do
        case "$path" in
          *.cpp|*.c|*.cc|*.cxx|*.h|*.hpp|*.inl)
            git show ":$path" | "$formatter" --assume-filename="$path" --dry-run --Werror ;;
        esac
      done
    exit 0 ;;
  *) echo 'Usage: tools/format.sh [--check|--write|--staged]' >&2; exit 2 ;;
esac
files=()
while IFS= read -r -d '' path; do
  case "$path" in
    *.cpp|*.c|*.cc|*.cxx|*.h|*.hpp|*.inl) [[ ! -f "$path" ]] || files+=("$path") ;;
  esac
done < <(git ls-files --cached --others --exclude-standard -z -- "${paths[@]}")
if ((${#files[@]})); then
  "$formatter" "${flags[@]}" -- "${files[@]}"
fi
