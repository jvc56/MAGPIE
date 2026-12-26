#!/usr/bin/env python3
"""The app's text for translation (src/i18n.rs).

Gathers the text the code marks with tr!, trc!, trn! and n! into
locales/messages.pot, and brings each catalog (locales/<code>.po) up to date
with it: new text is added untranslated, and text the code no longer has is
kept at the end, commented out (#~), for a translator to reuse.

    python3 scripts/i18n.py            update messages.pot and the catalogs
    python3 scripts/i18n.py --check    fail if they are out of date
    python3 scripts/i18n.py --stats    how much of each catalog is translated

Run from gui/ or anywhere: paths are from this script's folder.
"""

import re
import sys
from pathlib import Path

GUI = Path(__file__).resolve().parent.parent
SOURCE = GUI / "src"
LOCALES = GUI / "locales"
LANGUAGES = {
    "fr": ("French", "nplurals=2; plural=(n > 1);"),
    "de": ("German", "nplurals=2; plural=(n != 1);"),
    "nl": ("Dutch", "nplurals=2; plural=(n != 1);"),
    "ca": ("Catalan", "nplurals=2; plural=(n != 1);"),
    "pl": (
        "Polish",
        "nplurals=3; plural=(n==1 ? 0 : n%10>=2 && n%10<=4 && (n%100<12 || n%100>14) ? 1 : 2);",
    ),
}
# How many strings each macro takes: (context?, text, plural?).
MACROS = {"tr": ("text",), "trc": ("context", "text"), "trn": ("text", "plural"), "n": ("text",)}
CALL = re.compile(r"(?<![A-Za-z0-9_])(tr|trc|trn|n)!\s*[(\[{]")


def rust_string(source, at):
    """The Rust string literal at `at` ("…" or r#"…"#), unescaped, and where
    it ends; None if there is none."""
    raw = re.match(r'r(#*)"', source[at:])
    if raw:
        hashes = raw.group(1)
        start = at + raw.end()
        end = source.index('"' + hashes, start)
        return source[start:end], end + 1 + len(hashes)
    if source[at] != '"':
        return None
    out = []
    i = at + 1
    while True:
        c = source[i]
        if c == '"':
            return "".join(out), i + 1
        if c != "\\":
            out.append(c)
            i += 1
            continue
        e = source[i + 1]
        i += 2
        if e == "n":
            out.append("\n")
        elif e == "t":
            out.append("\t")
        elif e == "r":
            out.append("\r")
        elif e == "0":
            out.append("\0")
        elif e == "u":
            close = source.index("}", i)
            out.append(chr(int(source[i + 1 : close], 16)))
            i = close + 1
        elif e == "x":
            out.append(chr(int(source[i : i + 2], 16)))
            i += 2
        elif e == "\n":
            # A line continued: the next line's leading whitespace goes.
            while source[i] in " \t\n\r":
                i += 1
        else:
            out.append(e)


# What in Rust source may hold "//", "/*" or a marked call without being
# code: comments, strings (raw ones too) and character literals. A lifetime
# ('a) is none of them.
NOT_CODE = re.compile(
    r"""(?P<line>//[^\n]*)
      | (?P<block>/\*)
      | (?<![A-Za-z0-9_])[bc]?r(?P<hashes>\#*)".*?"(?P=hashes)
      | "(?:\\.|[^"\\])*"
      | '(?:\\(?:u\{[0-9a-fA-F_]+\}|x[0-9a-fA-F]{2}|.)|[^'\\\n])'
    """,
    re.VERBOSE | re.DOTALL,
)
BLOCK_MARK = re.compile(r"/\*|\*/")


def skipped_spans(source):
    """Where the comments and literals are: [(start, end)], in order."""
    spans = []
    at = 0
    while match := NOT_CODE.search(source, at):
        end = match.end()
        if match.group("block"):
            # Rust's block comments nest.
            depth = 1
            while depth:
                mark = BLOCK_MARK.search(source, end)
                if mark is None:
                    end = len(source)
                    break
                depth += 1 if mark.group() == "/*" else -1
                end = mark.end()
        spans.append((match.start(), end))
        at = end
    return spans


def calls(source):
    """The marked calls that are code."""
    spans = skipped_spans(source)
    index = 0
    for match in CALL.finditer(source):
        while index < len(spans) and spans[index][1] <= match.start():
            index += 1
        if index == len(spans) or match.start() < spans[index][0]:
            yield match


def skip_space(source, at):
    """Past any space and comments."""
    while True:
        if source[at] in " \t\r\n":
            at += 1
        elif source.startswith("//", at):
            at = source.index("\n", at)
        elif source.startswith("/*", at):
            at = skipped_spans(source[at:])[0][1] + at
        else:
            return at


def gather():
    """Every marked text: {(context, text): {"plural": …, "refs": […]}}, in
    the order the code first has it."""
    found = {}
    for path in sorted(SOURCE.rglob("*.rs")):
        if path.name == "i18n.rs":
            continue
        source = path.read_text()
        relative = path.relative_to(GUI).as_posix()
        for match in calls(source):
            line_start = source.rfind("\n", 0, match.start()) + 1
            at = skip_space(source, match.end())
            values = {}
            for part in MACROS[match.group(1)]:
                literal = rust_string(source, at)
                if literal is None:
                    line = source.count("\n", 0, match.start()) + 1
                    sys.exit(f"{relative}:{line}: {match.group(1)}! needs a string literal")
                values[part], at = literal
                at = skip_space(source, at)
                if source[at] == ",":
                    at = skip_space(source, at + 1)
            line = source.count("\n", 0, match.start()) + 1
            key = (values.get("context"), values["text"])
            entry = found.setdefault(key, {"plural": values.get("plural"), "refs": [], "notes": []})
            entry["refs"].append(f"{relative}:{line}")
            note = translator_note(source, line_start)
            if note and note not in entry["notes"]:
                entry["notes"].append(note)
    return found


def translator_note(source, line_start):
    """A note for translators: the `// i18n: …` comment lines just above the
    line, or ending it."""
    line_end = source.find("\n", line_start)
    own = source[line_start:line_end]
    if "// i18n:" in own:
        return own.split("// i18n:", 1)[1].strip()
    lines = source[:line_start].rstrip("\n").split("\n")
    note = []
    while lines and lines[-1].strip().startswith("//"):
        text = lines.pop().strip().lstrip("/").strip()
        note.insert(0, text)
        if text.startswith("i18n:"):
            return " ".join(note)[len("i18n:"):].strip()
    return None


def po_string(keyword, text):
    """`keyword "text"`, escaped, a line of its own per line of the text."""
    escaped = (
        text.replace("\\", "\\\\")
        .replace('"', '\\"')
        .replace("\t", "\\t")
        .replace("\r", "\\r")
        .replace("\0", "\\0")
    )
    lines = escaped.split("\n")
    if len(lines) == 1:
        return f'{keyword} "{escaped}"\n'
    pieces = [line + "\\n" for line in lines[:-1]] + ([lines[-1]] if lines[-1] else [])
    return f'{keyword} ""\n' + "".join(f'"{piece}"\n' for piece in pieces)


def po_unquote(quoted):
    inner = quoted.strip()[1:-1]
    out = []
    i = 0
    while i < len(inner):
        c = inner[i]
        if c == "\\" and i + 1 < len(inner):
            e = inner[i + 1]
            out.append({"n": "\n", "t": "\t", "r": "\r", "0": "\0"}.get(e, e))
            i += 2
        else:
            out.append(c)
            i += 1
    return "".join(out)


def read_po(path):
    """A catalog's header (its text) and entries: {(context, text):
    {"forms": [...], "flags": [...], "comments": [...]}}."""
    header = ""
    entries = {}
    if not path.exists():
        return header, entries
    blocks = path.read_text().split("\n\n")
    for block in blocks:
        lines = [line for line in block.strip("\n").split("\n") if line]
        if not lines:
            continue
        # Text the code no longer has, kept commented out: read as it was.
        if all(line.startswith("#~") for line in lines):
            lines = [line[2:].lstrip(" ") for line in lines]
        entry = {"context": None, "text": None, "forms": [], "flags": [], "comments": []}
        field = None
        for line in lines:
            if line.startswith("#,"):
                entry["flags"] += [flag.strip() for flag in line[2:].split(",") if flag.strip()]
            elif line.startswith("# ") or line == "#":
                entry["comments"].append(line)
            elif line.startswith("#"):
                continue
            elif line.startswith('"'):
                value = po_unquote(line)
                if field == "context":
                    entry["context"] += value
                elif field == "text":
                    entry["text"] += value
                elif field == "plural":
                    pass
                elif field is not None:
                    entry["forms"][field] += value
            else:
                keyword, quoted = line.split(" ", 1)
                value = po_unquote(quoted)
                if keyword == "msgctxt":
                    entry["context"], field = value, "context"
                elif keyword == "msgid":
                    entry["text"], field = value, "text"
                elif keyword == "msgid_plural":
                    field = "plural"
                else:
                    # msgstr[n] goes where n says, as i18n.rs reads it.
                    numbered = re.fullmatch(r"msgstr\[([0-5])\]", keyword)
                    if keyword != "msgstr" and not numbered:
                        sys.exit(f"{path.name}: unreadable keyword {keyword}")
                    field = int(numbered.group(1)) if numbered else 0
                    entry["forms"] += [""] * (field + 1 - len(entry["forms"]))
                    entry["forms"][field] = value
        if entry["text"] == "" and entry["context"] is None:
            header = block.strip("\n")
            continue
        if entry["text"] is None and entry["comments"]:
            # Comments of their own after the header (a translator's
            # glossary) stay with it.
            header += "\n\n" + block.strip("\n")
            continue
        if entry["text"] is not None:
            entries[(entry["context"], entry["text"])] = entry
    return header, entries


def write_entry(out, key, plural, refs, forms, flags, comments, plural_count, notes=()):
    context, text = key
    out.extend(comment + "\n" for comment in comments)
    out.extend(f"#. {note}\n" for note in notes)
    if refs:
        out.append("#: " + " ".join(refs) + "\n")
    if flags:
        out.append("#, " + ", ".join(flags) + "\n")
    if context is not None:
        out.append(po_string("msgctxt", context))
    out.append(po_string("msgid", text))
    if plural is not None:
        out.append(po_string("msgid_plural", plural))
        for index in range(plural_count):
            form = forms[index] if index < len(forms) else ""
            out.append(po_string(f"msgstr[{index}]", form))
    else:
        out.append(po_string("msgstr", forms[0] if forms else ""))
    out.append("\n")


def pot_text(found):
    out = [
        '# The text of MAGPIEdx, for translation (scripts/i18n.py writes it).\n',
        'msgid ""\nmsgstr ""\n',
        '"Content-Type: text/plain; charset=UTF-8\\n"\n\n',
    ]
    for key, entry in found.items():
        write_entry(out, key, entry["plural"], entry["refs"], [], [], [], 2, entry["notes"])
    return "".join(out)


def po_text(code, found, header, entries):
    name, plural_forms = LANGUAGES[code]
    plural_count = int(re.search(r"nplurals=(\d+)", plural_forms).group(1))
    if not header:
        header = (
            f"# MAGPIEdx in {name}.\n"
            'msgid ""\nmsgstr ""\n'
            f'"Language: {code}\\n"\n'
            '"Content-Type: text/plain; charset=UTF-8\\n"\n'
            f'"Plural-Forms: {plural_forms}\\n"'
        )
    out = [header + "\n\n"]
    for key, entry in found.items():
        old = entries.get(key, {"forms": [], "flags": [], "comments": []})
        write_entry(
            out, key, entry["plural"], entry["refs"], old["forms"], old["flags"],
            old["comments"], plural_count, entry["notes"],
        )
    gone = [(key, old) for key, old in entries.items() if key not in found and any(old["forms"])]
    for (context, text), old in gone:
        lines = []
        if context is not None:
            lines.append(po_string("msgctxt", context))
        lines.append(po_string("msgid", text))
        for index, form in enumerate(old["forms"]):
            keyword = "msgstr" if len(old["forms"]) == 1 else f"msgstr[{index}]"
            lines.append(po_string(keyword, form))
        out.append("".join("#~ " + line + "\n" for line in "".join(lines).rstrip("\n").split("\n")))
        out.append("\n")
    return "".join(out)


def main():
    check = "--check" in sys.argv
    found = gather()
    wanted = {LOCALES / "messages.pot": pot_text(found)}
    for code in LANGUAGES:
        path = LOCALES / f"{code}.po"
        header, entries = read_po(path)
        wanted[path] = po_text(code, found, header, entries)
    stale = [path for path, text in wanted.items() if not path.exists() or path.read_text() != text]
    if check:
        if stale:
            names = ", ".join(path.name for path in stale)
            sys.exit(f"Out of date: {names}. Run python3 gui/scripts/i18n.py.")
    else:
        LOCALES.mkdir(exist_ok=True)
        for path in stale:
            path.write_text(wanted[path])
    if "--stats" in sys.argv or not check:
        print(f"{len(found)} texts")
        for code in LANGUAGES:
            _, entries = read_po(LOCALES / f"{code}.po") if not check else read_po(LOCALES / f"{code}.po")
            done = sum(
                1 for key in found
                if key in entries and entries[key]["forms"] and all(entries[key]["forms"])
                and "fuzzy" not in entries[key]["flags"]
            )
            print(f"  {code}: {done} translated")


if __name__ == "__main__":
    main()
