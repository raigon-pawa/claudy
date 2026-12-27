// Copyright (c) Microsoft Corporation.
// Licensed under the MIT license.

#include "pch.h"
#include "ClaudeSidebar.h"
#include "ClaudeSidebar.g.cpp"
#include "ClaudeSidebarTab.g.cpp"
#include "ClaudeSidebarSession.g.cpp"
#include "ClaudeSidebarTabGroup.g.cpp"

#include <array>

using namespace winrt::Microsoft::Terminal::Control;
using namespace winrt::Microsoft::Terminal::Settings::Model;
using namespace winrt::Windows::Foundation::Collections;
using namespace winrt::Windows::UI::Xaml;

namespace winrt
{
    using IInspectable = Windows::Foundation::IInspectable;
}

namespace
{
    struct LocalTime
    {
        std::wstring date;
        std::wstring time;
        bool isToday = false;
    };
}

// Uses the formats that the user chose in the Windows settings. The strings are empty if this fails.
static LocalTime _toLocalTime(const FILETIME& fileTime)
{
    LocalTime result;
    SYSTEMTIME utc{};
    SYSTEMTIME local{};
    if (!FileTimeToSystemTime(&fileTime, &utc) || !SystemTimeToTzSpecificLocalTimeEx(nullptr, &utc, &local))
    {
        return result;
    }

    std::array<wchar_t, 128> buffer{};
    if (GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &local, nullptr, buffer.data(), gsl::narrow_cast<int>(buffer.size())))
    {
        result.time = buffer.data();
    }
    if (GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_SHORTDATE, &local, nullptr, buffer.data(), gsl::narrow_cast<int>(buffer.size()), nullptr))
    {
        result.date = buffer.data();
    }

    SYSTEMTIME now{};
    GetLocalTime(&now);
    result.isToday = now.wYear == local.wYear && now.wMonth == local.wMonth && now.wDay == local.wDay;
    return result;
}

static winrt::hstring _toLabel(const std::wstring_view text)
{
    return winrt::hstring{ ClaudeSessions::ToLabel(text) };
}

static constexpr size_t MaxToolTipLength = 512;

namespace winrt::TerminalApp::implementation
{
#pragma region ClaudeSidebarTab

    ClaudeSidebarTab::ClaudeSidebarTab(const winrt::TerminalApp::Tab& tab) :
        _tab{ tab }
    {
        _tabChangedRevoker = tab.PropertyChanged(winrt::auto_revoke, [weakThis = get_weak()](auto&&, const Data::PropertyChangedEventArgs& args) {
            const auto strongThis = weakThis.get();
            if (strongThis && args.PropertyName() == L"Title")
            {
                strongThis->_raisePropertiesChanged({ L"Title", L"AccessibleName" });
            }
        });
    }

    // Returns true if the state changed.
    bool ClaudeSidebarTab::Update(const ProgramStatusInfo& status, const bool isActive)
    {
        const auto message = _toLabel(status.Message);
        const auto stateChanged = _state != status.State;
        if (stateChanged || _message != message || _isActive != isActive)
        {
            _state = status.State;
            _message = message;
            _isActive = isActive;
            _raisePropertiesChanged({ L"Status", L"AccessibleName", L"IsActive", L"IsBlocked", L"IsError", L"IsWorking", L"IsDone", L"IsIdle" });
        }
        return stateChanged;
    }

    winrt::hstring ClaudeSidebarTab::Title() const
    {
        const auto tab = _tab.get();
        return tab ? _toLabel(tab.Title()) : winrt::hstring{};
    }

    winrt::hstring ClaudeSidebarTab::Status() const
    {
        winrt::hstring state;
        switch (_state)
        {
        case ProgramState::Blocked:
            state = RS_(L"ClaudeStatus_Blocked");
            break;
        case ProgramState::Error:
            state = RS_(L"ClaudeStatus_Error");
            break;
        case ProgramState::Working:
            state = RS_(L"ClaudeStatus_Working");
            break;
        case ProgramState::Done:
            state = RS_(L"ClaudeStatus_Done");
            break;
        case ProgramState::Idle:
            state = RS_(L"ClaudeStatus_Idle");
            break;
        default:
            state = RS_(L"ClaudeSidebar_NoStatus");
            break;
        }
        return _message.empty() ? state : winrt::hstring{ RS_fmt(L"ClaudeStatus_WithMessage", state, _message) };
    }

    winrt::hstring ClaudeSidebarTab::AccessibleName() const
    {
        return winrt::hstring{ _isActive ? RS_fmt(L"ClaudeSidebar_ActiveTabName", Title(), Status()) :
                                           RS_fmt(L"ClaudeSidebar_TabName", Title(), Status()) };
    }

    void ClaudeSidebarTab::_raisePropertiesChanged(const std::initializer_list<std::wstring_view> names)
    {
        for (const auto& name : names)
        {
            PropertyChanged.raise(*this, Data::PropertyChangedEventArgs{ name });
        }
    }

#pragma endregion

    ClaudeSidebarSession::ClaudeSidebarSession(const ClaudeSessions::Session& session)
    {
        const auto when = _toLocalTime(session.lastWriteTime);

        Id(winrt::hstring{ session.id });
        Title(session.title.empty() ? RS_(L"ClaudeSidebar_UntitledSession") : winrt::hstring{ session.title });
        Time(winrt::hstring{ when.isToday ? when.time : when.date });
        AccessibleName(winrt::hstring{ RS_fmt(L"ClaudeSidebar_SessionName", Title(), when.date, when.time) });
    }

    ClaudeSidebarTabGroup::ClaudeSidebarTabGroup(const WindowLayout& group, const bool isOpen)
    {
        uint32_t tabs = 0;
        for (const auto& action : group.TabLayout())
        {
            tabs += action.Action() == ShortcutAction::NewTab || action.Action() == ShortcutAction::OpenSettings;
        }

        // FILETIME counts from 1601, in units of 100 nanoseconds.
        const auto time = (group.SavedAt() + 11644473600) * 10000000;
        const auto when = _toLocalTime({ static_cast<DWORD>(time), static_cast<DWORD>(time >> 32) });
        const auto count = tabs == 1 ? std::wstring{ RS_(L"ClaudeSidebar_OneTab") } : RS_fmt(L"ClaudeSidebar_TabCount", tabs);
        const auto name = _toLabel(group.Name());
        const auto title = _toLabel(group.Title());

        Id(group.Id());
        HasName(!name.empty());
        Title(!name.empty() ? name : title);
        Details(winrt::hstring{ RS_fmt(L"ClaudeSidebar_TabGroupDetails", count, isOpen ? RS_(L"ClaudeSidebar_TabGroupIsOpen") : winrt::hstring{ when.isToday ? when.time : when.date }) });
        AccessibleName(winrt::hstring{ RS_fmt(L"ClaudeSidebar_TabName", Title(), Details()) + (name.empty() || title.empty() ? L"" : L"\n" + title) });
    }

    ClaudeSidebar::ClaudeSidebar() :
        _tabs{ winrt::single_threaded_observable_vector<winrt::TerminalApp::ClaudeSidebarTab>() },
        _sessions{ winrt::single_threaded_observable_vector<winrt::TerminalApp::ClaudeSidebarSession>() },
        _tabGroups{ winrt::single_threaded_observable_vector<winrt::TerminalApp::ClaudeSidebarTabGroup>() }
    {
        InitializeComponent();

        Automation::AutomationProperties::SetName(*this, RS_(L"ClaudeSidebar_Name"));
        Automation::AutomationProperties::SetLabeledBy(_tabsList(), _tabsHeader());
        Automation::AutomationProperties::SetLabeledBy(_sessionsList(), _sessionsHeader());

        _tabsList().ItemsSource(_tabs);
        _sessionsList().ItemsSource(_sessions);
        Automation::AutomationProperties::SetLabeledBy(_tabGroupsList(), _tabGroupsHeader());
        _tabGroupsList().ItemsSource(_tabGroups);
        _showDirectory();
    }

    // Method Description:
    // - Shows those of the given tabs that have a Claude Code in them. Call this whenever
    //   there's a change to the tabs, their ClaudeStatus or to which of them is active.
    // Arguments:
    // - tabs: all of the window's tabs.
    // - active: the active tab. May be null.
    void ClaudeSidebar::UpdateTabs(const IVectorView<winrt::TerminalApp::Tab>& tabs, const winrt::TerminalApp::Tab& active)
    {
        struct Entry
        {
            winrt::TerminalApp::Tab tab{ nullptr };
            ProgramStatusInfo status{};
        };
        std::vector<Entry> entries;

        if (tabs)
        {
            for (const auto& tab : tabs)
            {
                if (tab)
                {
                    if (auto status = tab.ClaudeStatus(); status.State != ProgramState::None || tab.HasClaudeCode())
                    {
                        entries.push_back({ tab, std::move(status) });
                    }
                }
            }
        }

        // Those that wait for the user come first. Other than that it's the same order as in the tab row.
        std::stable_partition(entries.begin(), entries.end(), [](const auto& entry) {
            return entry.status.State == ProgramState::Blocked;
        });

        // Update the existing list instead of replacing it, because the latter would lose the focus.
        auto changed = false;
        uint32_t index = 0;
        for (const auto& entry : entries)
        {
            const auto size = _tabs.Size();
            auto existing = index;
            while (existing < size && winrt::get_self<ClaudeSidebarTab>(_tabs.GetAt(existing))->Tab() != entry.tab)
            {
                ++existing;
            }

            if (existing == size)
            {
                _tabs.InsertAt(index, winrt::make<ClaudeSidebarTab>(entry.tab));
            }
            else if (existing != index)
            {
                const auto item = _tabs.GetAt(existing);
                _tabs.RemoveAt(existing);
                _tabs.InsertAt(index, item);
            }

            changed |= winrt::get_self<ClaudeSidebarTab>(_tabs.GetAt(index))->Update(entry.status, entry.tab == active);
            ++index;
        }
        while (_tabs.Size() > index)
        {
            _tabs.RemoveAtEnd();
            changed = true;
        }

        _tabsEmpty().Visibility(_tabs.Size() == 0 ? Visibility::Visible : Visibility::Collapsed);
        _tabsList().Visibility(_tabs.Size() == 0 ? Visibility::Collapsed : Visibility::Visible);

        if (changed)
        {
            // There may be a new session, or an existing one got a title.
            _loadSessions();
        }
    }

    // Method Description:
    // - Shows the recent sessions of the given directory. If it's the same as before, they're refreshed.
    // Arguments:
    // - workingDirectory: comes from the shell and is untrusted. May be empty.
    void ClaudeSidebar::UpdateDirectory(const winrt::hstring& workingDirectory)
    {
        if (_directory != workingDirectory)
        {
            _cancelLoading();
            _directory = workingDirectory;
            _sessions.Clear();
            _showDirectory();
        }
        _loadSessions();
    }

    // Method Description:
    // - Shows the given tab groups.
    // Arguments:
    // - openIds: the IDs of those that already have a window.
    void ClaudeSidebar::UpdateTabGroups(const IVectorView<WindowLayout>& groups, const IVectorView<winrt::hstring>& openIds)
    {
        // Same as in UpdateTabs: Leave the items alone that haven't changed.
        uint32_t index = 0;
        for (const auto& group : groups)
        {
            uint32_t unused;
            const auto item = winrt::make<ClaudeSidebarTabGroup>(group, openIds.IndexOf(group.Id(), unused));
            if (index == _tabGroups.Size())
            {
                _tabGroups.Append(item);
            }
            else if (const auto existing = _tabGroups.GetAt(index); existing.Id() != item.Id() || existing.AccessibleName() != item.AccessibleName())
            {
                _tabGroups.SetAt(index, item);
            }
            ++index;
        }
        while (_tabGroups.Size() > index)
        {
            _tabGroups.RemoveAtEnd();
        }

        _tabGroupsEmpty().Visibility(index == 0 ? Visibility::Visible : Visibility::Collapsed);
        _tabGroupsList().Visibility(index == 0 ? Visibility::Collapsed : Visibility::Visible);
    }

    // Method Description:
    // - Moves the keyboard focus into the sidebar. If it isn't shown yet, this happens as soon as it is.
    void ClaudeSidebar::FocusFirst()
    {
        const auto button = _newButton();
        _focusOnceLoaded = !button.IsLoaded();
        if (!_focusOnceLoaded)
        {
            button.Focus(FocusState::Programmatic);
        }
    }

    // Reads the sessions of the current directory in the background and then shows them.
    safe_void_coroutine ClaudeSidebar::_loadSessions()
    {
        if (_directory.empty())
        {
            co_return;
        }
        if (_loading)
        {
            // This limits us to a single load at a time, no matter how often we're called.
            _loadAgain = true;
            co_return;
        }
        _loading = true;
        _loadAgain = false;

        const auto weakThis = get_weak();
        const auto dispatcher = Dispatcher();
        const auto cancel = _loadCancellation.get_token();
        const std::wstring directory{ _directory };

        co_await winrt::resume_background();
        const auto sessions = ClaudeSessions::Load(directory, cancel);
        co_await wil::resume_foreground(dispatcher);

        const auto strongThis = weakThis.get();
        if (!strongThis || cancel.stop_requested())
        {
            // The sidebar was closed, or it shows another directory by now.
            co_return;
        }

        _loading = false;
        _showSessions(sessions);
        if (_loadAgain)
        {
            _loadSessions();
        }
    }

    // Any results that arrive after calling this will be discarded.
    void ClaudeSidebar::_cancelLoading()
    {
        _loadCancellation.request_stop();
        _loadCancellation = std::stop_source{};
        _loading = false;
        _loadAgain = false;
    }

    void ClaudeSidebar::_showDirectory()
    {
        const std::wstring_view directory{ _directory };

        // Get the folder's name. This isn't the job of std::filesystem, because it may be a Linux path.
        const auto end = directory.find_last_not_of(L"\\/");
        const auto trimmed = directory.substr(0, end == std::wstring_view::npos ? 0 : end + 1);
        const auto slash = trimmed.find_last_of(L"\\/");
        const auto name = slash == std::wstring_view::npos ? directory : trimmed.substr(slash + 1);
        const auto label = _toLabel(name);

        _sessionsHeader().Text(label.empty() ? RS_(L"ClaudeSidebar_RecentSessions") :
                                               winrt::hstring{ RS_fmt(L"ClaudeSidebar_RecentSessionsIn", label) });
        Controls::ToolTipService::SetToolTip(_sessionsHeader(), label.empty() ? nullptr : winrt::box_value(winrt::hstring{ ClaudeSessions::ToLabel(directory, MaxToolTipLength) }));

        _sessionsEmpty().Text(RS_(L"ClaudeSidebar_NoDirectory"));
        // Without this the text would flash up on every directory change, until the sessions are loaded.
        _sessionsEmpty().Visibility(_directory.empty() ? Visibility::Visible : Visibility::Collapsed);
        _sessionsList().Visibility(Visibility::Collapsed);
    }

    void ClaudeSidebar::_showSessions(const std::vector<ClaudeSessions::Session>& sessions)
    {
        // Same as in UpdateTabs: Leave the items alone that haven't changed.
        uint32_t index = 0;
        for (const auto& session : sessions)
        {
            const auto item = winrt::make<ClaudeSidebarSession>(session);
            if (index == _sessions.Size())
            {
                _sessions.Append(item);
            }
            else if (const auto existing = _sessions.GetAt(index);
                     existing.Id() != item.Id() || existing.AccessibleName() != item.AccessibleName() || existing.Time() != item.Time())
            {
                _sessions.SetAt(index, item);
            }
            ++index;
        }
        while (_sessions.Size() > index)
        {
            _sessions.RemoveAtEnd();
        }

        _sessionsEmpty().Text(RS_(L"ClaudeSidebar_NoSessions"));
        _sessionsEmpty().Visibility(index == 0 ? Visibility::Visible : Visibility::Collapsed);
        _sessionsList().Visibility(index == 0 ? Visibility::Collapsed : Visibility::Visible);
    }

    void ClaudeSidebar::_loaded(const winrt::IInspectable& /*sender*/, const RoutedEventArgs& /*args*/)
    {
        if (std::exchange(_loadOnceLoaded, false))
        {
            _loadSessions();
        }
        if (std::exchange(_focusOnceLoaded, false))
        {
            _newButton().Focus(FocusState::Programmatic);
        }
    }

    void ClaudeSidebar::_unloaded(const winrt::IInspectable& sender, const RoutedEventArgs& /*args*/)
    {
        // If the sidebar is moved within the window, this may be raised after the Loaded event.
        if (const auto element = sender.try_as<FrameworkElement>(); !element || !element.IsLoaded())
        {
            _cancelLoading();
            _loadOnceLoaded = true;
        }
    }

    void ClaudeSidebar::_closeClick(const winrt::IInspectable& /*sender*/, const RoutedEventArgs& /*args*/)
    {
        _cancelLoading();
        CloseRequested.raise(*this, nullptr);
    }

    void ClaudeSidebar::_newClick(const winrt::IInspectable& /*sender*/, const RoutedEventArgs& /*args*/)
    {
        NewSessionRequested.raise(*this, nullptr);
    }

    void ClaudeSidebar::_continueClick(const winrt::IInspectable& /*sender*/, const RoutedEventArgs& /*args*/)
    {
        ContinueRequested.raise(*this, nullptr);
    }

    void ClaudeSidebar::_resumeClick(const winrt::IInspectable& /*sender*/, const RoutedEventArgs& /*args*/)
    {
        ResumePickerRequested.raise(*this, nullptr);
    }

    // ListView also raises ItemClick if enter or space is pressed on an item.
    void ClaudeSidebar::_tabClick(const winrt::IInspectable& /*sender*/, const Controls::ItemClickEventArgs& args)
    {
        if (const auto item = args.ClickedItem().try_as<winrt::TerminalApp::ClaudeSidebarTab>())
        {
            if (const auto tab = winrt::get_self<ClaudeSidebarTab>(item)->Tab())
            {
                TabRequested.raise(*this, tab);
            }
        }
    }

    void ClaudeSidebar::_sessionClick(const winrt::IInspectable& /*sender*/, const Controls::ItemClickEventArgs& args)
    {
        if (const auto item = args.ClickedItem().try_as<winrt::TerminalApp::ClaudeSidebarSession>())
        {
            ResumeRequested.raise(*this, item.Id());
        }
    }

    void ClaudeSidebar::_tabGroupClick(const winrt::IInspectable& /*sender*/, const Controls::ItemClickEventArgs& args)
    {
        if (const auto item = args.ClickedItem().try_as<winrt::TerminalApp::ClaudeSidebarTabGroup>())
        {
            TabGroupRequested.raise(*this, item.Id());
        }
    }

    void ClaudeSidebar::_saveTabGroupClick(const winrt::IInspectable& /*sender*/, const RoutedEventArgs& /*args*/)
    {
        SaveTabGroupRequested.raise(*this, nullptr);
    }

    // This is raised for a right click, a long press, and the menu key.
    void ClaudeSidebar::_tabGroupContextRequested(const UIElement& /*sender*/, const Input::ContextRequestedEventArgs& args)
    {
        const auto source = args.OriginalSource().try_as<FrameworkElement>();
        if (!source)
        {
            return;
        }

        // With the keyboard it's the item's container, otherwise it's something in there.
        auto item = _tabGroupsList().ItemFromContainer(source).try_as<winrt::TerminalApp::ClaudeSidebarTabGroup>();
        if (!item)
        {
            item = source.DataContext().try_as<winrt::TerminalApp::ClaudeSidebarTabGroup>();
        }
        if (!item)
        {
            return;
        }

        const auto weakThis = get_weak();
        const auto id = item.Id();
        Controls::MenuFlyout menu;
        const auto addItem = [&](const winrt::hstring& text, auto event) {
            Controls::MenuFlyoutItem menuItem;
            menuItem.Text(text);
            menuItem.Click([weakThis, id, event](auto&&, auto&&) {
                if (const auto strongThis = weakThis.get())
                {
                    ((*strongThis).*event).raise(*strongThis, id);
                }
            });
            menu.Items().Append(menuItem);
        };
        addItem(RS_(L"ClaudeSidebar_OpenTabGroup"), &ClaudeSidebar::TabGroupRequested);
        addItem(item.HasName() ? RS_(L"ClaudeSidebar_RenameTabGroup") : RS_(L"ClaudeSidebar_KeepTabGroup"), &ClaudeSidebar::RenameTabGroupRequested);
        addItem(RS_(L"ClaudeSidebar_DeleteTabGroup"), &ClaudeSidebar::DeleteTabGroupRequested);

        if (winrt::Windows::Foundation::Point point; args.TryGetPosition(source, point))
        {
            menu.ShowAt(source, point);
        }
        else
        {
            menu.ShowAt(source);
        }
        args.Handled(true);
    }
}
