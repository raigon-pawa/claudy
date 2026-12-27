// Copyright (c) Microsoft Corporation.
// Licensed under the MIT license.

#include "pch.h"
#include "ClaudeProcess.h"
#include "ClaudeSessions.h"

#include <TlHelp32.h>
#include <winternl.h>

#include <winrt/Windows.Data.Json.h>

using namespace winrt::Windows::Data::Json;

// The files are about 1 KiB in size.
static constexpr DWORD MaxFileSize = 64 * 1024;
// A limit for how many processes we look at per terminal.
static constexpr size_t MaxDescendants = 256;

namespace
{
    struct Process
    {
        DWORD id = 0;
        std::wstring name;
    };

    using ProcessTree = std::unordered_multimap<DWORD, Process>; // The key is the ID of the parent.
}

static ProcessTree _takeSnapshot(std::unordered_map<DWORD, std::wstring>& names)
{
    ProcessTree tree;
    const wil::unique_handle snapshot{ CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0) };
    if (!snapshot || snapshot.get() == INVALID_HANDLE_VALUE)
    {
        return tree;
    }

    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    for (auto ok = Process32FirstW(snapshot.get(), &entry); ok; ok = Process32NextW(snapshot.get(), &entry))
    {
        const std::wstring name{ &entry.szExeFile[0] };
        names.emplace(entry.th32ProcessID, name);
        if (entry.th32ProcessID != entry.th32ParentProcessID)
        {
            tree.emplace(entry.th32ParentProcessID, Process{ entry.th32ProcessID, name });
        }
    }
    return tree;
}

static uint64_t _toInteger(const FILETIME& time) noexcept
{
    return (static_cast<uint64_t>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
}

// Returns 0 if the process is gone or if we aren't allowed to know.
static uint64_t _creationTime(const HANDLE process) noexcept
{
    FILETIME creation{}, exit{}, kernel{}, user{};
    return process && GetProcessTimes(process, &creation, &exit, &kernel, &user) ? _toInteger(creation) : 0;
}

static std::wstring _commandline(const HANDLE process)
{
    // Unlike reading it from the memory of the process, this needs few access rights. It's supported since Windows 8.1.
    static constexpr auto processCommandLineInformation = static_cast<PROCESSINFOCLASS>(60);
    static const auto query = reinterpret_cast<decltype(&NtQueryInformationProcess)>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationProcess"));

    ULONG size = 0;
    if (!query || !process)
    {
        return {};
    }
    std::ignore = query(process, processCommandLineInformation, nullptr, 0, &size);
    if (size < sizeof(UNICODE_STRING) || size > 1024 * 1024)
    {
        return {};
    }

    std::vector<uint64_t> buffer(size / sizeof(uint64_t) + 1); // for the alignment
    if (query(process, processCommandLineInformation, buffer.data(), size, &size) < 0)
    {
        return {};
    }
    const auto str = reinterpret_cast<const UNICODE_STRING*>(buffer.data());
    return str->Buffer ? std::wstring{ str->Buffer, str->Length / sizeof(wchar_t) } : std::wstring{};
}

bool ClaudeProcess::IsRemoteControlCommandline(const wchar_t* const commandline)
{
    if (!commandline || !*commandline)
    {
        return false;
    }
    auto argc = 0;
    const wil::unique_hlocal_ptr<PWSTR[]> argv{ CommandLineToArgvW(commandline, &argc) };
    if (!argv || argc < 2)
    {
        return false;
    }
    const std::wstring_view command{ argv[1] };
    return command == L"remote-control" || command == L"rc";
}

// Returns true if this is the name or path of Claude Code.
static bool _isClaudeExecutable(std::wstring_view path)
{
    if (const auto pos = path.find_last_of(L"\\/"); pos != std::wstring_view::npos)
    {
        path.remove_prefix(pos + 1);
    }
    return til::equals_insensitive_ascii(path, std::wstring_view{ L"claude" }) ||
           til::equals_insensitive_ascii(path, std::wstring_view{ L"claude.exe" }) ||
           til::equals_insensitive_ascii(path, std::wstring_view{ L"claude.cmd" });
}

std::optional<std::wstring> ClaudeProcess::ResumeCommandline(std::wstring_view commandline, const std::wstring_view sessionId, const bool isRoot)
{
    static constexpr std::wstring_view option{ L" --resume " };
    static constexpr size_t guidLength = 36;

    // It's already there if this terminal was opened from a saved tab group.
    if (commandline.size() > option.size() + guidLength)
    {
        const auto rest = commandline.substr(0, commandline.size() - option.size() - guidLength);
        if (commandline.substr(rest.size(), option.size()) == option && ClaudeSessions::IsPlainGuid(commandline.substr(commandline.size() - guidLength)))
        {
            commandline = rest;
        }
    }

    const std::wstring copy{ commandline };
    auto argc = 0;
    const wil::unique_hlocal_ptr<PWSTR[]> argv{ copy.empty() ? nullptr : CommandLineToArgvW(copy.c_str(), &argc) };

    if (isRoot)
    {
        // Leave the arguments away, because there may be a prompt.
        const std::wstring_view executable{ argv && argc > 0 && _isClaudeExecutable(argv[0]) ? argv[0] : L"claude.exe" };
        return fmt::format(FMT_COMPILE(L"\"{}\"{}{}"), executable, option, sessionId);
    }

    // For instance "cmd.exe /k claude"
    for (auto i = 1; argv && i < argc; ++i)
    {
        const std::wstring_view argument{ argv[i] };
        if (_isClaudeExecutable(argument))
        {
            if (i == argc - 1 && commandline.ends_with(argument))
            {
                return fmt::format(FMT_COMPILE(L"{}{}{}"), commandline, option, sessionId);
            }
            return std::nullopt;
        }
        // For instance "pwsh.exe -NoExit -Command "claude --model opus""
        if (const auto end = argument.find(L' '); end != std::wstring_view::npos && _isClaudeExecutable(argument.substr(0, end)))
        {
            return std::nullopt;
        }
    }
    return std::wstring{};
}

static std::wstring _getString(const JsonObject& object, const winrt::hstring& key)
{
    if (object.HasKey(key))
    {
        const auto value = object.GetNamedValue(key);
        if (value.ValueType() == JsonValueType::String)
        {
            return std::wstring{ value.GetString() };
        }
    }
    return {};
}

// Reads the file that Claude Code keeps for the given process.
// Returns false if there's none, or if it's a leftover of an earlier process with the same ID.
static bool _readFile(const std::filesystem::path& folder, const DWORD processId, const uint64_t creationTime, ClaudeProcess::Info& info)
{
    if (folder.empty() || creationTime == 0)
    {
        return false;
    }

    const auto path = folder / (std::to_wstring(processId) + L".json");
    const wil::unique_hfile file{ CreateFileW(path.c_str(),
                                              GENERIC_READ,
                                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                              nullptr,
                                              OPEN_EXISTING,
                                              FILE_ATTRIBUTE_NORMAL,
                                              nullptr) };
    LARGE_INTEGER size{};
    FILETIME lastWrite{};
    if (!file || !GetFileSizeEx(file.get(), &size) || size.QuadPart <= 0 || size.QuadPart > MaxFileSize ||
        !GetFileTime(file.get(), nullptr, nullptr, &lastWrite) || _toInteger(lastWrite) < creationTime)
    {
        return false;
    }

    std::string text(static_cast<size_t>(size.QuadPart), '\0');
    DWORD bytesRead = 0;
    if (!ReadFile(file.get(), text.data(), static_cast<DWORD>(text.size()), &bytesRead, nullptr))
    {
        return false;
    }
    text.resize(bytesRead);

    // It fails to parse if it's being written to right now.
    JsonObject object{ nullptr };
    if (!JsonObject::TryParse(winrt::to_hstring(text), object) || !object)
    {
        return false;
    }

    if (auto id = _getString(object, L"sessionId"); ClaudeSessions::IsPlainGuid(id))
    {
        info.sessionId = std::move(id);
        info.workingDirectory = _getString(object, L"cwd");
    }
    info.isRemote = !_getString(object, L"bridgeSessionId").empty();
    return true;
}

static bool _tryProcess(const Process& process, const HANDLE handle, const uint64_t creationTime, const std::filesystem::path& folder, ClaudeProcess::Info& info)
{
    const auto isClaude = til::equals_insensitive_ascii(process.name, std::wstring_view{ L"claude.exe" });
    // This is what it runs in if it was installed with a package manager.
    const auto isRuntime = til::equals_insensitive_ascii(process.name, std::wstring_view{ L"node.exe" }) ||
                           til::equals_insensitive_ascii(process.name, std::wstring_view{ L"bun.exe" });
    if (!isClaude && !isRuntime)
    {
        return false;
    }

    const auto hasFile = _readFile(folder, process.id, creationTime, info);
    if (!isClaude && !hasFile)
    {
        return false;
    }
    info.isRunning = true;
    if (isClaude && !info.isRemote)
    {
        info.isRemote = ClaudeProcess::IsRemoteControlCommandline(_commandline(handle).c_str());
    }
    return true;
}

static ClaudeProcess::Info _find(const DWORD rootId, const std::wstring& rootName, const ProcessTree& tree, const std::filesystem::path& folder)
{
    struct Item
    {
        Process process;
        uint64_t parentCreationTime = 0;
    };

    // This goes level by level and stops at the first match, because Claude Code also starts copies of itself.
    std::vector<Item> queue;
    queue.push_back({ { rootId, rootName }, 0 });

    for (size_t i = 0; i < queue.size() && i < MaxDescendants; ++i)
    {
        const auto item = queue[i];
        const wil::unique_handle handle{ OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, item.process.id) };
        const auto creationTime = _creationTime(handle.get());

        // Windows reuses process IDs. Something that's older than its parent is actually the child of another process.
        if (creationTime == 0 || creationTime < item.parentCreationTime)
        {
            continue;
        }

        if (ClaudeProcess::Info info; _tryProcess(item.process, handle.get(), creationTime, folder, info))
        {
            info.isRoot = i == 0;
            info.isResumable = ClaudeSessions::Exists(info.workingDirectory, info.sessionId);
            return info;
        }

        const auto [begin, end] = tree.equal_range(item.process.id);
        for (auto it = begin; it != end; ++it)
        {
            queue.push_back({ it->second, creationTime });
        }
    }
    return {};
}

std::vector<ClaudeProcess::Info> ClaudeProcess::Find(const std::vector<DWORD>& processIds) noexcept
{
    std::vector<Info> result;
    try
    {
        result.resize(processIds.size());

        std::unordered_map<DWORD, std::wstring> names;
        const auto tree = _takeSnapshot(names);
        const auto config = ClaudeSessions::ConfigFolder();
        const auto folder = config.empty() ? config : config / L"sessions";

        for (size_t i = 0; i < processIds.size(); ++i)
        {
            if (const auto it = names.find(processIds[i]); it != names.end())
            {
                try
                {
                    result[i] = _find(it->first, it->second, tree, folder);
                }
                catch (...)
                {
                    // The files are untrusted and may contain anything.
                }
            }
        }
    }
    catch (...)
    {
    }
    return result;
}
