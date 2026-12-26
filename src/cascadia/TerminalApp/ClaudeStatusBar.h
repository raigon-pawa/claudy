// Copyright (c) Microsoft Corporation.
// Licensed under the MIT license.

#pragma once

#include "ClaudeStatusBar.g.h"
#include "ClaudeBuddy.h"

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
        void UpdateBuddy(bool visible, winrt::Microsoft::Terminal::Control::ProgramState mood);
        void UpdateColors(const winrt::Windows::UI::Xaml::Media::Brush& background, const winrt::Windows::UI::Xaml::ElementTheme& theme);

        til::typed_event<> NextWorkingRequested;
        til::typed_event<> NextWaitingRequested;

    private:
        friend struct ClaudeStatusBarT<ClaudeStatusBar>; // for Xaml to bind events

        void _workingClick(const winrt::Windows::Foundation::IInspectable& sender, const winrt::Windows::UI::Xaml::RoutedEventArgs& args);
        void _waitingClick(const winrt::Windows::Foundation::IInspectable& sender, const winrt::Windows::UI::Xaml::RoutedEventArgs& args);

        void _buddyClick(const winrt::Windows::Foundation::IInspectable& sender, const winrt::Windows::UI::Xaml::RoutedEventArgs& args);
        void _showBuddy(ClaudeBuddy::Pose pose, bool hop);
        void _animateBuddy();

        void _sizeChanged(const winrt::Windows::Foundation::IInspectable& sender, const winrt::Windows::UI::Xaml::SizeChangedEventArgs& args);
        void _showDirectory();

        winrt::hstring _directory;
        winrt::hstring _branch;
        winrt::Microsoft::Terminal::Control::ProgramStatusInfo _status{};
        uint32_t _working = 0;
        uint32_t _waiting = 0;

        std::vector<winrt::Windows::UI::Xaml::Controls::Canvas> _buddyPoses; // Empty until the goose is first shown.
        winrt::Microsoft::Terminal::Control::ProgramState _buddyMood = winrt::Microsoft::Terminal::Control::ProgramState::None;
        SafeDispatcherTimer _buddyTimer;
        uint32_t _buddyFrame = 0;
        uint32_t _buddyHonks = 0; // How many frames are left of a honk that the user asked for.
    };
}

namespace winrt::TerminalApp::factory_implementation
{
    BASIC_FACTORY(ClaudeStatusBar);
}
