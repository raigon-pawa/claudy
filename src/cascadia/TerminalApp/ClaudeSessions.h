// Copyright (c) Microsoft Corporation.
// Licensed under the MIT license.

// Lists the Claude Code sessions that were started in a given folder. Claude Code stores each of
// them as a JSONL file. The location of these files is documented, but their contents are not:
// They're internal to Claude Code and may change at any time. That's why the title is optional.

#pragma once

#include <stop_token>

namespace ClaudeSessions
{
    struct Session
    {
        std::wstring id; // Always a plain GUID, which makes it safe to use in a commandline.
        std::wstring title; // Empty, if there's none or if the file format isn't what we expect.
        FILETIME lastWriteTime{};
    };

    // Turns untrusted text into a single line of plain text with a limited length.
    std::wstring ToLabel(std::wstring_view text, size_t maxLength = 120);

    // Matches 01234567-89ab-cdef-0123-456789abcdef, without any braces.
    bool IsPlainGuid(std::wstring_view str) noexcept;

    // Claude Code's own folder, usually .claude in the user's profile. Empty if there's none.
    std::filesystem::path ConfigFolder();

    // Returns true if there's something in the given session that can be resumed. A session is only stored once it has a prompt.
    // This looks for a file. It never throws.
    bool Exists(std::wstring_view workingDirectory, std::wstring_view id) noexcept;

    // Returns the title of a single session, or its first prompt if it has none. It's empty if there's neither.
    // This reads a file. Don't call it on the UI thread. It never throws.
    std::wstring LoadTitle(std::wstring_view workingDirectory, std::wstring_view id) noexcept;

    // Returns the most recent sessions, newest first. This reads files. Don't call it on the UI thread.
    // It never throws: If something goes wrong, there'll be fewer sessions, or sessions without a title.
    std::vector<Session> Load(const std::wstring& workingDirectory, const std::stop_token& cancel) noexcept;
}
