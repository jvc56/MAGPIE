#!/usr/bin/env python3
"""Write gui/data-manifest.json: the files the desktop app downloads, pinned
to one MAGPIE-DATA commit (D45).

Each lexicon lists its word graph, leaves and optional tables; each letter
distribution its letters and win percentages; "common" what every game needs.
Every file carries its size and SHA-256, which the engine checks as it
downloads. Symlinks in MAGPIE-DATA are resolved to the file they name, since
a raw download of a link is the link's text. .rvt files and *_super21 files
are left out.

    python3 gui/scripts/make_data_manifest.py              # MAGPIE-DATA main
    python3 gui/scripts/make_data_manifest.py --commit SHA

It downloads every listed file once to hash it (about 200 MB).
"""
import argparse
import base64
import hashlib
import json
import posixpath
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
REPOSITORY = "jvc56/MAGPIE-DATA"
API = f"https://api.github.com/repos/{REPOSITORY}"
RAW = f"https://raw.githubusercontent.com/{REPOSITORY}"
COMMON = ["layouts/standard15.txt"]
OPTIONAL_TABLES = ["{lexicon}.pat", "{lexicon}_inftemp.csv", "{lexicon}_pegadjust.csv"]

# The engine's lexicon-name prefixes and their letter distributions
# (ld_get_default_name_from_lexicon_name in src/ent/letter_distribution.h).
DISTRIBUTION_PREFIXES = [
    ("english", ["CSW", "NWL", "OSPD", "OSW", "TWL", "WOW", "America", "CEL"]),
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
    return None


def get_json(url):
    request = urllib.request.Request(url, headers={"User-Agent": "magpie-data-manifest"})
    with urllib.request.urlopen(request) as response:
        return json.load(response)


def resolve_commit(reference):
    return get_json(f"{API}/commits/{reference}")["sha"]


class Tree:
    def __init__(self, commit):
        self.commit = commit
        tree = get_json(f"{API}/git/trees/{commit}?recursive=1")
        if tree.get("truncated"):
            raise SystemExit("the MAGPIE-DATA tree listing was truncated")
        self.entries = {entry["path"]: entry for entry in tree["tree"]}

    def resolve(self, path, depth=0):
        """The path of the regular file `path` names, following links."""
        if depth > 8:
            raise SystemExit(f"{path}: too many links")
        parts = path.split("/")
        for count in range(1, len(parts) + 1):
            prefix = "/".join(parts[:count])
            entry = self.entries.get(prefix)
            if entry is None:
                return None
            if entry["mode"] == "120000":
                blob = get_json(f"{API}/git/blobs/{entry['sha']}")
                target = base64.b64decode(blob["content"]).decode().strip()
                joined = posixpath.normpath(posixpath.join(posixpath.dirname(prefix), target))
                rest = "/".join(parts[count:])
                return self.resolve(f"{joined}/{rest}" if rest else joined, depth + 1)
        return path if self.entries[path]["type"] == "blob" else None


def describe(tree, path):
    """{path, source, sha256, bytes} for data/`path`, or None when absent."""
    source = tree.resolve(f"data/{path}")
    if source is None:
        return None
    digest = hashlib.sha256()
    size = 0
    with urllib.request.urlopen(f"{RAW}/{tree.commit}/{source}") as response:
        while chunk := response.read(1 << 20):
            digest.update(chunk)
            size += len(chunk)
    if size != tree.entries[source]["size"]:
        raise SystemExit(f"{source}: downloaded {size} bytes, the tree says {tree.entries[source]['size']}")
    print(f"  {path} ({size} bytes)")
    return {
        "path": path,
        "source": source[len("data/") :] if source.startswith("data/") else source,
        "sha256": digest.hexdigest(),
        "bytes": size,
    }


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--commit", default="main")
    parser.add_argument("--output", default=str(ROOT / "gui" / "data-manifest.json"))
    args = parser.parse_args()
    commit = resolve_commit(args.commit)
    print(f"MAGPIE-DATA {commit}")
    tree = Tree(commit)
    names = sorted(
        path[len("data/lexica/") : -len(".kwg")]
        for path in tree.entries
        if path.startswith("data/lexica/") and path.endswith(".kwg")
    )
    lexica = []
    distributions = {}
    for name in names:
        distribution = distribution_of(name)
        if distribution is None or "_" in name:
            continue
        files = [describe(tree, f"lexica/{name}.kwg"), describe(tree, f"lexica/{name}.klv2")]
        if None in files:
            print(f"{name}: no leaves, left out")
            continue
        for table in OPTIONAL_TABLES:
            described = describe(tree, f"strategy/{table.format(lexicon=name)}")
            if described:
                files.append(described)
        lexica.append({"name": name, "distribution": distribution, "files": files})
        if distribution not in distributions:
            distribution_files = [
                describe(tree, f"letterdistributions/{distribution}.csv"),
                describe(tree, f"strategy/winpct_{distribution}.csv"),
            ]
            distributions[distribution] = [entry for entry in distribution_files if entry]
    manifest = {
        "version": 1,
        "commit": commit,
        "baseUrl": f"{RAW}/{commit}/data",
        "common": [describe(tree, path) for path in COMMON],
        "distributions": distributions,
        "lexica": lexica,
    }
    Path(args.output).write_text(json.dumps(manifest, indent=1) + "\n")
    print(f"wrote {args.output}: {len(lexica)} lexica")


if __name__ == "__main__":
    main()
