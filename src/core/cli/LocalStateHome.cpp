// SPDX-License-Identifier: Apache-2.0
#include <core/cli/detail/LocalStateHome.hpp>

#include <core/Utf8Path.hpp>

#include <system_error>
#include <utility>

namespace core::cli::detail
{

std::optional<std::filesystem::path> temporaryDirectory()
{
    auto error = std::error_code {};
    auto directory = std::filesystem::temp_directory_path(error);
    return error ? std::nullopt : std::optional { std::move(directory) };
}

std::filesystem::path localStateHome(Environment const& env,
                                     [[maybe_unused]] std::function<std::string()> const& home,
                                     std::function<std::optional<std::filesystem::path>()> const& temporary)
{
    // Each value is UTF-8, as the environment answers it, so each goes through pathFromUtf8():
    // the narrow constructor reads the ANSI code page on Windows. A value that is not UTF-8 names
    // no directory there, so the next candidate is tried, as for one that is unset.
    if (auto const p = env.get("XDG_STATE_HOME"); p && !p->empty())
        if (auto path = pathFromUtf8(*p))
            return *std::move(path);

#ifdef _WIN32
    if (auto const p = env.get("LOCALAPPDATA"); p && !p->empty())
        if (auto path = pathFromUtf8(*p))
            return *std::move(path);
#else
    if (auto const directory = home(); !directory.empty())
        if (auto const path = pathFromUtf8(directory))
            return *path / ".local" / "state";
#endif

    return temporary().value_or(std::filesystem::path { "/tmp" });
}

} // namespace core::cli::detail
