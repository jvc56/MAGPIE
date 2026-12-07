#!/usr/bin/env python3
"""The GUI's two rules (MAGPIE_GUI_PLAN.md §2, §11), checked in CI:

- gui/ talks to the engine only through magpie-client, so it never depends
  on magpie-sys;
- no cfg in gui/src outside platform/: no `cfg(...)`, `cfg!(...)` or
  `cfg_attr(...)`, apart from `#[cfg(test)]` on unit-test modules.

Prints each problem and exits 1 if there is any.
"""
import re
import sys
from pathlib import Path

GUI = Path(__file__).resolve().parents[1]
CFG = re.compile(r"\bcfg(_attr)?!?\s*\(")
TEST_ONLY = re.compile(r"\s*test\s*\)")


def problems():
    for line_number, line in enumerate((GUI / "Cargo.toml").read_text().splitlines(), 1):
        if re.match(r"\s*magpie-sys\b", line):
            yield f"gui/Cargo.toml:{line_number}: gui/ depends on magpie-sys"
    platform = GUI / "src" / "platform"
    for path in sorted((GUI / "src").rglob("*.rs")):
        if platform in path.parents:
            continue
        for line_number, line in enumerate(path.read_text().splitlines(), 1):
            for match in CFG.finditer(line):
                if match.group(1) is None and TEST_ONLY.match(line, match.end()):
                    continue
                relative = path.relative_to(GUI.parent)
                yield f"{relative}:{line_number}: cfg outside gui/src/platform/: {line.strip()}"


def main():
    found = list(problems())
    for problem in found:
        print(problem)
    return 1 if found else 0


if __name__ == "__main__":
    sys.exit(main())
