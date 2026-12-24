// Copyright (c) Microsoft Corporation.
// Licensed under the MIT license.

#pragma once

#include "ClaudeStatusBar.g.h"

namespace winrt::TerminalApp::implementation
{
    struct ClaudeStatusBar : ClaudeStatusBarT<ClaudeStatusBar>
    {
        ClaudeStatusBar();

        static std::wstring PlainText(std::wstring_view text, size_t maxLength);
        static winrt::hstring Describe(const winrt::Microsoft::Terminal::Control::ProgramStatusInfo& status);

        void UpdateDirectory(const winrt::hstring& directory);
        void UpdateBranch(const winrt::hstring& branch);
        void UpdateStatus(const winrt::Microsoft::Terminal::Control::ProgramStatusInfo& status);
        void UpdateCounts(uint32_t working, uint32_t waiting);
        void UpdateColors(const winrt::Windows::UI::Xaml::Media::Brush& background, const winrt::Windows::UI::Xaml::ElementTheme& theme);

        til::typed_event<> NextWorkingRequested;
        til::typed_event<> NextWaitingRequested;

    private:
        friend struct ClaudeStatusBarT<ClaudeStatusBar>; // for Xaml to bind events

        void _workingClick(const winrt::Windows::Foundation::IInspectable& sender, const winrt::Windows::UI::Xaml::RoutedEventArgs& args);
        void _waitingClick(const winrt::Windows::Foundation::IInspectable& sender, const winrt::Windows::UI::Xaml::RoutedEventArgs& args);

        void _sizeChanged(const winrt::Windows::Foundation::IInspectable& sender, const winrt::Windows::UI::Xaml::SizeChangedEventArgs& args);
        void _showDirectory();

        winrt::hstring _directory;
        winrt::hstring _branch;
        winrt::Microsoft::Terminal::Control::ProgramStatusInfo _status{};
        uint32_t _working = 0;
        uint32_t _waiting = 0;
    };
}

namespace winrt::TerminalApp::factory_implementation
{
    BASIC_FACTORY(ClaudeStatusBar);
}
