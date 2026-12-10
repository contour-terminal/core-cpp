#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Proves that check-await-in-assertions.py refuses a `co_await` inside a Catch2 assertion, and nothing else.

    python scripts/check-await-in-assertions-selftest.py       # quiet unless something fails
    python scripts/check-await-in-assertions-selftest.py -v    # one line per case

A case per shape the refusal must see -- the one core-cpp#78 found, a multi-line argument list,
nested parentheses, every macro in the table, `co_yield`, the `CATCH_` prefix -- and a case per
thing that is NOT an await inside an assertion: a comment on a `CHECK` line that mentions one (the
tree holds two), a string literal that spells one, an identifier that starts with one, and the fix
itself. A scan that fires on its own documentation is a gate that fails on a true negative, and
one that reads nothing is a gate that passes on everything, so both are cases here.
"""

from __future__ import annotations

import contextlib
import importlib.util
import io
import sys
import tempfile
import unittest
from pathlib import Path

CHECKER = Path(__file__).resolve().parent / "check-await-in-assertions.py"


def load_checker():
    """:return: check-await-in-assertions.py, loaded by path because its name has hyphens."""
    spec = importlib.util.spec_from_file_location("check_await_in_assertions", CHECKER)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


CHECK = load_checker()


class AwaitInAssertionsTest(unittest.TestCase):
    def run_on(self, files: dict[str, str]) -> tuple[list[str], int, int]:
        """Writes @p files under a scratch root and scans it."""
        with tempfile.TemporaryDirectory() as scratch:
            root = Path(scratch)
            for path, text in files.items():
                (root / path).parent.mkdir(parents=True, exist_ok=True)
                (root / path).write_bytes(text.encode("utf-8"))
            return CHECK.scan(root)

    def test_the_found_shape_is_refused_by_line(self):
        # The one core-cpp#78 found, in AsyncBufferedReader_test.cpp.
        problems, _, assertions = self.run_on(
            {
                "src/core/net/A_test.cpp": "Task<void> f()\n{\n"
                "    REQUIRE((co_await writer->write(bytes)).has_value());\n}\n"
            }
        )
        self.assertEqual(assertions, 1)
        self.assertEqual(len(problems), 1, problems)
        self.assertIn(
            "src/core/net/A_test.cpp:3: [await-in-assertion] `co_await` inside REQUIRE(...)", problems[0]
        )
        self.assertIn("await into a local first (core-cpp#78)", problems[0])

    def test_a_multi_line_argument_list_is_read_to_its_end(self):
        problems, _, _ = self.run_on(
            {
                "tests/B_test.cpp": "CHECK(\n    first ==\n        (co_await reader.readLine()).value());\n"
                "int after = 0;\n"
            }
        )
        self.assertEqual(len(problems), 1, problems)
        self.assertIn("tests/B_test.cpp:3: [await-in-assertion] `co_await` inside CHECK(...)", problems[0])

    def test_nested_parentheses_do_not_end_the_argument_list_early(self):
        problems, _, _ = self.run_on(
            {"src/core/C_test.cpp": "REQUIRE(f(g(h(1)), 2) == (co_await k(f(3))).value());\n"}
        )
        self.assertEqual(len(problems), 1, problems)

    def test_an_await_after_the_closing_parenthesis_is_not_inside(self):
        problems, _, _ = self.run_on(
            {"src/core/D_test.cpp": "CHECK(f(g(1)));\nauto x = co_await y();\nCHECK(x);\n"}
        )
        self.assertEqual(problems, [])

    def test_every_macro_in_the_table_is_read(self):
        lines = "".join(f"{macro}(co_await a());\n" for macro in CHECK.MACROS)
        problems, _, assertions = self.run_on({"src/core/E_test.cpp": lines})
        self.assertEqual(assertions, len(CHECK.MACROS))
        self.assertEqual(len(problems), len(CHECK.MACROS), problems)
        for index, macro in enumerate(CHECK.MACROS):
            self.assertIn(f"src/core/E_test.cpp:{index + 1}: [await-in-assertion]", problems[index])
            self.assertIn(f"inside {macro}(...)", problems[index])

    def test_the_families_with_more_than_one_argument_are_read_whole(self):
        problems, _, _ = self.run_on(
            {
                "src/core/F_test.cpp": "CHECK_THAT(co_await a(), Equals(1));\n"
                "REQUIRE_THROWS_AS(co_await b(), std::logic_error);\n"
                "CHECK_THROWS_WITH(x, co_await c());\n"
                "REQUIRE_THROWS_MATCHES(y, E, co_await d());\n"
                "CAPTURE(one, co_await e());\n"
            }
        )
        self.assertEqual(len(problems), 5, problems)

    def test_co_yield_and_the_catch_prefix_are_refused_too(self):
        problems, _, _ = self.run_on(
            {"src/core/G_test.cpp": "CHECK(co_yield 1);\nCATCH_REQUIRE((co_await a()).ok());\n"}
        )
        self.assertEqual(len(problems), 2, problems)
        self.assertIn("`co_yield` inside CHECK(...)", problems[0])
        self.assertIn("src/core/G_test.cpp:2:", problems[1])
        self.assertIn("inside REQUIRE(...)", problems[1])

    def test_a_nested_assertion_reports_its_await_once(self):
        problems, _, _ = self.run_on(
            {"src/core/H_test.cpp": "REQUIRE_NOTHROW([&] { CHECK(co_await a()); }());\n"}
        )
        self.assertEqual(len(problems), 1, problems)

    def test_what_is_not_an_await_inside_an_assertion_is_not_refused(self):
        files = {
            "src/core/I_test.cpp": "Task<void> f()\n{\n"
            "    CHECK(destroyed);     // freed with the loop, never run past its `co_await`\n"
            "    CHECK(completed == 0); /* and never past its co_await */\n"
            '    CHECK(text == "co_await reader.read()");\n'
            '    CHECK(name == R"(co_await (x")");\n'
            "    CHECK(c == 'c' && n == 1'000'000);\n"
            "    REQUIRE(co_await_count == 2);\n"
            "    REQUIRE(stats.co_awaited > 0);\n"
            "    auto const written = co_await writer->write(bytes);\n"
            "    REQUIRE(written.has_value());\n"
            "    CHECKER(co_await x());\n"
            "    MY_CHECK(co_await x());\n"
            "}\n"
        }
        problems, _, assertions = self.run_on(files)
        self.assertEqual(problems, [])
        self.assertEqual(assertions, 8)

    def test_an_unclosed_argument_list_is_reported_not_skipped(self):
        problems, _, _ = self.run_on({"src/core/J_test.cpp": "CHECK(a == (b;\n"})
        self.assertEqual(len(problems), 1, problems)
        self.assertIn("src/core/J_test.cpp:1: [unreadable] a CHECK( with no closing parenthesis", problems[0])

    def test_a_tree_with_no_assertion_is_a_broken_scan_not_a_clean_one(self):
        _, read, assertions = self.run_on({"src/core/K.hpp": "int i;\n"})
        self.assertEqual((read, assertions), (1, 0))
        _, read, assertions = self.run_on({})
        self.assertEqual((read, assertions), (0, 0))

    def test_the_exit_status_of_a_broken_scan_is_a_failure(self):
        # The counts above are scan()'s; the exit status is what CI reads.
        with tempfile.TemporaryDirectory() as scratch:
            root = Path(scratch)
            with contextlib.redirect_stdout(io.StringIO()) as said:
                self.assertEqual(CHECK.main(root), 1)
            self.assertIn("the scan is broken", said.getvalue())
            (root / "src").mkdir()
            (root / "src" / "K_test.cpp").write_bytes(b"int i;\n")
            with contextlib.redirect_stdout(io.StringIO()) as said:
                self.assertEqual(CHECK.main(root), 1)
            self.assertIn("the scan is broken", said.getvalue())
            (root / "src" / "K_test.cpp").write_bytes(b"CHECK(i == 0);\n")
            with contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(CHECK.main(root), 0)
            (root / "src" / "K_test.cpp").write_bytes(b"CHECK(co_await i());\n")
            with contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(CHECK.main(root), 1)

    def test_the_real_tree_is_read(self):
        _, read, assertions = CHECK.scan(CHECKER.parent.parent)
        self.assertGreater(read, 100)
        self.assertGreater(assertions, 1000)


if __name__ == "__main__":
    verbosity = 2 if "-v" in sys.argv else 1
    result = unittest.TextTestRunner(verbosity=verbosity).run(
        unittest.defaultTestLoader.loadTestsFromTestCase(AwaitInAssertionsTest)
    )
    sys.exit(0 if result.wasSuccessful() else 1)
