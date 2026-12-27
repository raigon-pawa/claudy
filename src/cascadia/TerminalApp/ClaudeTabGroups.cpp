// Copyright (c) Microsoft Corporation.
// Licensed under the MIT license.

#include "pch.h"
#include "TerminalPage.h"

#include "../../types/inc/utils.hpp"
#include "ClaudeProcess.h"
#include "ClaudeSessions.h"
#include "TerminalPaneContent.h"

using namespace winrt::Microsoft::Terminal::Settings::Model;
using namespace winrt::Windows::UI::Xaml;

namespace winrt
{
    using IInspectable = Windows::Foundation::IInspectable;
    namespace WUX = Windows::UI::Xaml;
}

// This file contains the parts of TerminalPage that save the tabs of a window and open them again, a bit like the closed
// windows and the tab groups of a browser. ApplicationState has the list of groups, which includes those that are open.
//
// A group is saved when its window is closed. Those without a name are also saved every now and then, so that they survive a
// crash. We don't do the same to the ones with a name: They'd lose their tabs if these are closed one by one.
namespace winrt::TerminalApp::implementation
{
    static uint64_t _secondsSince1970() noexcept
    {
        return gsl::narrow_cast<uint64_t>(std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count());
    }

    // Returns the group with the given ID, or null.
    static WindowLayout _findTabGroup(const winrt::hstring& id)
    {
        if (const auto groups = ApplicationState::SharedInstance().SavedTabGroups(); groups && !id.empty())
        {
            for (const auto& group : groups)
            {
                if (group.Id() == id)
                {
                    return group;
                }
            }
        }
        return nullptr;
    }

    // Method Description:
    // - Must be called once, when the UI is ready.
    void TerminalPage::_initializeTabGroups()
    {
        _tabGroupTimer.Interval(std::chrono::minutes{ 1 });
        _tabGroupTimer.Tick([weakThis{ get_weak() }](auto&&, auto&&) {
            if (const auto page{ weakThis.get() }; page && page->_tabGroupName.empty() && !page->_tabGroupClosed)
            {
                page->_saveTabGroup(false);
            }
        });
        _tabGroupTimer.Start();
    }

    // Method Description:
    // - Must be called if this window is opened with the tabs of a group.
    void TerminalPage::SetTabGroup(const winrt::hstring& id, const winrt::hstring& name)
    {
        _tabGroupId = id;
        _tabGroupName = name;
    }

    // Method Description:
    // - Must be called if the app is about to exit while this window is still open.
    void TerminalPage::SaveTabGroupOnExit()
    {
        if (!_tabGroupClosed)
        {
            _saveTabGroup(true);
        }
    }

    std::vector<winrt::com_ptr<TerminalPaneContent>> TerminalPage::_terminalContents() const
    {
        std::vector<winrt::com_ptr<TerminalPaneContent>> contents;
        for (const auto& pane : Panes())
        {
            if (const auto content = pane.try_as<TerminalApp::TerminalPaneContent>())
            {
                contents.emplace_back(winrt::get_self<TerminalPaneContent>(content)->get_strong());
            }
        }
        return contents;
    }

    // Method Description:
    // - Finds out which Claude Code sessions are open right now. _updateClaudeProcesses does the same in the background,
    //   but what it knows may be a few seconds old. This takes a moment, so it's only for when there's no later.
    void TerminalPage::_refreshClaudeSessions()
    {
        std::vector<winrt::com_ptr<TerminalPaneContent>> contents;
        std::vector<DWORD> processIds;
        for (auto& content : _terminalContents())
        {
            const auto conpty = content->GetTermControl().Connection().try_as<winrt::Microsoft::Terminal::TerminalConnection::ConptyConnection>();
            if (const auto process = conpty ? reinterpret_cast<HANDLE>(conpty.RootProcessHandle()) : nullptr)
            {
                contents.emplace_back(std::move(content));
                processIds.emplace_back(GetProcessId(process));
            }
        }

        const auto processes = ClaudeProcess::Find(processIds);
        for (size_t i = 0; i < processes.size(); ++i)
        {
            contents[i]->SetClaudeProcess(processes[i]);
        }
    }

    // Method Description:
    // - Describes the tabs of this window by means of their titles. Those with a Claude Code come first.
    winrt::hstring TerminalPage::_tabGroupTitle() const
    {
        static constexpr size_t maxTitles = 3;
        static constexpr size_t maxTitleLength = 40;

        std::vector<std::wstring> titles;
        for (const auto hasClaude : { true, false })
        {
            for (const auto& tab : _tabs)
            {
                if (tab.HasClaudeCode() == hasClaude)
                {
                    if (auto title = ClaudeSessions::ToLabel(tab.Title(), maxTitleLength); !title.empty() && std::ranges::find(titles, title) == titles.end())
                    {
                        titles.emplace_back(std::move(title));
                    }
                }
            }
        }

        std::wstring result;
        for (size_t i = 0; i < std::min(titles.size(), maxTitles); ++i)
        {
            result.append(i ? L", " : L"").append(titles[i]);
        }
        return winrt::hstring{ result };
    }

    // Method Description:
    // - Saves the tabs of this window, unless there's no point in it: Nobody wants to have a list of empty shells.
    // Arguments:
    // - isClosing: true if the window is about to be closed.
    void TerminalPage::_saveTabGroup(const bool isClosing)
    {
        if (_startupState != StartupState::Initialized || _tabs.Size() == 0)
        {
            return;
        }

        const auto hasName = !_tabGroupName.empty();
        if (!hasName && (_WindowProperties.IsQuakeWindow() || !_settings.GlobalSettings().RememberClosedTabs()))
        {
            return;
        }

        if (isClosing)
        {
            _tabGroupClosed = true;
            _refreshClaudeSessions();
        }

        const auto contents = _terminalContents();
        if (!hasName && contents.size() < 2 && std::ranges::none_of(contents, [](const auto& content) { return content->HasResumableClaude(); }))
        {
            _forgetTabGroup();
            return;
        }

        if (_tabGroupId.empty())
        {
            _tabGroupId = winrt::hstring{ ::Microsoft::Console::Utils::GuidToString(::Microsoft::Console::Utils::CreateGuid()) };
        }

        const auto group = _createWindowLayout(BuildStartupKind::SavedTabs);
        if (!group)
        {
            return;
        }
        group.Title(_tabGroupTitle());

        // Don't write to the disk every minute if nothing changes.
        const auto json = WindowLayout::ToJson(group);
        if (!isClosing && json == _lastSavedTabGroup)
        {
            return;
        }
        _lastSavedTabGroup = json;

        group.SavedAt(_secondsSince1970());
        ApplicationState::SharedInstance().SaveTabGroup(group);
        _tabGroupsChanged();
    }

    // Method Description:
    // - Removes what was saved of this window, unless the user gave it a name.
    void TerminalPage::_forgetTabGroup()
    {
        if (_tabGroupName.empty() && !_tabGroupId.empty())
        {
            ApplicationState::SharedInstance().RemoveTabGroup(_tabGroupId);
            _tabGroupId = {};
            _lastSavedTabGroup = {};
            _tabGroupsChanged();
        }
    }

    // Must be called if there's a change to the list of groups, or to which of them are open.
    void TerminalPage::_tabGroupsChanged()
    {
        for (const auto& weakPage : _allPages())
        {
            if (const auto page{ weakPage.get() })
            {
                page->_queueClaudeUiUpdate();
            }
        }
    }

    // Method Description:
    // - Returns the page of the window that currently has the tabs of the given group, or null.
    winrt::com_ptr<TerminalPage> TerminalPage::_findTabGroupWindow(const winrt::hstring& id)
    {
        for (const auto& weakPage : _allPages())
        {
            if (auto page{ weakPage.get() }; page && !page->_tabGroupClosed && !id.empty() && page->_tabGroupId == id)
            {
                return page;
            }
        }
        return nullptr;
    }

    // Method Description:
    // - Returns true if there's nothing in this window but a shell that was never used.
    bool TerminalPage::_isUntouchedWindow() const
    {
        if (_tabs.Size() != 1 || !_tabGroupName.empty() || _WindowProperties.IsQuakeWindow() || Panes().size() != 1)
        {
            return false;
        }
        const auto contents = _terminalContents();
        return contents.size() == 1 && contents.front()->IsUntouched();
    }

    // Method Description:
    // - Opens the given group in a new window, or goes to its window if it's already open.
    void TerminalPage::_openTabGroup(const winrt::hstring id)
    {
        if (const auto page = _findTabGroupWindow(id))
        {
            page->SummonWindowRequested.raise(*page, nullptr);
            return;
        }

        const auto group = _findTabGroup(id);
        if (!group || !group.TabLayout() || group.TabLayout().Size() == 0)
        {
            return;
        }

        winrt::TerminalApp::WindowRequestedArgs request{ 0, winrt::TerminalApp::CommandlineArgs{} };
        request.StartupLayout(group);
        RequestNewWindow.raise(*this, request);
        _tabGroupsChanged();

        // You had to open a window to get here. Just like in a browser, there's no need to keep it if that was all it was good for.
        if (_isUntouchedWindow() && _findTabGroupWindow(id))
        {
            _tabGroupClosed = true;
            CloseWindowRequested.raise(*this, nullptr);
        }
    }

    // Method Description:
    // - Opens the group whose window was the last one to be closed.
    // Return Value:
    // - false if there's none.
    bool TerminalPage::_reopenTabGroup()
    {
        if (const auto groups = ApplicationState::SharedInstance().SavedTabGroups())
        {
            for (const auto& group : groups)
            {
                if (!_findTabGroupWindow(group.Id()))
                {
                    _openTabGroup(group.Id());
                    return true;
                }
            }
        }
        return false;
    }

    void TerminalPage::_deleteTabGroup(const winrt::hstring& id)
    {
        ApplicationState::SharedInstance().RemoveTabGroup(id);
        if (const auto page = _findTabGroupWindow(id))
        {
            // Its tabs stay open, but from now on it's a window like any other.
            page->SetTabGroup({}, {});
            page->_lastSavedTabGroup = {};
        }
        _tabGroupsChanged();
    }

    // Method Description:
    // - Asks for a name and then saves the tabs of this window, or renames another group.
    // Arguments:
    // - id: the group to rename. Empty for the tabs of this window.
    safe_void_coroutine TerminalPage::_showTabGroupDialog(const winrt::hstring id)
    {
        const auto existing = _findTabGroup(id);
        if (!id.empty() && !existing)
        {
            co_return;
        }

        const auto weakThis = get_weak();
        const auto dialog = FindName(L"TabGroupDialog").try_as<WUX::Controls::ContentDialog>();
        if (!dialog)
        {
            co_return;
        }

        dialog.Title(winrt::box_value(existing ? RS_(L"TabGroupDialog_RenameTitle") : RS_(L"TabGroupDialog_SaveTitle")));
        TabGroupDescription().Visibility(existing ? Visibility::Collapsed : Visibility::Visible);
        const auto name = existing ? existing.Name() : _tabGroupName;
        TabGroupName().Text(!name.empty() ? name : (existing ? existing.Title() : _tabGroupTitle()));
        TabGroupName().SelectAll();

        const auto result = co_await _ShowDialogHelper(L"TabGroupDialog");

        const auto page{ weakThis.get() };
        if (!page || result != WUX::Controls::ContentDialogResult::Primary)
        {
            co_return;
        }

        const winrt::hstring newName{ ClaudeSessions::ToLabel(page->TabGroupName().Text()) };
        if (newName.empty())
        {
            co_return;
        }

        if (id.empty())
        {
            page->_tabGroupName = newName;
            page->_refreshClaudeSessions();
            page->_lastSavedTabGroup = {};
            page->_saveTabGroup(false);
        }
        else if (const auto group = _findTabGroup(id)) // It may be gone by now.
        {
            group.Name(newName);
            ApplicationState::SharedInstance().SaveTabGroup(group);
            if (const auto window = _findTabGroupWindow(id))
            {
                window->_tabGroupName = newName;
            }
        }
        _tabGroupsChanged();
    }

    void TerminalPage::_updateSidebarTabGroups()
    {
        std::vector<WindowLayout> shown;
        std::vector<winrt::hstring> open;
        if (const auto groups = ApplicationState::SharedInstance().SavedTabGroups())
        {
            for (const auto& group : groups)
            {
                const auto isOpen = _findTabGroupWindow(group.Id()) != nullptr;
                // The user didn't save this one, so there's no reason to show it before its window is closed.
                if (isOpen && group.Name().empty())
                {
                    continue;
                }
                shown.emplace_back(group);
                if (isOpen)
                {
                    open.emplace_back(group.Id());
                }
            }
        }
        _claudeSidebar.UpdateTabGroups(winrt::single_threaded_vector(std::move(shown)).GetView(), winrt::single_threaded_vector(std::move(open)).GetView());
    }

    static WUX::Controls::FontIcon _tabGroupIcon(const wchar_t* glyph)
    {
        WUX::Controls::FontIcon icon;
        icon.Glyph(glyph);
        icon.FontFamily(Media::FontFamily{ L"Segoe Fluent Icons, Segoe MDL2 Assets" });
        return icon;
    }

    WUX::Controls::MenuFlyoutSubItem TerminalPage::_createTabGroupsMenu()
    {
        WUX::Controls::MenuFlyoutSubItem menu;
        menu.Text(RS_(L"TabGroupsMenuItem"));
        menu.Icon(_tabGroupIcon(L"\xE81C")); // History
        _fillTabGroupsMenu(menu);
        return menu;
    }

    // Method Description:
    // - Updates the menu. This has to be done each time before it's shown.
    void TerminalPage::_fillTabGroupsMenu(const WUX::Controls::MenuFlyoutSubItem& menu)
    {
        const auto weakThis = get_weak();
        const auto items = menu.Items();
        items.Clear();

        WUX::Controls::MenuFlyoutItem saveItem;
        saveItem.Text(RS_(L"TabGroupsMenu_Save"));
        saveItem.Icon(_tabGroupIcon(L"\xE74E")); // Save
        saveItem.Click([weakThis](auto&&, auto&&) {
            if (const auto page{ weakThis.get() })
            {
                page->_showTabGroupDialog(winrt::hstring{});
            }
        });
        items.Append(saveItem);
        items.Append(WUX::Controls::MenuFlyoutSeparator{});

        const auto groups = ApplicationState::SharedInstance().SavedTabGroups();
        auto isFirst = true;
        if (groups)
        {
            for (const auto& group : groups)
            {
                const auto hasName = !group.Name().empty();
                const auto isOpen = _findTabGroupWindow(group.Id()) != nullptr;
                if (isOpen && !hasName)
                {
                    continue;
                }

                static constexpr size_t maxLength = 60;
                WUX::Controls::MenuFlyoutItem item;
                item.Text(winrt::hstring{ ClaudeSessions::ToLabel(hasName ? group.Name() : group.Title(), maxLength) });
                item.Icon(_tabGroupIcon(hasName ? L"\xE734" : L"\xE81C")); // FavoriteStar or History
                item.Click([weakThis, id = group.Id()](auto&&, auto&&) {
                    if (const auto page{ weakThis.get() })
                    {
                        page->_openTabGroup(id);
                    }
                });
                if (hasName)
                {
                    WUX::Controls::ToolTipService::SetToolTip(item, winrt::box_value(group.Title()));
                }
                if (!isOpen && std::exchange(isFirst, false))
                {
                    // This is what the shortcut opens.
                    if (const auto keyChord = _settings.ActionMap().GetKeyBindingForAction(L"Claudy.ReopenTabGroup"))
                    {
                        _SetAcceleratorForMenuItem(item, keyChord);
                    }
                }
                items.Append(item);
            }
        }

        if (items.Size() == 2)
        {
            WUX::Controls::MenuFlyoutItem emptyItem;
            emptyItem.Text(RS_(L"TabGroupsMenu_Empty"));
            emptyItem.IsEnabled(false);
            items.Append(emptyItem);
        }
    }

    void TerminalPage::_HandleSaveTabGroup(const IInspectable& /*sender*/,
                                           const ActionEventArgs& args)
    {
        _showTabGroupDialog(winrt::hstring{});
        args.Handled(true);
    }

    void TerminalPage::_HandleReopenTabGroup(const IInspectable& /*sender*/,
                                             const ActionEventArgs& args)
    {
        args.Handled(_reopenTabGroup());
    }
}
