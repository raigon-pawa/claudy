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

    // Returns the most recent sessions, newest first. This reads files. Don't call it on the UI thread.
    // It never throws: If something goes wrong, there'll be fewer sessions, or sessions without a title.
    std::vector<Session> Load(const std::wstring& workingDirectory, const std::stop_token& cancel) noexcept;
}
