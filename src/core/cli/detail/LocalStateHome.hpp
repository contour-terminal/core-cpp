// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <core/Environment.hpp>
#include <core/cli/CliExport.hpp>

#include <filesystem>
#include <functional>
#include <optional>
#include <string>

namespace core::cli::detail
{

/// The system's directory for temporary files.
/// @return It; nothing where the system has none, as an empty container has not.
[[nodiscard]] CORE_CLI_API std::optional<std::filesystem::path> temporaryDirectory();

/// The base directory an application's local state belongs under. It always names one, which need not exist:
/// an application starts on a system without a home and without a directory for temporary files, and whatever
/// writes its state there reports that the directory is missing.
/// @param env       The environment, whose state-directory variables come first.
/// @param home      Answers the user's home directory, empty where there is none. Asked only where no
/// variable
///                  names a directory: it may ask a directory service.
/// @param temporary Answers temporaryDirectory(). Asked only where there is no home either.
/// @return The directory.
[[nodiscard]] CORE_CLI_API std::filesystem::path localStateHome(
    Environment const& env,
    std::function<std::string()> const& home,
    std::function<std::optional<std::filesystem::path>()> const& temporary);

} // namespace core::cli::detail
