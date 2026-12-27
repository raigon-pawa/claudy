// Copyright (c) Microsoft Corporation.
// Licensed under the MIT license.

#include "precomp.h"

#include "../TerminalApp/ClaudeProcess.h"

using namespace WEX::Logging;
using namespace WEX::TestExecution;
using namespace WEX::Common;

namespace TerminalAppUnitTests
{
    class ClaudeProcessTests
    {
        BEGIN_TEST_CLASS(ClaudeProcessTests)
        END_TEST_CLASS()

        TEST_METHOD(ResumeCommandline);
    };

    void ClaudeProcessTests::ResumeCommandline()
    {
        static constexpr std::wstring_view id{ L"01234567-89ab-cdef-0123-456789abcdef" };

        const auto verify = [](const std::wstring_view commandline, const bool isRoot, const std::wstring_view expected) {
            const auto actual = ClaudeProcess::ResumeCommandline(commandline, id, isRoot);
            VERIFY_IS_TRUE(actual.has_value());
            VERIFY_ARE_EQUAL(std::wstring{ expected }, *actual);
        };

        Log::Comment(L"Claude Code itself. A prompt must not be sent again.");
        verify(L"claude", true, L"\"claude\" --resume 01234567-89ab-cdef-0123-456789abcdef");
        verify(LR"("C:\Some folder\claude.exe" "Fix it")", true, LR"("C:\Some folder\claude.exe" --resume 01234567-89ab-cdef-0123-456789abcdef)");
        verify(L"node.exe cli.js", true, L"\"claude.exe\" --resume 01234567-89ab-cdef-0123-456789abcdef");
        verify(L"", true, L"\"claude.exe\" --resume 01234567-89ab-cdef-0123-456789abcdef");

        Log::Comment(L"A shell that starts it");
        verify(L"cmd.exe /k claude", false, L"cmd.exe /k claude --resume 01234567-89ab-cdef-0123-456789abcdef");
        verify(L"cmd.exe /k claude --resume fedcba98-7654-3210-fedc-ba9876543210", false, L"cmd.exe /k claude --resume 01234567-89ab-cdef-0123-456789abcdef");
        VERIFY_IS_FALSE(ClaudeProcess::ResumeCommandline(L"cmd.exe /k claude --model opus", id, false).has_value());
        VERIFY_IS_FALSE(ClaudeProcess::ResumeCommandline(L"pwsh.exe -NoExit -Command \"claude --model opus\"", id, false).has_value());
        VERIFY_IS_FALSE(ClaudeProcess::ResumeCommandline(L"pwsh.exe -NoExit -Command \"claude\"", id, false).has_value());

        Log::Comment(L"A shell in which somebody has typed it");
        verify(L"", false, L"");
        verify(L"cmd.exe", false, L"");
        verify(LR"(pwsh.exe -NoExit -File "C:\claude\Claudy\shell\profile.ps1")", false, L"");
    }
}
