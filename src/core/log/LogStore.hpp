// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <core/Utils.hpp>
#include <core/log/LogExport.hpp>

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <format>
#include <functional>
#include <iostream>
#include <iterator>
#include <memory>
#include <source_location>
#include <string>
#include <string_view>
#include <vector>

/// @file
/// Categorised logging: named categories, each enabled or not, writing through a sink.
///
/// A category is a process-wide object that registers itself by name, so a filter string
/// (configure()) can enable a set of them by name, as `LOG=net.*` does for core-cpp's test
/// binaries. Where the output goes and how a line looks is `<core/log/LogSink.hpp>`.
///
/// The sink and formatter last installed with setSink() and setFormatter() are the store's, not
/// only those of the categories that existed then: a category constructed afterwards starts out
/// with them too, so a category a library creates lazily -- or one in a translation unit whose
/// static initialisation ran late -- writes where the program said logging goes.

namespace core::log
{

class Category;
class Sink;

/// Where a message was logged from.
using SourceLocation = std::source_location;

/// Builds one message of a category, and writes it to the category's sink when it is destroyed.
class MessageBuilder
{
  private:
    Category const& _category;
    SourceLocation _location;
    std::string _buffer;

  public:
    /// Starts an empty message.
    /// @param cat The category the message is written through.
    /// @param loc Where the message is logged from.
    explicit MessageBuilder(Category const& cat, SourceLocation loc = SourceLocation::current());

    /// @return The category the message is written through.
    [[nodiscard]] Category const& getCategory() const noexcept { return _category; }
    /// @return Where the message was logged from.
    [[nodiscard]] SourceLocation const& location() const noexcept { return _location; }

    /// @return The text appended so far, unformatted.
    [[nodiscard]] std::string const& text() const noexcept { return _buffer; }

    /// Appends text verbatim.
    /// @param msg The text to append.
    /// @return This builder, for chaining.
    MessageBuilder& append(std::string_view msg)
    {
        _buffer += msg;
        return *this;
    }

    /// Appends text formatted with std::format syntax.
    /// @param fmt The format string.
    /// @param args The values to format.
    /// @return This builder, for chaining.
    template <typename... Ts>
    MessageBuilder& append(std::string_view fmt, Ts const&... args)
    {
        _buffer += std::vformat(fmt, std::make_format_args(args...));
        return *this;
    }

    /// Appends text verbatim; the call form of append().
    /// @param msg The text to append.
    /// @return This builder, for chaining.
    MessageBuilder& operator()(std::string const& msg)
    {
        _buffer += msg;
        return *this;
    }

    /// Appends formatted text; the call form of append().
    /// @param fmt The format string.
    /// @param args The values to format.
    /// @return This builder, for chaining.
    template <typename... Ts>
    MessageBuilder& operator()(std::string_view fmt, Ts const&... args)
    {
        _buffer += std::vformat(fmt, std::make_format_args(args...));
        return *this;
    }

    /// @return The line as the sink receives it: the category's formatter applied, or else the text
    ///         ending in a newline (empty when nothing was appended).
    [[nodiscard]] std::string message() const;

    ~MessageBuilder();
};

/// Defines a logging category, such as: error, warning, metrics, vt.backend, or renderer.
///
/// A program can have multiple logging categories, all pointing to the same
/// or each to an individual logging sink.
class Category
{
  public:
    /// Turns a message into the line its sink writes.
    using Formatter = std::function<std::string(MessageBuilder const&)>;
    /// Whether a category writes its messages.
    enum class State : std::uint8_t
    {
        /// Messages are written.
        Enabled,
        /// Messages are dropped.
        Disabled
    };
    /// Whether a category is listed to the user, such as in a help text of available categories.
    enum class Visibility : std::uint8_t
    {
        /// Listed.
        Public,
        /// Not listed.
        Hidden
    };

    /// Creates a category and registers it under its name, with the sink and formatter installed now.
    /// @param name The unique name a filter selects it by, such as `net.http`; must outlive the category.
    /// @param desc What the category logs; must outlive the category.
    /// @param state Whether it starts enabled.
    /// @param visibility Whether it is listed.
    Category(std::string_view name,
             std::string_view desc,
             State state = State::Disabled,
             Visibility visibility = Visibility::Public) noexcept;
    ~Category();

    /// @return The name a filter selects this category by.
    [[nodiscard]] std::string_view name() const noexcept { return _name; }
    /// @return What this category logs.
    [[nodiscard]] std::string_view description() const noexcept { return _description; }

    /// @return Whether this category writes its messages.
    [[nodiscard]] bool isEnabled() const noexcept { return _state == State::Enabled; }
    /// Enables or disables this category.
    /// @param enabled Whether to write messages from now on.
    void enable(bool enabled = true) noexcept { _state = enabled ? State::Enabled : State::Disabled; }
    /// Disables this category.
    void disable() noexcept { _state = State::Disabled; }

    /// @return Whether this category is listed.
    [[nodiscard]] bool visible() const noexcept { return _visibility == Visibility::Public; }
    /// Lists or hides this category.
    /// @param visible Whether to list it.
    void setVisible(bool visible) { _visibility = visible ? Visibility::Public : Visibility::Hidden; }

    /// @return Whether this category writes its messages, so `if (cat)` guards building a costly message.
    operator bool() const noexcept { return isEnabled(); }

    /// @return The formatter this category's messages are rendered with.
    [[nodiscard]] Formatter const& getFormatter() const { return _formatter; }
    /// Replaces this category's formatter.
    /// @param formatter The new formatter.
    void setFormatter(Formatter formatter) { _formatter = std::move(formatter); }

    /// Redirects this category to another sink.
    /// @param s The sink to write to; must outlive the category or be replaced first.
    void setSink(Sink& s) { _sink = s; }
    /// @return The sink this category writes to.
    [[nodiscard]] Sink& sink() const noexcept { return _sink.get(); }

    /// Starts a message, written when the returned builder is destroyed.
    /// @param location Where the message is logged from.
    /// @return The message's builder.
    [[nodiscard]] MessageBuilder build(SourceLocation location = SourceLocation::current()) const
    {
        return MessageBuilder(*this, location);
    }

    /// Starts a message; the call form of build().
    /// @param location Where the message is logged from.
    /// @return The message's builder.
    [[nodiscard]] MessageBuilder operator()(SourceLocation location = SourceLocation::current()) const
    {
        return MessageBuilder(*this, location);
    }

    /// Renders a message as `[category:file:line]: text` and a newline.
    /// @param message The message to render.
    /// @return The rendered line.
    static std::string defaultFormatter(MessageBuilder const& message);

  private:
    std::string_view _name;
    std::string_view _description;
    State _state;
    Visibility _visibility;
    Formatter _formatter;
    std::reference_wrapper<Sink> _sink;
};

/// Logging sink API.
///
/// Such as the console, a log file, or UDP endpoint.
class CORE_LOG_API Sink
{
  public:
    /// Writes one rendered line to the destination.
    using Writer = std::function<void(std::string_view const&)>;

    /// Creates a sink writing through a callback.
    /// @param enabled Whether the sink writes what it is given.
    /// @param writer Receives each rendered line.
    Sink(bool enabled, Writer writer);
    /// Creates a sink writing to a stream it does not own, flushing after each line.
    /// @param enabled Whether the sink writes what it is given.
    /// @param output The stream; must outlive the sink.
    Sink(bool enabled, std::ostream& output);
    /// Creates a sink writing to a stream it shares ownership of, flushing after each line.
    /// @param enabled Whether the sink writes what it is given.
    /// @param f The stream.
    Sink(bool enabled, std::shared_ptr<std::ostream> f);

    /// Replaces where this sink writes.
    /// @param writer Receives each rendered line from now on.
    void setWriter(Writer writer);

    /// Writes given built message to this sink.
    void write(MessageBuilder const& message);

    /// Enables or disables this sink.
    /// @param enabled Whether to write what it is given from now on.
    void setEnabled(bool enabled) { _enabled = enabled; }

    /// @return Whether this sink writes what it is given.
    [[nodiscard]] bool isEnabled() const noexcept { return _enabled; }

    /// The standard debug-logging sink: standard error, disabled until setEnabled(true).
    ///
    /// Standard error rather than standard output, which is the program's own output: a program
    /// whose standard output carries data -- a protocol, a pipeline's payload -- must not find log
    /// lines in it. This is the sink installedSink() answers until a program installs another.
    static Sink& console();
    /// A sink to standard error, enabled.
    static Sink& errorConsole();

  private:
    bool _enabled;
    Writer _writer;
};

/// The registry is defined in the library, so every image linking core-cpp registers into, and
/// filters over, one list.
/// @return Every category that exists now, in the order they were constructed.
CORE_LOG_API std::vector<std::reference_wrapper<Category>>& get();

/// @param categoryName The name to look up.
/// @return The category of that name, or nullptr if none exists.
Category* get(std::string_view categoryName);

/// Points every category at @p sink: every one that exists now, and every one constructed from now on.
///
/// @p sink must outlive every category that uses it, or be replaced first.
/// @param sink The sink to install.
CORE_LOG_API void setSink(Sink& sink);

/// Gives every category the formatter @p f: every one that exists now, and every one constructed
/// from now on.
/// @param f The formatter to install; an empty one writes the bare text.
CORE_LOG_API void setFormatter(Category::Formatter const& f);

/// @return The sink a category constructed now starts out with: the one last given to setSink(),
///         or Sink::console() before any was.
[[nodiscard]] CORE_LOG_API Sink& installedSink();

/// @return The formatter a category constructed now starts out with: the one last given to
///         setFormatter(), or an empty one before any was.
[[nodiscard]] CORE_LOG_API Category::Formatter const& installedFormatter();

/// Enables (or disables) the category named @p categoryName, if it exists.
void enable(std::string_view categoryName, bool enabled = true);

/// Disables the category named @p categoryName, if it exists.
void disable(std::string_view categoryName);

/// Applies a category filter; see its definition below.
void configure(std::string_view filterString);

// {{{ implementation
inline std::string MessageBuilder::message() const
{
    if (_category.getFormatter())
        return _category.getFormatter()(*this);
    else if (!_buffer.empty() && _buffer.back() == '\n')
        return _buffer;
    else if (!_buffer.empty())
        return _buffer + '\n';
    else
        return "";
}

inline Category* get(std::string_view categoryName)
{
    for (auto const& cat: get())
        if (cat.get().name() == categoryName)
            return &cat.get();
    return nullptr;
}

inline void enable(std::string_view categoryName, bool enabled)
{
    for (auto const& cat: get())
        if (cat.get().name() == categoryName)
            cat.get().enable(enabled);
}

inline void disable(std::string_view categoryName)
{
    enable(categoryName, false);
}

/// Decides whether one filter pattern selects a category.
///
/// The single definition of the filter grammar, so `configure()` and any caller that wants to
/// report unmatched patterns cannot disagree about what a pattern means.
/// @param pattern One filter element; a trailing `*` makes it a prefix match.
/// @param categoryName The category's name.
/// @return Whether @p pattern selects @p categoryName. An empty pattern selects nothing.
[[nodiscard]] inline bool matchesFilterPattern(std::string_view pattern,
                                               std::string_view categoryName) noexcept
{
    // An empty element ("a,,b") has no back() to inspect, and matches nothing.
    if (pattern.empty())
        return false;
    if (pattern.back() != '*')
        return categoryName == pattern;
    // TODO: '*' excludes hidden categories
    //
    // starts_with, not the three-iterator std::equal this used to be: that form bounds only the
    // PATTERN range, so a pattern longer than the category name (e.g. "vthost.*" against
    // "error") read past the end of the name.
    return categoryName.starts_with(pattern.substr(0, pattern.size() - 1));
}

/// Applies a category filter: "all", or a comma-separated list of names each with an optional
/// trailing `*` prefix wildcard.
///
/// This is a SELECTION, not a union — every category the filter does not name is DISABLED.
/// The `error` category is deliberately exempt: errors are not a debug tier, and asking for
/// extra detail (`--log vthost.trace.proto`, `LOG=vt.parser`) must never take failure reporting
/// away. Every caller gets that guarantee, rather than each remembering to restore it.
///
/// @param filterString The filter to apply; an empty string disables everything but `error`.
inline void configure(std::string_view filterString)
{
    // Restored at the end, so an explicit "error" in the filter is not the only way to keep it.
    if (filterString == "all")
    {
        for (auto& category: get())
            category.get().enable();
    }
    else
    {
        auto const filters = core::split(filterString, ',');
        for (auto& category: get())
        {
            category.get().enable(std::ranges::any_of(filters, [&](std::string_view filterPattern) {
                return matchesFilterPattern(filterPattern, category.get().name());
            }));
        }
    }

    // By NAME rather than by touching the errorLog object, which is declared further down this
    // header; the registry lookup needs no declaration order.
    enable("error");
}

inline MessageBuilder::MessageBuilder(Category const& cat, SourceLocation location):
    _category { cat }, _location { location }
{
}

inline MessageBuilder::~MessageBuilder()
{
    _category.sink().write(*this);
}

inline Category::Category(std::string_view name,
                          std::string_view desc,
                          State state,
                          Visibility visibility) noexcept:
    _name { name },
    _description { desc },
    _state { state },
    _visibility { visibility },
    // What the program installed, not the console: a category constructed after the program set up
    // its logging would otherwise still write to the console sink.
    _formatter { installedFormatter() },
    _sink { installedSink() }
{
    assert(std::none_of(get().begin(), get().end(), [&](Category const& x) { return x.name() == _name; }));
    get().emplace_back(*this);
}

inline Category::~Category()
{
    std::erase_if(get(),
                  [this](std::reference_wrapper<Category> const& each) { return &each.get() == this; });
}

inline std::string Category::defaultFormatter(MessageBuilder const& message)
{
    return std::format("[{}:{}:{}]: {}\n",
                       message.getCategory().name(),
                       message.location().file_name(),
                       message.location().line(),
                       message.text());
}

inline void Sink::write(MessageBuilder const& message)
{
    if (_enabled && message.getCategory().isEnabled())
        _writer(message.message());
}

inline void Sink::setWriter(Writer writer)
{
    _writer = std::move(writer);
}
// }}}

/// The one `error` category: enabled from the start, and kept enabled by configure().
///
/// Constructed in the library: a category registers itself by name and refuses a second of the same
/// name, so one built in each image that includes this header would be refused in the second.
/// @return The category.
[[nodiscard]] CORE_LOG_API Category& errorCategory() noexcept;

/// The `fatal` category behind fatal(), constructed in the library for the reason errorCategory() is.
/// @return The category.
[[nodiscard]] CORE_LOG_API Category& fatalCategory() noexcept;

/// The `error` category: a reference to errorCategory(), initialised in every translation unit that
/// includes this header before that unit's first use of it.
///
/// Internal linkage on purpose: a mutable object with external linkage defined in a header is one per
/// shared library, which is what errorCategory() exists to avoid. This is a reference to the one
/// object, so a copy per translation unit is a copy of a pointer.
[[maybe_unused]] static Category& errorLog = errorCategory();

/// Starts a message in the `error` category; `errorLog()("...")` reads like a call to a logger.
#define errorLog() (::core::log::errorLog())

} // namespace core::log
