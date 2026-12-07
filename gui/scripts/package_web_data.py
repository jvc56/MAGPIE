#!/usr/bin/env python3
"""Copy the data the web engine needs into the web build's data directory.

api/web-worker/engine-worker.js reads manifest.json there: the files every
game needs ("common"), and each lexicon's files, which it downloads the first
time a request names that lexicon. Only what a game uses is listed, never
word maps or rack tables, which the web build plays without.

    python3 gui/scripts/package_web_data.py                  # CSW24 NWL23 FRA20
    python3 gui/scripts/package_web_data.py CSW24 --source data
"""
import argparse
import json
import shutil
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
DEFAULT_LEXICA = ["CSW24", "NWL23", "FRA20"]
COMMON = ["layouts/standard15.txt"]
# Share links' frozen files, fetched when a link is made or opened. They are
# real copies (MAGPIE-DATA links them to its lexica, which may move on).
SHARE_LINK_FILES = [
    f"xs/english-v1/{lexicon}.{extension}"
    for lexicon in ["CSW24", "NWL23"]
    for extension in ["kwg", "klv2", "xsw.json.gz"]
]

# The engine's lexicon-name prefixes and their letter distributions
# (ld_get_default_name_from_lexicon_name in src/ent/letter_distribution.h).
DISTRIBUTION_PREFIXES = [
    ("english", ["CSW", "NWL", "OSPD", "OSW", "TWL", "America", "CEL"]),
    ("german", ["RD"]),
    ("norwegian", ["NSF"]),
    ("catalan", ["DISC"]),
    ("french", ["FRA"]),
    ("polish", ["OSPS"]),
    ("dutch", ["DSW"]),
]


def distribution_of(lexicon):
    for distribution, prefixes in DISTRIBUTION_PREFIXES:
        if any(lexicon.startswith(prefix) for prefix in prefixes):
            return distribution
    raise SystemExit(f"{lexicon}: no known letter distribution")


def lexicon_files(source, lexicon, distribution):
    required = [
        f"lexica/{lexicon}.kwg",
        f"lexica/{lexicon}.klv2",
        f"letterdistributions/{distribution}.csv",
        f"strategy/winpct_{distribution}.csv",
    ]
    optional = [
        f"strategy/{lexicon}.pat",
        f"strategy/{lexicon}_inftemp.csv",
        f"strategy/{lexicon}_pegadjust.csv",
    ]
    missing = [path for path in required if not (source / path).is_file()]
    if missing:
        raise SystemExit(
            f"{lexicon}: missing {', '.join(missing)} under {source} "
            "(run ./download_data.sh)")
    return required + [path for path in optional if (source / path).is_file()]


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("lexica", nargs="*", default=DEFAULT_LEXICA)
    parser.add_argument("--source", type=Path, default=ROOT / "data")
    parser.add_argument("--destination", type=Path,
                        default=ROOT / "gui" / "public" / "data")
    args = parser.parse_args()
    source = args.source.resolve()
    destination = args.destination.resolve()
    entries = []
    files = set(COMMON)
    for lexicon in args.lexica:
        distribution = distribution_of(lexicon)
        lexicon_paths = lexicon_files(source, lexicon, distribution)
        files.update(lexicon_paths)
        entries.append({
            "name": lexicon,
            "distribution": distribution,
            "files": lexicon_paths,
            "bytes": sum((source / path).stat().st_size for path in lexicon_paths),
        })
    share_missing = [path for path in SHARE_LINK_FILES if not (source / path).is_file()]
    if share_missing:
        print(f"Share links won't work: missing {', '.join(share_missing)} under {source} "
              "(copy MAGPIE-DATA's data/xs, resolving its links)")
    else:
        files.update(SHARE_LINK_FILES)
    for path in sorted(files):
        target = destination / path
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source / path, target)
    manifest = {"version": 1, "common": COMMON, "lexica": entries}
    (destination / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
    total = sum((source / path).stat().st_size for path in files)
    print(f"{len(files)} files, {total / 1048576:.1f} MiB, in {destination}")


if __name__ == "__main__":
    main()
