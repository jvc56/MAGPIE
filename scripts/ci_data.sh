#!/usr/bin/env bash
# Makes the data that CI's tests read, which .github/actions/test-data caches.
#
#   scripts/ci_data.sh                  the lexica named below, with wordmaps
#   scripts/ci_data.sh --every-lexicon  adds the data release's other lexica
#
# A test that reads a lexicon not named here fails in CI, as its files are
# missing: add the lexicon. Each takes about 50 MB of the cache, most of it the
# wordmap, and all 28 took 1.5 GB, which every job waited for.
#
# Two tests, autoplay and wmp, go through every lexicon they find. The release
# tests on main get the rest with --every-lexicon, which is not cached.
set -euo pipefail

LEXICA="CSW21 CSW24 NWL20 NWL23 TWL98 FRA20 DISC2 OSPS49"
# Only their word graphs: the GUI's contract suite makes wordmaps of them.
WORD_GRAPHS="OSW1 OSW2"

cd "$(dirname "${BASH_SOURCE[0]}")/.."

# It deletes files from data/, where a developer may have others.
if [ "${GITHUB_ACTIONS:-}" != true ]; then
  echo "This is for CI, and deletes files from data/. Use ./download_data.sh && ./convert_lexica.sh" >&2
  exit 1
fi

./download_data.sh

others=()
for kwg in data/lexica/*.kwg; do
  lexicon=$(basename "$kwg" .kwg)
  if [[ " $LEXICA " != *" $lexicon "* ]]; then
    others+=("$lexicon")
  fi
done

# convert_lexica.sh goes on after a lexicon that fails. There are no Polish
# wordmaps.
convert() {
  ./convert_lexica.sh "$@"
  for lexicon in "$@"; do
    if [[ "$lexicon" != OSPS* ]] && [ ! -s "data/lexica/$lexicon.wmp" ]; then
      echo "::error::data/lexica/$lexicon.wmp was not made"
      exit 1
    fi
  done
}

if [ "${1:-}" = --every-lexicon ]; then
  convert "${others[@]}"
  exit 0
fi

for lexicon in "${others[@]}"; do
  for file in data/lexica/"$lexicon".* data/lexica/"${lexicon}"_*; do
    if [[ " $WORD_GRAPHS " != *" $lexicon "* || "$file" != *.kwg ]]; then
      rm -f "$file"
    fi
  done
done

# Files in the place of links, which Windows can't restore.
find data testdata -type l | while read -r link; do
  if [ -e "$link" ]; then
    cp -L "$link" "$link.copy"
    mv "$link.copy" "$link"
  else
    rm "$link"
  fi
done

# shellcheck disable=SC2086 # A list of names.
convert $LEXICA
