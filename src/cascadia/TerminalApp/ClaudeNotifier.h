/*++
Copyright (c) Microsoft Corporation
Licensed under the MIT license.

Module Name:
- ClaudeNotifier.h

Module Description:
- Shows Windows notifications ("toasts") when Claude Code needs the user's attention.
  Based on DesktopNotification from microsoft/terminal PR #20010.
--*/

#pragma once

namespace winrt::TerminalApp::implementation
{
    class ClaudeNotifier
    {
    public:
        static bool ShowToast(const winrt::hstring& title, const winrt::hstring& body, std::function<void()> onActivated);
    };
}
