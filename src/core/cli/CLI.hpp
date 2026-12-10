// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <core/Utils.hpp>
#include <core/cli/CliExport.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace core::cli
{

using Value = std::variant<int, unsigned int, std::string, double, bool>;
using Name = std::string;

enum class Presence : uint8_t
{
    Optional,
    Required,
};

/// The spellings an option is given by on the command line: an optional one-letter short name and a long
/// name.
struct OptionName
{
    char shortName {}; ///< The one-letter spelling (`-x`); NUL when the option has none.
    /// The long spelling (`--name`), also the last component of the option's dotted key in the
    /// @c FlagStore (`app.command.name`).
    std::string_view longName {};

    /// @param shortSpelling The one-letter spelling.
    /// @param longSpelling The long spelling.
    OptionName(char shortSpelling, std::string_view longSpelling):
        shortName { shortSpelling }, longName { longSpelling }
    {
    }

    /// An option with a long spelling only, so a string converts to an option name.
    /// @param longSpelling The long spelling.
    OptionName(std::string_view longSpelling): longName { longSpelling } {}
    /// An option with a long spelling only, so a string literal converts to an option name.
    /// @param longSpelling The long spelling.
    OptionName(char const* longSpelling): longName { longSpelling } {}

    /// Copies the spellings; the long one is a view, so its characters are not copied.
    OptionName(OptionName const&) = default;
    /// Moves the spellings.
    OptionName(OptionName&&) = default;
    /// Copies the spellings; the long one is a view, so its characters are not copied.
    /// @return This option name.
    OptionName& operator=(OptionName const&) = default;
    /// Moves the spellings.
    /// @return This option name.
    OptionName& operator=(OptionName&&) = default;
    ~OptionName() = default;
};

/// Marks an option as deprecated, so that using it tells the user what to use instead.
struct Deprecated
{
    std::string_view message; ///< What to tell the user who still uses the option.
};

/// Where a command's verbatim input starts, as far as one of its options is concerned.
enum class VerbatimStart : uint8_t
{
    Normal,     ///< The option is an ordinary option; the verbatim input starts where the command says.
    AfterValue, ///< Every token after this option's value is verbatim input, as if a `--` followed it.
};

/// One option a command accepts: its spellings, its type and default, and its help.
struct Option
{
    OptionName name; ///< How the option is spelled on the command line.
    /// The option's default value; its alternative is the type every given value is read as.
    Value v;
    std::string_view helpText = {}; ///< The option's description in the help text.
    /// The name shown for the option's value in the help text (`--output=FILE`).
    std::string_view placeholder = {};                        // TODO: move right below `Value value{};`
    cli::Presence presence = Presence::Optional;              ///< Whether the option must be given.
    std::optional<cli::Deprecated> deprecated = std::nullopt; ///< Set when the option is deprecated.

    /// With @c VerbatimStart::AfterValue, the verbatim input of the command owning this option starts
    /// right after the option's value, so `-e sh -c x` reads `sh` as the value and `-c`, `x` as verbatim
    /// input (xterm's `-e PROGRAM ARGS...`). The value stays the option's value; it is not repeated in
    /// `FlagStore::verbatim`, and the caller combines the two. Ignored by a command without a
    /// @c Verbatim section.
    VerbatimStart verbatimStart = VerbatimStart::Normal;
};

using OptionList = std::vector<Option>;

enum class CommandSelect : uint8_t
{
    Explicit,
    Implicit, // only one command at a scope level can be implicit
};

/// The trailing, uninterpreted arguments a command takes (a program and its arguments, say).
struct Verbatim
{
    std::string placeholder; ///< The name shown for the verbatim arguments in the usage text.
    std::string helpText;    ///< Their description in the help text.
};

/// Where a command's options may stand relative to its operands, its verbatim input (core-cpp#106).
enum class OptionPlacement : uint8_t
{
    /// Options come first: the first operand starts the verbatim input, and every token after it is
    /// verbatim, an option's name included.
    BeforeOperands,
    /// Options and operands mix until a `--`: a known option is read wherever it stands, an unknown one
    /// is refused, and every other token is an operand (`compile in.wat -o out.wasm`). After a `--`,
    /// every token is an operand. Only for a command with a @c Verbatim section.
    Anywhere,
};

/// How the options of a command are named on its command line (core-cpp#106).
enum class OptionNameSpelling : uint8_t
{
    /// `NAME`, `-NAME` or `--NAME`: a bare word equal to an option's name, long or short, is that option.
    PrefixOptional,
    /// Only `-NAME` or `--NAME`: a bare word equal to an option's name is an operand, so
    /// `disassemble o -o -` reads `o` as the input.
    PrefixRequired,
};

/// A command, or sub-command, of a command-line syntax: its options, its sub-commands, its verbatim input.
struct Command
{
    using CommandList = std::vector<Command>; ///< The sub-commands of a command.
    std::string_view name;                    ///< The word that selects the command.
    std::string_view helpText = {};           ///< The command's description in the help text.
    OptionList options = {};                  ///< The options the command accepts.
    // std::vector<Command> children = {};
    CommandList children = {}; ///< The sub-commands, one of which follows this command's options.
    /// Whether the command must be named, or is chosen when none of its siblings is.
    CommandSelect select = CommandSelect::Explicit;
    /// The trailing, uninterpreted arguments the command takes, if any.
    std::optional<cli::Verbatim> verbatim = {}; // Only allowed if no sub commands were specified.
    /// Where this command's options may stand relative to its operands; only its own options.
    OptionPlacement optionPlacement = OptionPlacement::BeforeOperands;
    /// How this command's options are named; only its own options.
    OptionNameSpelling optionNames = OptionNameSpelling::PrefixOptional;
};

using CommandList = Command::CommandList;

enum class OptionStyle : uint8_t
{
    Natural,
    Posix,
};

/// Why @c parse refused a command line.
enum class ParseErrorKind : std::uint8_t
{
    NotEnoughArguments,    ///< The command line ended where a token was needed: a name or a value.
    InvalidValue,          ///< A value cannot be read as the type its option declares.
    EmptyValue,            ///< `--name=` for an option whose type is not a string.
    UnexpectedToken,       ///< A token that is neither an option, a sub-command nor verbatim input.
    MissingRequiredOption, ///< An option marked @c Presence::Required was not given.
    UnknownOption,         ///< A token spelled like an option (`-x`, `--name`, `--name=value`) names none.
};

/// What was wrong with a command line, and where.
struct ParseError
{
    ParseErrorKind kind = ParseErrorKind::NotEnoughArguments; ///< What was wrong.
    /// The index into the argument list of the token at fault. For @c NotEnoughArguments and
    /// @c MissingRequiredOption, where no token is at fault, the argument count.
    std::size_t tokenIndex = 0;
    std::string message; ///< A sentence for the user, naming the option or token concerned.
};

/// The outcome of a successful parse: the value of every option, and the verbatim input.
///
/// A key is the dotted path of the option (`app.command.option`); a selected command's own path
/// holds @c true. Each accessor throws when @p key names no value, or a value of another type.
struct FlagStore
{
    std::map<Name, Value> values;           ///< Every option's value, given or defaulted, by dotted path.
    std::vector<std::string_view> verbatim; ///< The verbatim input of the selected command.

    /// @param key The dotted path of a boolean option, or of a command.
    /// @return The option's value, or whether the command was selected.
    [[nodiscard]] bool boolean(std::string const& key) const { return std::get<bool>(values.at(key)); }
    /// @param key The dotted path of an `int` option.
    /// @return The option's value.
    [[nodiscard]] int integer(std::string const& key) const { return std::get<int>(values.at(key)); }
    /// @param key The dotted path of an `unsigned` option.
    /// @return The option's value.
    [[nodiscard]] unsigned uint(std::string const& key) const { return std::get<unsigned>(values.at(key)); }
    /// @param key The dotted path of a `double` option.
    /// @return The option's value.
    [[nodiscard]] double real(std::string const& key) const { return std::get<double>(values.at(key)); }
    /// @param key The dotted path of a string option.
    /// @return The option's value.
    [[nodiscard]] std::string const& str(std::string const& key) const
    {
        return std::get<std::string>(values.at(key));
    }

    /// @tparam T The option's type, one of @c Value's alternatives.
    /// @param key The dotted path of the option.
    /// @return The option's value.
    template <typename T>
    [[nodiscard]] T get(std::string const& key) const
    {
        return std::get<T>(values.at(key));
    }
};

/*
 * Validates @p command to be well-formed and throws an exception otherwise.
 */
// TODO: void validate(Command const& command);

using StringViewList = std::vector<std::string_view>;

/**
 * Parses the command line arguments with respect to @p command as passed via @p args.
 *
 * A malformed command line is a value, never an exception: nothing in the parser throws.
 * Numbers are read with `std::from_chars` (floating point with `std::strtod`), and the whole token
 * must be the number -- `12abc` is refused rather than read as 12, and `-1` is not an unsigned.
 *
 * @param command The syntax to parse against.
 * @param args The arguments; the first is the command's own name (`argv[0]`), and is not checked.
 * @return A @c FlagStore holding every option's value, the defaults included, or the
 *         @c ParseError that says what was wrong and at which token.
 */
[[nodiscard]] CORE_CLI_API std::expected<FlagStore, ParseError> parse(Command const& command,
                                                                      StringViewList const& args);

/**
 * Parses the command line arguments with respect to @p command as passed via (argc, argv) suitable
 * for a general main() functions's argc and argv.
 *
 * @param command The syntax to parse against.
 * @param argc The argument count.
 * @param argv The arguments, `argv[0]` first.
 * @return As for the @c StringViewList overload.
 */
[[nodiscard]] CORE_CLI_API std::expected<FlagStore, ParseError> parse(Command const& command,
                                                                      int argc,
                                                                      char const* const* argv);

enum class HelpElement : uint8_t
{
    Header,
    Braces,
    OptionDash,
    OptionName,
    OptionEqual,
    OptionValue,
    ImplicitCommand,
    Verbatim,
    HelpText
};

/// How @c usageText and @c helpText format their output.
struct CORE_CLI_API HelpDisplayStyle
{
    /// The SGR escape sequence each element is drawn with.
    using ColorMap = std::map<HelpElement, std::string>;
    /// @return The colors the help is drawn with unless told otherwise.
    static ColorMap defaultColors();

    std::optional<ColorMap> colors = defaultColors(); ///< The colors to draw with; none for plain text.
    /// Whether to make URLs in the help text clickable, as OSC 8 hyperlinks.
    bool hyperlink = true;
    OptionStyle optionStyle = OptionStyle::Natural; ///< How options are spelled in the help text.
};

/**
 * Constructs a usage text suitable for printing out the command usage syntax in terminals.
 *
 * @param command      The command to construct the usage text for.
 * @param style        Determines how to format and colorize the output string.
 * @param margin       Number of characters to write at most per line.
 * @param cmdPrefix    Some text to prepend in front of each generated line in the output.
 */
CORE_CLI_API std::string usageText(Command const& command,
                                   HelpDisplayStyle const& style,
                                   unsigned margin,
                                   std::string const& cmdPrefix = {});

/**
 * Constructs a help text suitable for printing out the command usage syntax in terminals.
 *
 * @param command      The command to construct the usage text for.
 * @param style        Determines how to format and colorize the output string.
 * @param margin       Number of characters to write at most per line.
 */
CORE_CLI_API std::string helpText(Command const& command, HelpDisplayStyle const& style, unsigned margin);

// Throw if command is not well defined.
CORE_CLI_API void validate(Command const& command);

namespace about
{
    /// A third-party project the application credits in its license listing.
    struct Project
    {
        std::string_view title;   ///< The project's name.
        std::string_view license; ///< The name of the license it is used under.
        std::string_view url;     ///< Where the project lives.
    };

    /// The registry of projects, defined in the library so that every image linking core-cpp
    /// registers into one list.
    /// @return The registered projects.
    CORE_CLI_API std::vector<Project>& store();

    inline void registerProjects(Project project)
    {
        store().emplace_back(project);
        using core::toLower;
        std::sort(store().begin(), store().end(), [](auto const& a, auto const& b) {
            return toLower(a.title) < toLower(b.title);
        });
    }

    template <typename... Args>
    void registerProjects(Project project0, Args... more)
    {
        store().emplace_back(project0);
        registerProjects(more...);
    }
} // namespace about

} // end namespace core::cli

// {{{ type formatters
/// Formats an option value as its alternative would be formatted.
template <>
struct std::formatter<core::cli::Value>
{
    /// @param ctx The format specification, which must be empty.
    /// @return The end of the specification.
    auto parse(format_parse_context& ctx) -> format_parse_context::iterator { return ctx.begin(); }
    /// @param value The value to format.
    /// @param ctx The context to format into.
    /// @return The output iterator past the written text.
    auto format(core::cli::Value const& value, auto& ctx) const
    {
        if (std::holds_alternative<bool>(value))
            return std::format_to(ctx.out(), "{}", std::get<bool>(value));
        else if (std::holds_alternative<int>(value))
            return std::format_to(ctx.out(), "{}", std::get<int>(value));
        else if (std::holds_alternative<unsigned>(value))
            return std::format_to(ctx.out(), "{}", std::get<unsigned>(value));
        else if (std::holds_alternative<double>(value))
            return std::format_to(ctx.out(), "{}", std::get<double>(value));
        else if (std::holds_alternative<std::string>(value))
            return std::format_to(ctx.out(), "{}", std::get<std::string>(value));
        else
            return std::format_to(ctx.out(), "?");
        // return std::format_to(ctx.out(), "{}..{}", range.from, range.to);
    }
};
// }}}
