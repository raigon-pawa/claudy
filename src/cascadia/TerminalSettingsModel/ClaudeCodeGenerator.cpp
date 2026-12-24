// Copyright (c) Microsoft Corporation.
// Licensed under the MIT license.

#include "pch.h"

#include "ClaudeCodeGenerator.h"

#include "../../inc/DefaultSettings.h"
#include "DynamicProfileUtils.h"

using namespace winrt::Microsoft::Terminal::Settings::Model;

static constexpr std::wstring_view ClaudeCodeGeneratorNamespace{ L"Claudy.ClaudeCode" };
static constexpr std::wstring_view ClaudeCodeGeneratorIconPath{ L"ms-appx:///ProfileGeneratorIcons/ClaudeCode.png" };
static constexpr std::wstring_view ClaudeExe{ L"claude.exe" };

// Returns true if the given path is a program that this version of Windows can run. This only looks at
// the file's header. If npm skipped the postinstall step its claude.exe is a text file and not a program.
static bool _isExecutable(const std::filesystem::path& path) noexcept
{
    std::error_code ec;
    DWORD binaryType = 0;
    return std::filesystem::is_regular_file(path, ec) && GetBinaryTypeW(path.c_str(), &binaryType);
}

// Searches the PATH variable. This doesn't use SearchPathW, because it can also
// search the application directory and the current directory.
static std::filesystem::path _findInPath()
{
    const auto pathVariable = wil::TryGetEnvironmentVariableW<std::wstring>(L"PATH");
    // Older versions of the Claude desktop app put an unrelated Claude.exe in here.
    const auto windowsApps = wil::ExpandEnvironmentStringsW<std::wstring>(LR"(%LOCALAPPDATA%\Microsoft\WindowsApps)");

    for (const auto& part : til::split_iterator{ std::wstring_view{ pathVariable }, L';' })
    {
        auto directory = part;
        while (!directory.empty() && (directory.back() == L'\\' || directory.back() == L'"'))
        {
            directory.remove_suffix(1);
        }
        while (!directory.empty() && directory.front() == L'"')
        {
            directory.remove_prefix(1);
        }

        // This runs on every settings load. --> Network paths (\\server\share) are skipped, because they may be slow.
        if (directory.size() < 2 || directory[1] != L':' || til::equals_insensitive_ascii(directory, windowsApps))
        {
            continue;
        }

        // operator/ would turn "C:" into the drive relative path "C:claude.exe".
        std::wstring candidate{ directory };
        candidate.push_back(L'\\');
        candidate.append(ClaudeExe);
        if (_isExecutable(candidate))
        {
            return candidate;
        }
    }

    return {};
}

// WinGet doesn't always create a link to the program in WinGet\Links. If it doesn't, the
// program is only found in a folder named after the package ID and the package source.
static std::filesystem::path _findInWinGetPackages(const wchar_t* packagesDirectory)
{
    std::error_code ec;
    std::filesystem::directory_iterator it{ wil::ExpandEnvironmentStringsW<std::wstring>(packagesDirectory), ec };
    for (const auto end = std::filesystem::directory_iterator{}; !ec && it != end; it.increment(ec))
    {
        if (til::starts_with(std::wstring_view{ it->path().filename().native() }, L"Anthropic.ClaudeCode_"))
        {
            auto candidate = it->path() / ClaudeExe;
            if (_isExecutable(candidate))
            {
                return candidate;
            }
        }
    }

    return {};
}

static std::filesystem::path _findClaude()
{
    // The native installer.
    if (std::filesystem::path path{ wil::ExpandEnvironmentStringsW<std::wstring>(LR"(%USERPROFILE%\.local\bin\claude.exe)") }; _isExecutable(path))
    {
        return path;
    }

    if (auto path = _findInPath(); !path.empty())
    {
        return path;
    }

    // The app may have been started before Claude Code was installed, in which case our PATH is outdated.
    for (const auto candidate : {
             LR"(%LOCALAPPDATA%\Microsoft\WinGet\Links\claude.exe)",
             LR"(%ProgramFiles%\WinGet\Links\claude.exe)",
         })
    {
        if (std::filesystem::path path{ wil::ExpandEnvironmentStringsW<std::wstring>(candidate) }; _isExecutable(path))
        {
            return path;
        }
    }

    for (const auto directory : {
             LR"(%LOCALAPPDATA%\Microsoft\WinGet\Packages)",
             LR"(%ProgramFiles%\WinGet\Packages)",
         })
    {
        if (auto path = _findInWinGetPackages(directory); !path.empty())
        {
            return path;
        }
    }

    // npm install -g
    if (std::filesystem::path path{ wil::ExpandEnvironmentStringsW<std::wstring>(LR"(%APPDATA%\npm\node_modules\@anthropic-ai\claude-code\bin\claude.exe)") }; _isExecutable(path))
    {
        return path;
    }

    return {};
}

std::wstring_view ClaudeCodeGenerator::GetNamespace() const noexcept
{
    return ClaudeCodeGeneratorNamespace;
}

std::wstring_view ClaudeCodeGenerator::GetDisplayName() const noexcept
{
    return RS_(L"ClaudeCodeGeneratorDisplayName");
}

std::wstring_view ClaudeCodeGenerator::GetIcon() const noexcept
{
    return ClaudeCodeGeneratorIconPath;
}

// Method Description:
// - Checks if Claude Code is installed, and if it is, creates a profile to launch it.
// Arguments:
// - <none>
// Return Value:
// - a vector with the Claude Code profile, if available.
void ClaudeCodeGenerator::GenerateProfiles(std::vector<winrt::com_ptr<implementation::Profile>>& profiles) const
{
    const auto claude = _findClaude();
    if (claude.empty())
    {
        return;
    }

    std::wstring commandline;
    commandline.push_back(L'"');
    commandline.append(claude.native());
    commandline.push_back(L'"');

    auto profile{ CreateDynamicProfile(ProfileName) };
    profile->Commandline(winrt::hstring{ commandline });
    profile->StartingDirectory(winrt::hstring{ DEFAULT_STARTING_DIRECTORY });
    profile->DefaultAppearance().DarkColorSchemeName(L"Claudy Dark");
    profile->DefaultAppearance().LightColorSchemeName(L"Claudy Light");
    profile->DefaultAppearance().AdjustIndistinguishableColors(winrt::Microsoft::Terminal::Core::AdjustTextMode::Indexed);
    profiles.emplace_back(std::move(profile));
}
