"""Tests of i18n.py: python3 -m unittest discover -s gui/scripts -p 'test_*.py'"""

import tempfile
import unittest
from pathlib import Path

import i18n


def marked(source):
    return [source[match.end() :].split('"')[1] for match in i18n.calls(source)]


class Calls(unittest.TestCase):
    def test_slashes_in_a_string_do_not_hide_a_call(self):
        self.assertEqual(marked('let a = ("https://a.b", tr!("kept"));'), ["kept"])
        self.assertEqual(marked('f("/*", tr!("kept"), "*/")'), ["kept"])

    def test_calls_in_comments_are_skipped(self):
        source = """
            // tr!("line")
            /* tr!("block")
               /* nested */ tr!("still in the block") */
            tr!("kept") // tr!("trailing")
        """
        self.assertEqual(marked(source), ["kept"])

    def test_quotes_in_literals_do_not_swallow_the_code_after(self):
        source = r"""
            let q = '"'; let e = '\''; let r = r#"a " // b"#; fn f<'a>(x: &'a str) {}
            tr!("kept")
        """
        self.assertEqual(marked(source), ["kept"])

    def test_comments_between_arguments(self):
        source = 'trc!(/* c */ "verb", // d\n "Play")'
        match = next(i18n.calls(source))
        at = i18n.skip_space(source, match.end())
        self.assertEqual(i18n.rust_string(source, at)[0], "verb")


class Catalogs(unittest.TestCase):
    def test_escapes_round_trip(self):
        text = 'a\r\n\t\0"\\z'
        written = i18n.po_string("msgstr", text)
        self.assertNotIn("\r", written)
        self.assertNotIn("\0", written)
        pieces = [line.removeprefix("msgstr ") for line in written.splitlines()]
        self.assertEqual("".join(map(i18n.po_unquote, pieces)), text)

    def test_plural_forms_go_where_their_numbers_say(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "pl.po"
            path.write_text(
                'msgid "a"\nmsgid_plural "b"\nmsgstr[2] "many"\nmsgstr[0] "one"\nmsgstr[1] "few"\n'
            )
            _, entries = i18n.read_po(path)
        self.assertEqual(entries[(None, "a")]["forms"], ["one", "few", "many"])


if __name__ == "__main__":
    unittest.main()
