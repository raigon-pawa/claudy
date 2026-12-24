// Copyright (c) Microsoft Corporation.
// Licensed under the MIT license.

#pragma once

#include "ClaudeSidebar.g.h"
#include "ClaudeSidebarTab.g.h"
#include "ClaudeSidebarSession.g.h"
#include "ClaudeSessions.h"

namespace winrt::TerminalApp::implementation
{
    struct ClaudeSidebarTab : ClaudeSidebarTabT<ClaudeSidebarTab>
    {
        ClaudeSidebarTab(const winrt::TerminalApp::Tab& tab);

        winrt::TerminalApp::Tab Tab() const noexcept { return _tab.get(); }
        bool Update(const winrt::Microsoft::Terminal::Control::ProgramStatusInfo& status, bool isActive);

        winrt::hstring Title() const;
        winrt::hstring Status() const;
        winrt::hstring AccessibleName() const;
        winrt::hstring ToString() const { return AccessibleName(); }

        bool IsActive() const noexcept { return _isActive; }
        bool IsBlocked() const noexcept { return _state == winrt::Microsoft::Terminal::Control::ProgramState::Blocked; }
        bool IsError() const noexcept { return _state == winrt::Microsoft::Terminal::Control::ProgramState::Error; }
        bool IsWorking() const noexcept { return _state == winrt::Microsoft::Terminal::Control::ProgramState::Working; }
        bool IsDone() const noexcept { return _state == winrt::Microsoft::Terminal::Control::ProgramState::Done; }
        bool IsIdle() const noexcept { return _state == winrt::Microsoft::Terminal::Control::ProgramState::Idle || _state == winrt::Microsoft::Terminal::Control::ProgramState::None; }

        til::property_changed_event PropertyChanged;

    private:
        void _raisePropertiesChanged(std::initializer_list<std::wstring_view> names);

        // This is weak so that the sidebar doesn't keep closed tabs alive.
        winrt::weak_ref<winrt::TerminalApp::Tab> _tab;
        winrt::Microsoft::Terminal::Control::ProgramState _state = winrt::Microsoft::Terminal::Control::ProgramState::None;
        winrt::hstring _message;
        bool _isActive = false;

        winrt::Windows::UI::Xaml::Data::INotifyPropertyChanged::PropertyChanged_revoker _tabChangedRevoker;
    };

    struct ClaudeSidebarSession : ClaudeSidebarSessionT<ClaudeSidebarSession>
    {
        ClaudeSidebarSession(const ClaudeSessions::Session& session);

        winrt::hstring ToString() const { return AccessibleName(); }

        til::property<winrt::hstring> Id;
        til::property<winrt::hstring> Title;
        til::property<winrt::hstring> Time;
        til::property<winrt::hstring> AccessibleName;
    };

    struct ClaudeSidebar : ClaudeSidebarT<ClaudeSidebar>
    {
        ClaudeSidebar();

        void UpdateTabs(const winrt::Windows::Foundation::Collections::IVectorView<winrt::TerminalApp::Tab>& tabs, const winrt::TerminalApp::Tab& active);
        void UpdateDirectory(const winrt::hstring& workingDirectory);
        void FocusFirst();

        til::typed_event<winrt::Windows::Foundation::IInspectable, winrt::TerminalApp::Tab> TabRequested;
        til::typed_event<> NewSessionRequested;
        til::typed_event<> ContinueRequested;
        til::typed_event<> ResumePickerRequested;
        til::typed_event<winrt::Windows::Foundation::IInspectable, winrt::hstring> ResumeRequested;
        til::typed_event<> CloseRequested;

    private:
        friend struct ClaudeSidebarT<ClaudeSidebar>; // for Xaml to bind events

        void _loaded(const winrt::Windows::Foundation::IInspectable& sender, const winrt::Windows::UI::Xaml::RoutedEventArgs& args);
        void _unloaded(const winrt::Windows::Foundation::IInspectable& sender, const winrt::Windows::UI::Xaml::RoutedEventArgs& args);
        void _closeClick(const winrt::Windows::Foundation::IInspectable& sender, const winrt::Windows::UI::Xaml::RoutedEventArgs& args);
        void _newClick(const winrt::Windows::Foundation::IInspectable& sender, const winrt::Windows::UI::Xaml::RoutedEventArgs& args);
        void _continueClick(const winrt::Windows::Foundation::IInspectable& sender, const winrt::Windows::UI::Xaml::RoutedEventArgs& args);
        void _resumeClick(const winrt::Windows::Foundation::IInspectable& sender, const winrt::Windows::UI::Xaml::RoutedEventArgs& args);
        void _tabClick(const winrt::Windows::Foundation::IInspectable& sender, const winrt::Windows::UI::Xaml::Controls::ItemClickEventArgs& args);
        void _sessionClick(const winrt::Windows::Foundation::IInspectable& sender, const winrt::Windows::UI::Xaml::Controls::ItemClickEventArgs& args);

        safe_void_coroutine _loadSessions();
        void _cancelLoading();
        void _showDirectory();
        void _showSessions(const std::vector<ClaudeSessions::Session>& sessions);

        winrt::Windows::Foundation::Collections::IObservableVector<winrt::TerminalApp::ClaudeSidebarTab> _tabs{ nullptr };
        winrt::Windows::Foundation::Collections::IObservableVector<winrt::TerminalApp::ClaudeSidebarSession> _sessions{ nullptr };
        winrt::hstring _directory;

        std::stop_source _loadCancellation;
        bool _loading = false;
        bool _loadAgain = false;
        bool _loadOnceLoaded = false;
        bool _focusOnceLoaded = false;
    };
}

namespace winrt::TerminalApp::factory_implementation
{
    BASIC_FACTORY(ClaudeSidebar);
}
