"""Exercise left-corner analysis, including cycles hidden behind nullable prefixes."""

from pathlib import Path
import sys
import unittest

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "components/tscc/compiler/grammar"))
from analysis import check_left_recursion


class GrammarTest(unittest.TestCase):
    def test_direct(self):
        with self.assertRaisesRegex(ValueError, "<Expression> -> <Expression>"):
            check_left_recursion({"Expression": ["<Expression>", '"+"', "<Identifier>"]})

    def test_indirect_nullable(self):
        with self.assertRaisesRegex(ValueError, "<Type> -> <Entity> -> <Type>"):
            check_left_recursion({
                "Type": ["<Prefix>", "<Entity>"],
                "Prefix": ["<Modifier>"],
                "Modifier": ['"readonly"', "|"],
                "Entity": ["<Identifier>", "|", "<Type>"],
            })

    def test_guarded_recursion(self):
        check_left_recursion({
            "Type": ["<Identifier>", "<Tail>"],
            "Tail": ['"|"', "<Type>", "|"],
        })

    def test_implicit_separator(self):
        with self.assertRaisesRegex(ValueError, "Left recursion"):
            check_left_recursion({"List": ["<AutomaticSemicolon>", "<List>"]},
                                 {"<AutomaticSemicolon>"})


if __name__ == "__main__":
    unittest.main()
