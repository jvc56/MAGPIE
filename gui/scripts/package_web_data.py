#!/usr/bin/env python3
"""Copy the data the web engine needs into the web build's data directory.

api/web-worker/engine-worker.js reads manifest.json there: the files every
game needs ("common"), and each lexicon's files, which it downloads the first
time a request names that lexicon. Only what a game uses is listed, never
word maps or rack tables, which the web build plays without.

The lexica and their files are gui/data-manifest.json's (D36): every lexicon
in the pinned MAGPIE-DATA commit, with its checksums. Each file comes from
--source when it is there with the pinned checksum, and is otherwise
downloaded from that commit.

    python3 gui/scripts/package_web_data.py                  # every lexicon
    python3 gui/scripts/package_web_data.py CSW24 NWL23 --source data
"""
import argparse
import hashlib
import json
import shutil
import sys
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
MANIFEST = ROOT / "gui" / "data-manifest.json"
# Share links' frozen files, fetched when a link is made or opened. They are
# real copies (MAGPIE-DATA links them to its lexica, which may move on).
SHARE_LINK_FILES = [
    f"xs/english-v1/{lexicon}.{extension}"
    for lexicon in ["CSW24", "NWL23"]
    for extension in ["kwg", "klv2", "xsw.json.gz"]
]


def sha256_of(path):
    digest = hashlib.sha256()
    with open(path, "rb") as stream:
        for chunk in iter(lambda: stream.read(1 << 20), b""):
            digest.update(chunk)
    return digest.hexdigest()


def place(entry, source, destination, base_url):
    """Copies or downloads one manifest file to destination, checked.
    Returns whether it was downloaded."""
    target = destination / entry["path"]
    target.parent.mkdir(parents=True, exist_ok=True)
    if target.is_file() and sha256_of(target) == entry["sha256"]:
        return False
    local = source / entry["path"]
    if local.is_file() and sha256_of(local) == entry["sha256"]:
        shutil.copyfile(local, target)
        return False
    partial = target.with_name(target.name + ".partial")
    url = f"{base_url}/{entry['source']}"
    with urllib.request.urlopen(url) as response, open(partial, "wb") as out:
        shutil.copyfileobj(response, out)
    if sha256_of(partial) != entry["sha256"]:
        partial.unlink()
        raise SystemExit(f"{url} does not have the pinned sha256")
    partial.replace(target)
    return True


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("lexica", nargs="*",
                        help="lexica to package (default: every one in the manifest)")
    parser.add_argument("--source", type=Path, default=ROOT / "data")
    parser.add_argument("--destination", type=Path,
                        default=ROOT / "gui" / "public" / "data")
    args = parser.parse_args()
    manifest = json.loads(MANIFEST.read_text())
    by_name = {lexicon["name"]: lexicon for lexicon in manifest["lexica"]}
    names = args.lexica or list(by_name)
    unknown = [name for name in names if name not in by_name]
    if unknown:
        raise SystemExit(f"Not in {MANIFEST.name}: {', '.join(unknown)}")
    source = args.source.resolve()
    destination = args.destination.resolve()
    base_url = manifest["baseUrl"]

    entries = []
    files = {entry["path"]: entry for entry in manifest["common"]}
    for name in names:
        lexicon = by_name[name]
        lexicon_files = manifest["distributions"][lexicon["distribution"]] + lexicon["files"]
        for entry in lexicon_files:
            files[entry["path"]] = entry
        entries.append({
            "name": name,
            "distribution": lexicon["distribution"],
            "files": [entry["path"] for entry in lexicon_files],
            "bytes": sum(entry["bytes"] for entry in lexicon_files),
            # What a word map the browser built and kept is checked against.
            "kwgSha256": next(entry["sha256"] for entry in lexicon["files"]
                              if entry["path"] == f"lexica/{name}.kwg"),
        })
    downloaded = 0
    for entry in sorted(files.values(), key=lambda entry: entry["path"]):
        if place(entry, source, destination, base_url):
            downloaded += 1
            print(f"  downloaded {entry['path']}", file=sys.stderr)

    share_missing = [path for path in SHARE_LINK_FILES if not (source / path).is_file()]
    if share_missing:
        print(f"Share links won't work: missing {', '.join(share_missing)} under {source} "
              "(copy MAGPIE-DATA's data/xs, resolving its links)")
    else:
        for path in SHARE_LINK_FILES:
            target = destination / path
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(source / path, target)
    worker_manifest = {
        "version": 1,
        "common": [entry["path"] for entry in manifest["common"]],
        "lexica": entries,
    }
    (destination / "manifest.json").write_text(json.dumps(worker_manifest, indent=2) + "\n")
    total = sum(entry["bytes"] for entry in files.values())
    print(f"{len(entries)} lexica, {len(files)} files ({downloaded} downloaded), "
          f"{total / 1048576:.1f} MiB, in {destination}")


if __name__ == "__main__":
    main()
