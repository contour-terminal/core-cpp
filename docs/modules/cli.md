# cli

Command-line parsing and an application scaffold. Namespace `core::cli`, directory
`src/core/cli/`, target `core::cli`. It depends on [base](base.md) and [log](log.md) and builds
for WebAssembly.

Imported from contour's crispy `CLI` and `App` at `6777ff05`, where they were `crispy::cli` and
`crispy::App`.

| Header | What it has |
|---|---|
| `<core/cli/CLI.hpp>` | the command syntax (`Command`, `Option`, `Value`), `parse()` into a `FlagStore`, `helpText()` and `usageText()`, and `about::registerProjects()` for a license listing |
| `<core/cli/App.hpp>` | `core::cli::App`, a `main()` scaffold: it parses argv against the syntax an application declares, dispatches to the handler of the command given, and provides `help`, `version` and `license`; it applies `LOG` from its `core::Environment` and installs `--log`/`--log-file` output through [log](log.md) |

## The syntax

A command has options and subcommands. Options are spelled POSIX-style (`--timeout=1.0`,
`-t 1.0`) or naturally (`timeout 1.0`); a boolean needs no value. `parse()` fills a `FlagStore`
whose keys are the dotted path of each option, `tool.fetch.timeout` for the `timeout` option of
the `fetch` subcommand of `tool`, prefilled with every default:

```cpp
auto const syntax = core::cli::Command {
    .name = "tool",
    .options = { core::cli::Option { .name = "verbose", .v = core::cli::Value { false } } },
};
auto const flags = core::cli::parse(syntax, argc, argv);
if (!flags)
{
    std::println(stderr, "tool: {}", flags.error().message);
    return EXIT_FAILURE;
}
verbose = flags->get<bool>("tool.verbose");
```

A malformed command line is a value, never an exception: `parse()` returns
`std::expected<FlagStore, ParseError>`, and a `ParseError` has a `kind` (`ParseErrorKind`: not
enough arguments, an invalid value, an explicit empty value for a non-string option, an unexpected
token, a missing required option, an unknown option), the index of the token at fault and a message
for the user.
A number is read whole: `12abc` is refused rather than read as 12, and `-1` is not an unsigned.

## Verbatim input

A command with a `Verbatim` section and no subcommands takes the rest of the command line as
`FlagStore::verbatim`, unparsed -- a program and its arguments, say. Its options come first, and
the verbatim input starts at the first token that is not spelled like an option, or after a `--`,
which is consumed:

| Command line | Options | `verbatim` |
|---|---|---|
| `tool new --cwd /tmp htop -d 5` | `cwd` | `htop`, `-d`, `5` |
| `tool new --cwd /tmp -- --window 1` | `cwd` | `--window`, `1` |
| `tool new - -x` | | `-`, `-x` |
| `tool new --window 1` | refused: `UnknownOption`, naming `--window` | |

Before the verbatim input starts, a token spelled like an option (`-x`, `-name`, `--name`,
`--name=value`) must name one of the command's options; once it has started, every token is
verbatim, a dash or not. A bare `-` is not spelled like an option: by convention it names standard
input, and so it starts the verbatim input like any other operand. A command without verbatim
input refuses an unknown option-like token with `UnknownOption` too, and any other token it cannot
place with `UnexpectedToken`.

### Options among the operands

A command can let its options and its operands mix, with `.optionPlacement = cli::OptionPlacement::Anywhere`:
a known option is read wherever it stands, a token spelled like an option and naming none is refused,
and every other token is an operand, until a `--`, after which every token is one. The default,
`OptionPlacement::BeforeOperands`, is the behaviour above: the first operand starts the verbatim input.

| Command line (`Anywhere`) | `output` | `verbatim` |
|---|---|---|
| `isoline compile in.wat -o out.wasm` | `out.wasm` | `in.wat` |
| `isoline compile a -o x b -- -o c` | `x` | `a`, `b`, `-o`, `c` |
| `isoline compile in.wat --frobnicate` | refused: `UnknownOption` | |

### Option names with their prefix only

By default an option is named `NAME`, `-NAME` or `--NAME`, so a bare word that equals an option's long
or short name is that option. `.optionNames = cli::OptionNameSpelling::PrefixRequired` takes an option
only with its `-` or `--`: `isoline disassemble o -o -` then reads `o` as the input and `-` as the
output. Both settings are per command and apply to that command's own options; a command whose
operands belong to another program (`run app.wasm [args...]`) keeps the defaults.

### Verbatim input after an option's value

xterm's `-e PROGRAM ARGS...` has the program's own options follow the program, so an option can
declare `.verbatimStart = cli::VerbatimStart::AfterValue`: once it has consumed its value, every
remaining token is verbatim input, as if a `--` followed, `-` tokens included. The value stays the
option's value and is not repeated in `verbatim`; the caller combines the two. The marker is ignored
on a command without a `Verbatim` section.

| Command line | `execute` | `verbatim` |
|---|---|---|
| `tool -e sh -c "exit 0"` | `sh` | `-c`, `exit 0` |
| `tool --execute=sh -c x` | `sh` | `-c`, `x` |

