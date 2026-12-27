// Copyright (c) Microsoft Corporation.
// Licensed under the MIT license.

// Finds out whether there's a Claude Code running in a terminal, and which session it has open. Claude Code
// keeps a small file for each of its running processes. Like the ones in ClaudeSessions.h, these are internal to
// Claude Code and may change at any time. Without them we still know that it's running, but nothing else.

#pragma once

namespace ClaudeProcess
{
    struct Info
    {
        bool isRunning = false;
        bool isRemote = false; // It's connected to Remote Control, or it's the server that is started by "claude rc".
        bool isRoot = false; // It's the given process itself, and not something that was started in there.
        bool isResumable = false; // The session can be continued with "claude --resume", after this process is gone.
        std::wstring sessionId; // A plain GUID or empty.
        std::wstring workingDirectory;
    };

    // Returns the command line for a new terminal that continues the given session, if the current one runs the command line
    // that was given. isRoot is the one in Info. Returns an empty string if the session has to be resumed from within the shell,
    // and nullopt if the command line starts Claude Code in a way that we can't change. The session ID must be a plain GUID.
    std::optional<std::wstring> ResumeCommandline(std::wstring_view commandline, std::wstring_view sessionId, bool isRoot);

    // Returns true if this is how "claude rc" is called.
    bool IsRemoteControlCommandline(const wchar_t* commandline);

    // Looks for Claude Code in each of the given processes and their descendants. The result has as many items as there
    // are processes. This reads files. Don't call it on the UI thread. It never throws.
    std::vector<Info> Find(const std::vector<DWORD>& processIds) noexcept;
}
