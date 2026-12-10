#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Refuses a `co_await` or `co_yield` inside a Catch2 assertion macro.

    python scripts/check-await-in-assertions.py

Under GCC, Catch2 hands an assertion's expression to `__builtin_constant_p` as well as to the
check, so the expression is evaluated a second time ([core-cpp#78]). For an ordinary expression
that costs nothing; for a `co_await` it suspends twice, so a write is sent twice, a handshake runs
twice, and an answer the second await waits for never comes. It hung contour's `vthost_test` on
GCC 15 and was fixed there by awaiting into a local first (contour#2180). Clang and MSVC evaluate
the expression once, so the defect is observable on the GCC legs only, and only where the doubled
await changes something a test reads. The rule that follows, in `.agent/rules/testing.md`:
**await into a local, then assert on the local.**

    REQUIRE((co_await writer->write(bytes)).has_value());   // refused

    auto const written = co_await writer->write(bytes);      // the fix
    REQUIRE(written.has_value());

So every `*.cpp`, `*.hpp` and `*.h` under `src/` and `tests/` is read, with comments and string
literals blanked, and every invocation of a macro in MACROS -- with or without `CATCH_CONFIG_PREFIX_ALL`'s
`CATCH_` prefix -- has its parenthesised argument list matched, across lines, and searched for
`co_await` and `co_yield` as whole words. A comment that mentions `co_await` on a `CHECK` line, a
string literal that spells it, and an identifier such as `co_await_count` are not awaits and are
not refused; a `co_await` before the assertion, whose result the assertion reads, is the fix.

There is no ALLOWED table, and that is deliberate: awaiting into a local is always possible, costs
one line, and keeps the assertion's text the same in the failure report. An exception would have
to argue that a doubled await is harmless for one particular awaitable on one particular
compiler, which is a fact about Catch2's expansion that nothing here can hold still.

A scan that read no file, or found no assertion, fails: that is a broken scan, not a clean tree.

Exit status: 0 when no assertion awaits; 1 otherwise, naming each by file and line.

[core-cpp#78]: https://github.com/contour-terminal/core-cpp/issues/78
"""

from __future__ import annotations

import re
import sys
from pathlib import Path

REPOSITORY_ROOT = Path(__file__).resolve().parent.parent

SUFFIXES = (".hpp", ".cpp", ".h")

# Every Catch2 macro whose argument is an expression Catch2 evaluates on the caller's behalf, with
# why it is read. Adding a macro is adding a row.
MACROS: dict[str, str] = {
    "REQUIRE": "the expression is decomposed and, under GCC, also passed to __builtin_constant_p",
    "CHECK": "as REQUIRE, without unwinding",
    "REQUIRE_FALSE": "as REQUIRE, negated",
    "CHECK_FALSE": "as CHECK, negated",
    "CHECK_NOFAIL": "as CHECK; a failure is reported but not counted",
    "CHECKED_IF": "as CHECK, and the result also selects the branch",
    "CHECKED_ELSE": "as CHECKED_IF",
    "REQUIRE_THAT": "the argument is matched against a matcher inside the macro's expansion",
    "CHECK_THAT": "as REQUIRE_THAT",
    "REQUIRE_NOTHROW": "the expression runs inside the macro's own try block",
    "CHECK_NOTHROW": "as REQUIRE_NOTHROW",
    "REQUIRE_THROWS": "as REQUIRE_NOTHROW",
    "CHECK_THROWS": "as REQUIRE_NOTHROW",
    "REQUIRE_THROWS_AS": "as REQUIRE_NOTHROW",
    "CHECK_THROWS_AS": "as REQUIRE_NOTHROW",
    "REQUIRE_THROWS_WITH": "as REQUIRE_NOTHROW, and the message is matched in the expansion",
    "CHECK_THROWS_WITH": "as REQUIRE_THROWS_WITH",
    "REQUIRE_THROWS_MATCHES": "as REQUIRE_THROWS_WITH",
    "CHECK_THROWS_MATCHES": "as REQUIRE_THROWS_WITH",
    "STATIC_REQUIRE": "a runtime REQUIRE under CATCH_CONFIG_RUNTIME_STATIC_REQUIRE",
    "STATIC_CHECK": "as STATIC_REQUIRE",
    "STATIC_REQUIRE_FALSE": "as STATIC_REQUIRE",
    "STATIC_CHECK_FALSE": "as STATIC_REQUIRE",
    "INFO": "the message is built inside the macro's expansion, whose evaluation count is Catch2's",
    "UNSCOPED_INFO": "as INFO",
    "CAPTURE": "each argument is stringified and evaluated inside the expansion",
    "WARN": "as INFO",
    "FAIL": "as INFO",
    "FAIL_CHECK": "as INFO",
    "SUCCEED": "as INFO",
    "SKIP": "as INFO",
}

# A macro name, optionally `CATCH_`-prefixed, and the `(` of its arguments. `\b` on both sides, so
# `CHECKER(` and `MY_CHECK(` are not invocations.
INVOCATION = re.compile(r"\b(?:CATCH_)?(" + "|".join(sorted(MACROS, key=len, reverse=True)) + r")\s*\(")

AWAIT = re.compile(r"\b(co_await|co_yield)\b")


def blank_comments_and_strings(text: str) -> str:
    """:return: @p text with comments and string and character literals blanked, lines kept.

    Raw strings are read whole, so a parenthesis or quote inside one cannot unbalance the
    argument list around it; a `'` after a digit or letter is a digit separator (`1'000`), not
    the start of a character literal.
    """
    pattern = re.compile(
        r"//[^\n]*"
        r"|/\*.*?\*/"
        r"|\b(?:u8|u|U|L)?R\"([^()\\\s]{0,16})\(.*?\)\1\""
        r"|\"(?:\\.|[^\"\\\n])*\""
        r"|(?<!\w)(?:u8|u|U|L)?'(?:\\.|[^'\\\n])*'",
        re.S,
    )
    return pattern.sub(lambda m: re.sub(r"[^\n]", " ", m.group()), text)


def closing_parenthesis(code: str, open_paren: int) -> int | None:
    """:return: the offset of the `)` matching the `(` at @p open_paren, or None."""
    depth = 0
    for index in range(open_paren, len(code)):
        if code[index] == "(":
            depth += 1
        elif code[index] == ")":
            depth -= 1
            if depth == 0:
                return index
    return None


def scan(root: Path) -> tuple[list[str], int, int]:
    """Scans @p root/src and @p root/tests.

    :return: (problems, files read, assertion invocations read).
    """
    problems = []
    read = 0
    assertions = 0
    paths = [path for top in ("src", "tests") for path in sorted((root / top).rglob("*"))]
    for path in paths:
        if path.suffix not in SUFFIXES or not path.is_file():
            continue
        read += 1
        relative = path.relative_to(root).as_posix()
        code = blank_comments_and_strings(path.read_text(encoding="utf-8"))
        reported = set()
        for invocation in INVOCATION.finditer(code):
            macro = invocation.group(1)
            open_paren = invocation.end() - 1
            close_paren = closing_parenthesis(code, open_paren)
            if close_paren is None:
                line = code.count("\n", 0, invocation.start()) + 1
                problems.append(f"{relative}:{line}: [unreadable] a {macro}( with no closing parenthesis")
                continue
            assertions += 1
            for found in AWAIT.finditer(code, open_paren, close_paren):
                if found.start() in reported:
                    continue
                reported.add(found.start())
                line = code.count("\n", 0, found.start()) + 1
                problems.append(
                    f"{relative}:{line}: [await-in-assertion] `{found.group(1)}` inside {macro}(...), "
                    f"which GCC evaluates twice; await into a local first (core-cpp#78)"
                )
    return problems, read, assertions


def main(root: Path = REPOSITORY_ROOT) -> int:
    """:return: the exit status for a scan of @p root; the self-test passes a scratch tree."""
    problems, read, assertions = scan(root)
    if read == 0 or assertions == 0:
        print(
            f"check-await-in-assertions: read {read} file(s) and {assertions} assertion(s) "
            f"-- the scan is broken, not the tree clean"
        )
        return 1
    for problem in problems:
        print(problem)
    if problems:
        print(f"check-await-in-assertions: {len(problems)} problem(s) in {assertions} assertion(s)")
        return 1
    print(f"check-await-in-assertions: {assertions} assertion(s) in {read} file(s); none awaits")
    return 0


if __name__ == "__main__":
    sys.exit(main())
