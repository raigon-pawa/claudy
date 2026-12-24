// Copyright (c) Microsoft Corporation.
// Licensed under the MIT license.

#include "pch.h"
#include "GitBranch.h"

#include "LocalPath.h"

using namespace std::string_view_literals;

static constexpr size_t MaxBranchLength = 256;

// Returns true if the drive of the given path is part of this machine. This doesn't access the drive.
static bool _isLocalDrive(const std::filesystem::path& path)
{
    switch (GetDriveTypeW(path.root_path().c_str()))
    {
    case DRIVE_UNKNOWN:
    case DRIVE_NO_ROOT_DIR:
    case DRIVE_REMOTE:
        return false;
    default:
        return true;
    }
}

// Resolves all symbolic links in the given path. If we just opened the path, then Windows
// would follow them, even if they lead to another machine. That's why we look before each step.
// (Junctions are fine, because they can only lead to a directory on this machine.)
// Returns an empty path if it doesn't exist, or if it isn't on this machine.
static std::filesystem::path _resolve(std::filesystem::path path)
{
    static constexpr auto maxLinks = 16;

    for (auto links = 0; links <= maxLinks; ++links)
    {
        path = path.lexically_normal();
        if (!LocalPath::IsDrivePath(path.native()) || !_isLocalDrive(path))
        {
            return {};
        }

        const auto relative = path.relative_path();
        auto current = path.root_path();
        auto foundLink = false;

        for (auto it = relative.begin(); it != relative.end(); ++it)
        {
            // Paths with a trailing separator end in an empty component.
            if (it->empty())
            {
                continue;
            }
            current /= *it;

            FILE_ATTRIBUTE_TAG_INFO info{};
            {
                const wil::unique_hfile file{ CreateFileW(current.c_str(),
                                                          FILE_READ_ATTRIBUTES,
                                                          FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                                          nullptr,
                                                          OPEN_EXISTING,
                                                          FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT,
                                                          nullptr) };
                if (!file || !GetFileInformationByHandleEx(file.get(), FileAttributeTagInfo, &info, sizeof(info)))
                {
                    return {};
                }
            }

            if (WI_IsFlagSet(info.FileAttributes, FILE_ATTRIBUTE_REPARSE_POINT) && info.ReparseTag == IO_REPARSE_TAG_SYMLINK)
            {
                auto target = current.parent_path() / std::filesystem::read_symlink(current);
                while (++it != relative.end())
                {
                    target /= *it;
                }
                path = std::move(target);
                foundLink = true;
                break;
            }
        }

        if (!foundLink)
        {
            return current;
        }
    }

    return {};
}

// Reads the first line of a small file. The given path must have been resolved already.
static std::wstring _readFirstLine(const std::filesystem::path& path)
{
    const wil::unique_hfile file{ CreateFileW(path.c_str(),
                                              GENERIC_READ,
                                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                              nullptr,
                                              OPEN_EXISTING,
                                              FILE_ATTRIBUTE_NORMAL,
                                              nullptr) };
    std::array<char, 2048> buffer;
    DWORD read = 0;
    if (!file || !ReadFile(file.get(), buffer.data(), gsl::narrow_cast<DWORD>(buffer.size()), &read, nullptr))
    {
        return {};
    }

    const std::string_view text{ buffer.data(), read };
    return til::u8u16(text.substr(0, text.find_first_of("\r\n"sv)));
}

// If the line is "key value", this returns the value without surrounding spaces.
static std::wstring_view _valueOf(std::wstring_view line, const std::wstring_view key) noexcept
{
    if (!til::starts_with(line, key))
    {
        return {};
    }
    line.remove_prefix(key.size());

    static constexpr auto whitespace = L" \t"sv;
    const auto begin = line.find_first_not_of(whitespace);
    if (begin == std::wstring_view::npos)
    {
        return {};
    }
    return line.substr(begin, line.find_last_not_of(whitespace) - begin + 1);
}

static std::wstring _branchFromHead(const std::wstring_view head)
{
    if (auto ref = _valueOf(head, L"ref:"sv); !ref.empty())
    {
        static constexpr auto prefix = L"refs/heads/"sv;
        if (til::starts_with(ref, prefix))
        {
            ref.remove_prefix(prefix.size());
        }
        // Repositories in the reftable format only have this placeholder in HEAD.
        if (ref == L".invalid"sv)
        {
            return {};
        }
        return std::wstring{ ref.substr(0, MaxBranchLength) };
    }

    // This is a "detached HEAD": No branch is checked out, but a commit.
    static constexpr size_t shortCommitLength = 7;
    const auto commit = head.substr(0, shortCommitLength);
    if (commit.size() == shortCommitLength && commit.find_first_not_of(L"0123456789abcdef"sv) == std::wstring_view::npos)
    {
        return std::wstring{ commit };
    }

    return {};
}

std::wstring GitBranch::Read(const std::wstring_view directory) noexcept
try
{
    // Relative paths and those with a mere drive letter would depend on our own current directory.
    if (!LocalPath::IsDrivePath(directory))
    {
        return {};
    }

    for (auto current = _resolve(std::filesystem::path{ directory }); !current.empty();)
    {
        auto gitDirectory = _resolve(current / L".git");

        // Worktrees and submodules have a file here that points at the real directory.
        if (!gitDirectory.empty() && std::filesystem::is_regular_file(gitDirectory))
        {
            const auto line = _readFirstLine(gitDirectory);
            const auto target = _valueOf(line, L"gitdir:"sv);
            if (target.empty() ||
                (!LocalPath::IsDrivePath(target) && (target.front() == L'\\' || target.front() == L'/' || target.find(L':') != std::wstring_view::npos)))
            {
                return {};
            }
            gitDirectory = _resolve(current / std::filesystem::path{ target });
        }

        if (!gitDirectory.empty())
        {
            if (const auto head = _resolve(gitDirectory / L"HEAD"); !head.empty())
            {
                return _branchFromHead(_readFirstLine(head));
            }
        }

        auto parent = current.parent_path();
        if (parent == current)
        {
            break;
        }
        current = std::move(parent);
    }

    return {};
}
catch (...)
{
    // An unreadable repository just means that there's no branch to show.
    return {};
}
