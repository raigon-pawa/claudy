// Copyright (c) Microsoft Corporation.
// Licensed under the MIT license.

#include "pch.h"
#include "ClaudeSessions.h"

#include <winrt/Windows.Data.Json.h>

using namespace winrt::Windows::Data::Json;

// NOTE: These files contain the user's conversations. Never log, cache or otherwise persist any
// of it. This includes exceptions, which is why the ones below are swallowed and not logged.

static constexpr size_t MaxSessions = 15;

// We'll read no more than 64 KiB per file, because they can be huge. Claude Code repeats the title
// every now and then, so it's usually found at the end. The first prompt is at the beginning.
static constexpr DWORD MaxHeadSize = 16 * 1024;
static constexpr DWORD MaxTailSize = 48 * 1024;

// Claude Code shortens longer folder names and then appends a hash of the full path.
static constexpr size_t MaxProjectNameLength = 200;

namespace
{
    // In the order in which they're preferred.
    struct TitleCandidates
    {
        std::wstring custom; // set by the user
        std::wstring generated;
        std::wstring firstPrompt;
        std::wstring lastPrompt;
    };
}

static constexpr bool _isAsciiAlphanumeric(const wchar_t ch) noexcept
{
    return (ch >= L'0' && ch <= L'9') || (ch >= L'A' && ch <= L'Z') || (ch >= L'a' && ch <= L'z');
}

static constexpr bool _isHexDigit(const wchar_t ch) noexcept
{
    return (ch >= L'0' && ch <= L'9') || (ch >= L'A' && ch <= L'F') || (ch >= L'a' && ch <= L'f');
}

bool ClaudeSessions::IsPlainGuid(const std::wstring_view str) noexcept
{
    if (str.size() != 36)
    {
        return false;
    }
    for (size_t i = 0; i < str.size(); ++i)
    {
        const auto isDash = i == 8 || i == 13 || i == 18 || i == 23;
        if (isDash ? str[i] != L'-' : !_isHexDigit(str[i]))
        {
            return false;
        }
    }
    return true;
}

std::wstring ClaudeSessions::ToLabel(const std::wstring_view text, const size_t maxLength)
{
    std::wstring label;
    auto pendingSpace = false;

    for (const auto ch : text)
    {
        // The bidirectional formatting characters could be used to make the text look like something else.
        if ((ch >= 0x200e && ch <= 0x200f) || (ch >= 0x202a && ch <= 0x202e) || (ch >= 0x2066 && ch <= 0x2069) || ch == 0x061c || ch == 0xfeff)
        {
            continue;
        }
        if (ch <= 0x20 || (ch >= 0x7f && ch <= 0xa0) || ch == 0x2028 || ch == 0x2029)
        {
            pendingSpace = !label.empty();
            continue;
        }
        if (label.size() + (pendingSpace ? 1 : 0) >= maxLength)
        {
            // Don't leave half a surrogate pair behind.
            if (!label.empty() && IS_HIGH_SURROGATE(label.back()))
            {
                label.pop_back();
            }
            label.push_back(L'\x2026'); // ellipsis
            break;
        }
        if (pendingSpace)
        {
            label.push_back(L' ');
            pendingSpace = false;
        }
        label.push_back(ch);
    }

    return label;
}

std::filesystem::path ClaudeSessions::ConfigFolder()
{
    // Just like Claude Code does it.
    if (const auto configDir = wil::TryGetEnvironmentVariableW<std::wstring>(L"CLAUDE_CONFIG_DIR"); !configDir.empty())
    {
        const std::filesystem::path path{ configDir };
        return path.is_absolute() ? path : std::filesystem::path{};
    }
    if (const auto userProfile = wil::TryGetEnvironmentVariableW<std::wstring>(L"USERPROFILE"); !userProfile.empty())
    {
        return std::filesystem::path{ userProfile } / L".claude";
    }
    return {};
}

// Returns the folder that contains the sessions of the given directory, or an empty path.
// The directory is untrusted. It's only ever used to come up with a name, without accessing it.
static std::filesystem::path _projectFolder(std::wstring_view workingDirectory)
{
    // Remove the trailing slashes, but not the one in "C:\".
    while (workingDirectory.size() > 3 && (workingDirectory.back() == L'\\' || workingDirectory.back() == L'/'))
    {
        workingDirectory.remove_suffix(1);
    }

    const auto config = ClaudeSessions::ConfigFolder();
    if (config.empty() || workingDirectory.empty())
    {
        return {};
    }
    const auto projects = config / L"projects";

    std::wstring name;
    for (const auto ch : workingDirectory.substr(0, MaxProjectNameLength + 1))
    {
        name.push_back(_isAsciiAlphanumeric(ch) ? ch : L'-');
    }
    if (name.size() <= MaxProjectNameLength)
    {
        return projects / name;
    }

    // We don't know the hash, so we can only use this if there's no ambiguity.
    name.resize(MaxProjectNameLength);
    WIN32_FIND_DATAW data{};
    const wil::unique_hfind find{ FindFirstFileExW((projects / (name + L"-*")).c_str(), FindExInfoBasic, &data, FindExSearchNameMatch, nullptr, 0) };
    if (!find)
    {
        return {};
    }
    const std::wstring match{ &data.cFileName[0] };
    if (FindNextFileW(find.get(), &data))
    {
        return {};
    }
    return projects / match;
}

static std::string _readAt(const HANDLE file, const uint64_t offset, const DWORD size)
{
    std::string buffer(size, '\0');
    OVERLAPPED overlapped{};
    overlapped.Offset = static_cast<DWORD>(offset);
    overlapped.OffsetHigh = static_cast<DWORD>(offset >> 32);
    DWORD bytesRead = 0;
    if (!ReadFile(file, buffer.data(), size, &bytesRead, &overlapped))
    {
        bytesRead = 0;
    }
    buffer.resize(bytesRead);
    return buffer;
}

// The Json classes throw if a key is missing or has an unexpected type. The next 3 functions don't.
static IJsonValue _getValue(const JsonObject& object, const winrt::hstring& key)
{
    if (object.HasKey(key))
    {
        return object.GetNamedValue(key);
    }
    return nullptr;
}

static winrt::hstring _getString(const JsonObject& object, const winrt::hstring& key)
{
    const auto value = _getValue(object, key);
    return value && value.ValueType() == JsonValueType::String ? value.GetString() : winrt::hstring{};
}

static bool _getBool(const JsonObject& object, const winrt::hstring& key)
{
    const auto value = _getValue(object, key);
    return value && value.ValueType() == JsonValueType::Boolean && value.GetBoolean();
}

// The content of a message is either a string or an array of blocks.
static winrt::hstring _getPrompt(const JsonObject& object)
{
    const auto message = _getValue(object, L"message");
    if (!message || message.ValueType() != JsonValueType::Object)
    {
        return {};
    }
    const auto content = _getValue(message.GetObject(), L"content");
    if (!content)
    {
        return {};
    }
    if (content.ValueType() == JsonValueType::String)
    {
        return content.GetString();
    }
    if (content.ValueType() == JsonValueType::Array)
    {
        for (const auto& block : content.GetArray())
        {
            if (block.ValueType() == JsonValueType::Object)
            {
                const auto blockObject = block.GetObject();
                if (_getString(blockObject, L"type") == L"text")
                {
                    return _getString(blockObject, L"text");
                }
            }
        }
    }
    return {};
}

static void _parseLine(const std::string_view line, const bool isHead, TitleCandidates& candidates)
{
    const auto contains = [&](const std::string_view needle) {
        return line.find(needle) != std::string_view::npos;
    };

    // Most lines are of no interest. This saves us from having to parse them.
    const auto wantsPrompt = isHead && candidates.firstPrompt.empty();
    if (!contains("\"custom-title\"") && !contains("\"ai-title\"") && !contains("\"last-prompt\"") && !(wantsPrompt && contains("\"user\"")))
    {
        return;
    }

    // The first and last line may be incomplete. They'll fail to parse.
    JsonObject object{ nullptr };
    if (!JsonObject::TryParse(winrt::to_hstring(line), object) || !object)
    {
        return;
    }

    const auto type = _getString(object, L"type");
    if (type == L"custom-title")
    {
        // This can be empty, if the user removed the title.
        candidates.custom = ClaudeSessions::ToLabel(_getString(object, L"customTitle"));
    }
    else if (type == L"ai-title")
    {
        candidates.generated = ClaudeSessions::ToLabel(_getString(object, L"aiTitle"));
    }
    else if (type == L"last-prompt")
    {
        candidates.lastPrompt = ClaudeSessions::ToLabel(_getString(object, L"lastPrompt"));
    }
    else if (type == L"user" && wantsPrompt && !_getBool(object, L"isMeta") && !_getBool(object, L"isSidechain"))
    {
        // Slash commands and the like are wrapped in tags. They don't make for a good title.
        auto prompt = ClaudeSessions::ToLabel(_getPrompt(object));
        if (!prompt.starts_with(L'<'))
        {
            candidates.firstPrompt = std::move(prompt);
        }
    }
}

static void _parseLines(std::string_view text, const bool isHead, TitleCandidates& candidates)
{
    while (!text.empty())
    {
        const auto end = text.find('\n');
        const auto line = text.substr(0, end);
        text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);

        // One weird line shouldn't prevent us from finding the title in another one.
        try
        {
            _parseLine(line, isHead, candidates);
        }
        catch (...)
        {
        }
    }
}

static std::wstring _readTitle(const std::filesystem::path& path)
{
    const wil::unique_hfile file{ CreateFileW(path.c_str(),
                                              GENERIC_READ,
                                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                              nullptr,
                                              OPEN_EXISTING,
                                              FILE_ATTRIBUTE_NORMAL,
                                              nullptr) };
    LARGE_INTEGER fileSize{};
    if (!file || !GetFileSizeEx(file.get(), &fileSize) || fileSize.QuadPart <= 0)
    {
        return {};
    }

    const auto size = static_cast<uint64_t>(fileSize.QuadPart);
    const auto headSize = static_cast<DWORD>(std::min<uint64_t>(size, MaxHeadSize));
    const auto tailSize = static_cast<DWORD>(std::min<uint64_t>(size - headSize, MaxTailSize));

    TitleCandidates candidates;
    if (size == uint64_t{ headSize } + tailSize)
    {
        // The two parts are adjacent. Don't split the line in the middle.
        _parseLines(_readAt(file.get(), 0, headSize + tailSize), true, candidates);
    }
    else
    {
        _parseLines(_readAt(file.get(), 0, headSize), true, candidates);
        _parseLines(_readAt(file.get(), size - tailSize, tailSize), false, candidates);
    }

    for (auto* title : { &candidates.custom, &candidates.generated, &candidates.firstPrompt, &candidates.lastPrompt })
    {
        if (!title->empty())
        {
            return std::move(*title);
        }
    }
    return {};
}

static std::vector<ClaudeSessions::Session> _findSessions(const std::filesystem::path& folder, const std::stop_token& cancel)
{
    static constexpr std::wstring_view extension{ L".jsonl" };

    std::vector<ClaudeSessions::Session> sessions;
    WIN32_FIND_DATAW data{};
    const wil::unique_hfind find{ FindFirstFileExW((folder / L"*.jsonl").c_str(), FindExInfoBasic, &data, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH) };
    if (!find)
    {
        return sessions;
    }

    do
    {
        const std::wstring_view name{ &data.cFileName[0] };
        const auto isDirectory = WI_IsFlagSet(data.dwFileAttributes, FILE_ATTRIBUTE_DIRECTORY);
        const auto isEmpty = data.nFileSizeHigh == 0 && data.nFileSizeLow == 0;
        if (!isDirectory && !isEmpty && name.ends_with(extension))
        {
            const auto id = name.substr(0, name.size() - extension.size());
            if (ClaudeSessions::IsPlainGuid(id))
            {
                sessions.push_back({ .id = std::wstring{ id }, .lastWriteTime = data.ftLastWriteTime });
            }
        }
    } while (!cancel.stop_requested() && FindNextFileW(find.get(), &data));

    const auto count = std::min(sessions.size(), MaxSessions);
    std::partial_sort(sessions.begin(), sessions.begin() + count, sessions.end(), [](const auto& a, const auto& b) {
        return CompareFileTime(&a.lastWriteTime, &b.lastWriteTime) > 0;
    });
    sessions.resize(count);
    return sessions;
}

bool ClaudeSessions::Exists(const std::wstring_view workingDirectory, const std::wstring_view id) noexcept
{
    try
    {
        const auto folder = _projectFolder(workingDirectory);
        if (!folder.empty() && IsPlainGuid(id))
        {
            WIN32_FILE_ATTRIBUTE_DATA data{};
            return GetFileAttributesExW((folder / (std::wstring{ id } + L".jsonl")).c_str(), GetFileExInfoStandard, &data) &&
                   WI_IsFlagClear(data.dwFileAttributes, FILE_ATTRIBUTE_DIRECTORY) &&
                   (data.nFileSizeLow || data.nFileSizeHigh);
        }
    }
    catch (...)
    {
    }
    return false;
}

std::wstring ClaudeSessions::LoadTitle(const std::wstring_view workingDirectory, const std::wstring_view id) noexcept
{
    try
    {
        const auto folder = _projectFolder(workingDirectory);
        if (!folder.empty() && IsPlainGuid(id))
        {
            return _readTitle(folder / (std::wstring{ id } + L".jsonl"));
        }
    }
    catch (...)
    {
    }
    return {};
}

std::vector<ClaudeSessions::Session> ClaudeSessions::Load(const std::wstring& workingDirectory, const std::stop_token& cancel) noexcept
{
    std::vector<Session> sessions;
    try
    {
        const auto folder = _projectFolder(workingDirectory);
        if (folder.empty())
        {
            return sessions;
        }

        sessions = _findSessions(folder, cancel);
        for (auto& session : sessions)
        {
            if (cancel.stop_requested())
            {
                break;
            }
            try
            {
                session.title = _readTitle(folder / (session.id + L".jsonl"));
            }
            catch (...)
            {
                // The session is still useful without its title.
            }
        }
    }
    catch (...)
    {
    }
    return sessions;
}
