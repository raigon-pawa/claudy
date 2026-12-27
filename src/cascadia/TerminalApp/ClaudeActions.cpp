// Copyright (c) Microsoft Corporation.
// Licensed under the MIT license.

#include "pch.h"
#include "TerminalPage.h"

#include "../../types/inc/ColorFix.hpp"
#include "../../types/inc/utils.hpp"
#include "ClaudeNotifier.h"
#include "ClaudeProcess.h"
#include "ClaudeSessions.h"
#include "ClaudeStatusBar.h"
#include "GitBranch.h"
#include "LocalPath.h"
#include "TerminalPaneContent.h"

using namespace winrt::Microsoft::Terminal::Control;
using namespace winrt::Microsoft::Terminal::Settings::Model;
using namespace winrt::Windows::UI::Xaml;

namespace winrt
{
    using IInspectable = Windows::Foundation::IInspectable;
}

// This file contains the handlers for Claudy's own actions, and the parts of
// TerminalPage that connect the status bar, the sidebar and the notifications.
namespace winrt::TerminalApp::implementation
{
    static bool _isClaudePane(const Profile& profile, const TermControl& control)
    {
        if (profile && profile.Source() == ClaudeCodeProfileSource)
        {
            return true;
        }
        // This also finds a claude that was started from a shell, if it reports its status.
        return control && til::starts_with_insensitive_ascii(std::wstring_view{ control.ProgramStatus().App }, L"claude");
    }

    // Like std::filesystem::is_directory, but it gives up after a moment: A network drive that's
    // disconnected can take a very long time to say so, and all of our windows share this thread.
    static bool _isDirectory(const winrt::hstring& path)
    {
        static constexpr DWORD timeout = 1000;

        struct Check
        {
            std::filesystem::path path;
            std::atomic<bool> result{ false };
            wil::unique_event done{ wil::EventOptions::ManualReset };
        };
        const auto check = std::make_shared<Check>();
        check->path = std::wstring_view{ path };

        // The callback has its own reference, because it may finish long after we've given up.
        auto context = std::make_unique<std::shared_ptr<Check>>(check);
        const auto submitted = TrySubmitThreadpoolCallback(
            [](PTP_CALLBACK_INSTANCE instance, void* rawContext) noexcept {
                CallbackMayRunLong(instance);
                const std::unique_ptr<std::shared_ptr<Check>> context{ static_cast<std::shared_ptr<Check>*>(rawContext) };
                auto& check = **context;
                std::error_code ec;
                check.result = std::filesystem::is_directory(check.path, ec);
                check.done.SetEvent();
            },
            context.get(),
            nullptr);
        if (!submitted)
        {
            return false;
        }
        std::ignore = context.release();

        return check->done.wait(timeout) && check->result;
    }

    // Returns the current directory of the given terminal, or an empty string if a new process can't be
    // started in there. The path comes from whatever runs in the terminal and may be a Linux path or a deleted folder.
    // It may also lead to someone else's server. Windows would try to log in to it, so we don't touch those.
    static winrt::hstring _usableWorkingDirectory(const TermControl& control)
    {
        if (control)
        {
            const auto directory = control.WorkingDirectory();
            if ((LocalPath::IsDrivePath(directory) || LocalPath::IsWslPath(directory)) && _isDirectory(directory))
            {
                return directory;
            }
        }
        return {};
    }

    // Returns true for GUIDs like 01234567-89ab-cdef-0123-456789abcdef, and nothing else.
    static constexpr bool _isSessionId(const std::wstring_view id) noexcept
    {
        if (id.size() != 36)
        {
            return false;
        }
        for (size_t i = 0; i < id.size(); ++i)
        {
            const auto ch = id[i];
            const auto isDash = i == 8 || i == 13 || i == 18 || i == 23;
            const auto isHex = (ch >= L'0' && ch <= L'9') || (ch >= L'a' && ch <= L'f') || (ch >= L'A' && ch <= L'F');
            if (isDash ? ch != L'-' : !isHex)
            {
                return false;
            }
        }
        return true;
    }

    // Method Description:
    // - Builds the arguments for a new Claude Code terminal, which starts in the active terminal's directory.
    // Arguments:
    // - extraArguments: is appended to the command line as is. It must not contain any untrusted text.
    NewTerminalArgs TerminalPage::_claudeTerminalArgs(const std::wstring_view extraArguments) const
    {
        NewTerminalArgs newTerminalArgs{};
        newTerminalArgs.StartingDirectory(_usableWorkingDirectory(_GetActiveControl()));

        for (const auto& profile : _settings.AllProfiles())
        {
            if (profile.Source() == ClaudeCodeProfileSource && !profile.Deleted() && !profile.Orphaned())
            {
                newTerminalArgs.Profile(::Microsoft::Console::Utils::GuidToString(profile.Guid()));
                if (!extraArguments.empty())
                {
                    newTerminalArgs.Commandline(extraArguments);
                    newTerminalArgs.AppendCommandLine(true);
                }
                return newTerminalArgs;
            }
        }

        // The profile is missing (or orphaned) if Claude Code wasn't found, and deleted if the user removed it. Try it anyway:
        // In the first case the terminal then says that it couldn't find claude.exe, instead of nothing happening.
        newTerminalArgs.Commandline(extraArguments.empty() ? winrt::hstring{ L"claude.exe" } : L"claude.exe " + winrt::hstring{ extraArguments });
        return newTerminalArgs;
    }

    // Method Description:
    // - Resolves a relative directory (as in "wt -d .") against the directory that the window is currently
    //   using. That one is only set for a moment, but the directory is shown and used for as long as the terminal exists.
    // Return Value:
    // - The absolute path. Linux paths and those that are already absolute are returned as is.
    winrt::hstring TerminalPage::_absoluteDirectory(const winrt::hstring& directory)
    {
        if (directory.empty() || std::filesystem::path{ std::wstring_view{ directory } }.is_absolute())
        {
            return directory;
        }

        auto path = std::filesystem::path{ _evaluatePathForCwd(directory) }.lexically_normal();
        if (!path.is_absolute())
        {
            return directory;
        }
        // Remove the trailing slash, but not the one in "C:\".
        if (!path.has_filename() && path.has_relative_path())
        {
            path = path.parent_path();
        }
        return winrt::hstring{ path.native() };
    }

    // Method Description:
    // - By default a new pane starts in its profile's directory, but next to Claude Code you'd want to
    //   have a shell in the same project. This is used for all splits that don't ask for a directory.
    // Arguments:
    // - tab: the tab that is going to be split.
    // - contentArgs: the arguments for the new pane.
    // Return Value:
    // - The given arguments, or a changed copy of them if the tab's active pane is running Claude Code.
    INewContentArgs TerminalPage::_inheritClaudeDirectory(const winrt::com_ptr<Tab>& tab, const INewContentArgs& contentArgs)
    {
        const auto newTerminalArgs = contentArgs.try_as<NewTerminalArgs>();
        if (!tab || !newTerminalArgs || newTerminalArgs.ContentId() != 0 || !newTerminalArgs.StartingDirectory().empty())
        {
            return contentArgs;
        }

        const auto control = tab->GetActiveTerminalControl();
        if (!_isClaudePane(tab->GetFocusedProfile(), control))
        {
            return contentArgs;
        }

        // The original belongs to the settings, so it must not be modified.
        const auto copy = newTerminalArgs.Copy().as<NewTerminalArgs>();
        copy.StartingDirectory(_usableWorkingDirectory(control));
        return copy;
    }

    void TerminalPage::_HandleNewClaudeTab(const IInspectable& /*sender*/,
                                           const ActionEventArgs& args)
    {
        LOG_IF_FAILED(_OpenNewTab(_claudeTerminalArgs()));
        args.Handled(true);
    }

    void TerminalPage::_HandleSplitClaude(const IInspectable& sender,
                                          const ActionEventArgs& args)
    {
        _SplitPane(_senderOrFocusedTab(sender), SplitDirection::Automatic, 0.5f, _MakePane(_claudeTerminalArgs(), nullptr));
        args.Handled(true);
    }

    // Method Description:
    // - Goes to the next tab, from left to right, with a Claude Code that's waiting for the user.
    //   If there's none, it goes to the next tab with any Claude Code in it.
    void TerminalPage::_HandleNextClaudeTab(const IInspectable& /*sender*/,
                                            const ActionEventArgs& args)
    {
        struct Target
        {
            uint32_t tabIndex;
            std::optional<uint32_t> paneId;
        };
        std::optional<Target> next;

        const auto count = _tabs.Size();
        const auto focused = _GetFocusedTabIndex().value_or(0);

        for (uint32_t i = 1; i < count; ++i)
        {
            const auto tabIndex = (focused + i) % count;
            const auto tab = _GetTabImpl(_tabs.GetAt(tabIndex));
            const auto rootPane = tab ? tab->GetRootPane() : nullptr;
            if (!rootPane)
            {
                continue;
            }

            const auto isWaiting = rootPane->WalkTree([&](const auto& pane) -> bool {
                const auto control = pane->GetTerminalControl();
                if (!control || !_isClaudePane(pane->GetProfile(), control))
                {
                    return false;
                }
                const auto blocked = control.ProgramStatus().State == ProgramState::Blocked;
                if (blocked || !next)
                {
                    next = Target{ tabIndex, pane->Id() };
                }
                return blocked;
            });
            if (isWaiting)
            {
                break;
            }
        }

        if (next)
        {
            _SelectTab(next->tabIndex);
            if (next->paneId)
            {
                _GetTabImpl(_tabs.GetAt(next->tabIndex))->FocusPane(*next->paneId);
            }
        }
        args.Handled(next.has_value());
    }

    void TerminalPage::_HandleToggleClaudeSidebar(const IInspectable& /*sender*/,
                                                  const ActionEventArgs& args)
    {
        // In these modes there's nothing but the terminal.
        if (!_isInFocusMode && !_isFullscreen)
        {
            _showClaudeSidebar = !_showClaudeSidebar;
            _updateClaudeLayout();

            if (_isClaudeSidebarVisible())
            {
                _claudeSidebar.FocusFirst();
            }
        }
        args.Handled(true);
    }

    void TerminalPage::_HandleToggleStatusBar(const IInspectable& /*sender*/,
                                              const ActionEventArgs& args)
    {
        if (!_isInFocusMode && !_isFullscreen)
        {
            _showClaudeStatusBar = !_showClaudeStatusBar;
            _updateClaudeLayout();
        }
        args.Handled(true);
    }

    // Method Description:
    // - Returns the pages of all windows. They share one UI thread.
    std::vector<winrt::weak_ref<TerminalPage>>& TerminalPage::_allPages()
    {
        static std::vector<winrt::weak_ref<TerminalPage>> pages;
        return pages;
    }

    // Method Description:
    // - Must be called once, at the end of Create().
    void TerminalPage::_initializeClaudeUi()
    {
        auto& pages = _allPages();
        std::erase_if(pages, [](const auto& page) { return !page.get(); });
        pages.emplace_back(get_weak());

        _claudeStatusBar = ClaudeStatusBarElement();
        _claudeSidebarHost = ClaudeSidebarHost();

        const auto weakThis{ get_weak() };

        _claudeStatusBar.NextWorkingRequested([weakThis](auto&&, auto&&) {
            if (const auto page{ weakThis.get() })
            {
                page->_goToNextClaudeTab(ProgramState::Working);
            }
        });
        _claudeStatusBar.NextWaitingRequested([weakThis](auto&&, auto&&) {
            if (const auto page{ weakThis.get() })
            {
                page->_goToNextClaudeTab(ProgramState::Blocked);
            }
        });

        // Many of the things that we show usually change at the same time.
        _updateClaudeUiThrottled = std::make_shared<ThrottledFunc<>>(
            winrt::Windows::System::DispatcherQueue::GetForCurrentThread(),
            til::throttled_func_options{
                .delay = std::chrono::milliseconds{ 100 },
                .trailing = true,
            },
            [weakThis]() {
                if (const auto page{ weakThis.get() })
                {
                    page->_updateClaudeUi();
                }
            });

        _updateClaudeProcessesThrottled = std::make_shared<ThrottledFunc<>>(
            winrt::Windows::System::DispatcherQueue::GetForCurrentThread(),
            til::throttled_func_options{
                .delay = std::chrono::milliseconds{ 500 },
                .trailing = true,
            },
            [weakThis]() {
                if (const auto page{ weakThis.get() })
                {
                    page->_updateClaudeProcesses();
                }
            });
        // Not everything that we're interested in comes with an event.
        _claudeProcessTimer.Interval(std::chrono::seconds{ 2 });
        _claudeProcessTimer.Tick([weakThis](auto&&, auto&&) {
            if (const auto page{ weakThis.get() })
            {
                page->_updateClaudeProcessesThrottled->Run();
            }
        });

        _tabs.VectorChanged([weakThis](auto&&, auto&&) {
            if (const auto page{ weakThis.get() })
            {
                page->_queueClaudeUiUpdate();
            }
        });

        // There's no event for a changed directory, and none for a git checkout either.
        _claudeDirectoryTimer.Interval(std::chrono::seconds{ 2 });
        _claudeDirectoryTimer.Tick([weakThis](auto&&, auto&&) {
            if (const auto page{ weakThis.get() })
            {
                page->_updateClaudeDirectory();
            }
        });

        _initializeTabGroups();
        _applyClaudeSettings();
    }

    // Method Description:
    // - Applies "showStatusBar" and "showClaudeSidebar". What the user toggled in this window
    //   stays that way when the settings are reloaded, unless it's these settings that have changed.
    void TerminalPage::_applyClaudeSettings()
    {
        const auto globals = _settings.GlobalSettings();

        if (const auto show = globals.ShowStatusBar(); _claudeStatusBarSetting != show)
        {
            _claudeStatusBarSetting = show;
            _showClaudeStatusBar = show;
        }
        if (const auto show = globals.ShowClaudeSidebar(); _claudeSidebarSetting != show)
        {
            _claudeSidebarSetting = show;
            _showClaudeSidebar = show;
        }

        _updateClaudeLayout();
    }

    // Method Description:
    // - Shows or hides the status bar and the sidebar. Must be called when anything changes that this depends on.
    void TerminalPage::_updateClaudeLayout()
    {
        // This may be called before Create().
        if (!_claudeStatusBar || !_claudeSidebarHost)
        {
            return;
        }

        const auto hasRoom = !_isInFocusMode && !_isFullscreen;
        const auto sidebarWasVisible = _isClaudeSidebarVisible();
        const auto showStatusBar = hasRoom && _showClaudeStatusBar;
        const auto showSidebar = hasRoom && _showClaudeSidebar;

        if (showSidebar && !_claudeSidebar)
        {
            _createClaudeSidebar();
        }

        _claudeStatusBar.Visibility(showStatusBar ? Visibility::Visible : Visibility::Collapsed);
        _claudeSidebarHost.Visibility(showSidebar ? Visibility::Visible : Visibility::Collapsed);

        if (showSidebar && !sidebarWasVisible)
        {
            // This also makes it look for new sessions.
            _claudeSidebar.UpdateDirectory(_claudeDirectory);
        }
        else if (!showSidebar && sidebarWasVisible)
        {
            _FocusCurrentTab(true);
        }

        if (_activated && (showStatusBar || showSidebar))
        {
            _claudeDirectoryTimer.Start();
        }
        else
        {
            _claudeDirectoryTimer.Stop();
        }

        _updateClaudeProcessTimer();
        _queueClaudeUiUpdate();
    }

    // Method Description:
    // - Gives the status bar the same background as the tab row.
    // Arguments:
    // - requestedTheme: the theme of the window.
    // - backgroundColor: the (approximate) color of TitlebarBrush.
    void TerminalPage::_updateClaudeColors(const ElementTheme& requestedTheme, const til::color& backgroundColor)
    {
        const auto statusBar = ClaudeStatusBarElement();
        if (!statusBar)
        {
            return;
        }

        if (const Windows::UI::ViewManagement::AccessibilitySettings accessibility; accessibility.HighContrast())
        {
            statusBar.UpdateColors(nullptr, ElementTheme::Default);
            return;
        }

        // Pick the text color that's readable on the background, just like _SetNewTabButtonColor does.
        // If you can see through the background, its color doesn't say much.
        auto theme = requestedTheme;
        if (backgroundColor.a >= 128)
        {
            static constexpr auto lightnessThreshold = 0.6f;
            theme = ColorFix::GetLightness(backgroundColor) >= lightnessThreshold ? ElementTheme::Light : ElementTheme::Dark;
        }
        statusBar.UpdateColors(TitlebarBrush(), theme);
    }

    // The buddy in the status bar reacts to the state that matters the most, no matter which tab it's from.
    static ProgramState _moreImportant(const ProgramState a, const ProgramState b) noexcept
    {
        for (const auto state : { ProgramState::Blocked, ProgramState::Error, ProgramState::Working, ProgramState::Done, ProgramState::Idle })
        {
            if (a == state || b == state)
            {
                return state;
            }
        }
        return ProgramState::None;
    }

    void TerminalPage::_queueClaudeUiUpdate()
    {
        if (_updateClaudeUiThrottled)
        {
            _updateClaudeUiThrottled->Run();
            _updateClaudeProcessesThrottled->Run();
        }
    }

    // Method Description:
    // - Updates what the status bar and the sidebar show. Call _queueClaudeUiUpdate instead.
    void TerminalPage::_updateClaudeUi()
    {
        if (_isClaudeStatusBarVisible())
        {
            uint32_t working = 0;
            uint32_t waiting = 0;
            auto mood = ProgramState::None;
            for (const auto& tab : _tabs)
            {
                const auto state = tab.ClaudeStatus().State;
                mood = _moreImportant(mood, state);
                working += state == ProgramState::Working;
                waiting += state == ProgramState::Blocked;
            }
            _claudeStatusBar.UpdateCounts(working, waiting);

            // Show the status of the active pane or, if it has none, that of the panes next to it.
            ProgramStatusInfo status{};
            if (const auto tab = _GetFocusedTabImpl())
            {
                if (const auto pane = tab->GetActivePane())
                {
                    if (const auto content = pane->GetContent().try_as<TerminalApp::TerminalPaneContent>())
                    {
                        status = content.ProgramStatus();
                    }
                }
                if (status.State == ProgramState::None)
                {
                    status = tab->ClaudeStatus();
                }
            }
            _claudeStatusBar.UpdateStatus(status);
            _claudeStatusBar.UpdateBuddy(_settings.GlobalSettings().ShowBuddy(), mood);
        }

        if (_isClaudeSidebarVisible())
        {
            _claudeSidebar.UpdateTabs(_tabs.GetView(), _GetFocusedTab());
            _updateSidebarTabGroups();
        }

        _updateClaudeDirectory();
    }

    // Method Description:
    // - Updates the parts that show the directory of the active terminal, or something that's in there.
    void TerminalPage::_updateClaudeDirectory()
    {
        const auto statusBarVisible = _isClaudeStatusBarVisible();
        const auto sidebarVisible = _isClaudeSidebarVisible();
        if (!statusBarVisible && !sidebarVisible)
        {
            return;
        }

        const auto control = _GetActiveControl();
        const auto directory = control ? control.WorkingDirectory() : winrt::hstring{};
        if (_claudeDirectory != directory)
        {
            _claudeDirectory = directory;
            // Don't show the branch of another directory until we know the new one.
            _claudeStatusBar.UpdateBranch(winrt::hstring{});
            if (sidebarVisible)
            {
                _claudeSidebar.UpdateDirectory(directory);
            }
        }

        if (statusBarVisible)
        {
            _claudeStatusBar.UpdateDirectory(directory);
            _updateClaudeBranch();
        }
    }

    safe_void_coroutine TerminalPage::_updateClaudeBranch()
    {
        // There's never more than one of these, no matter how slow the disk is.
        if (_claudeBranchPending || _claudeDirectory.empty())
        {
            co_return;
        }
        _claudeBranchPending = true;

        const auto weakThis = get_weak();
        const auto dispatcher = Dispatcher();
        const auto directory = _claudeDirectory;

        co_await winrt::resume_background();
        const winrt::hstring branch{ GitBranch::Read(directory) };
        co_await wil::resume_foreground(dispatcher);

        if (const auto page{ weakThis.get() })
        {
            page->_claudeBranchPending = false;
            if (page->_claudeDirectory == directory)
            {
                page->_claudeStatusBar.UpdateBranch(branch);
            }
            else
            {
                page->_updateClaudeBranch();
            }
        }
    }

    // Method Description:
    // - Looks for Claude Code in all of our terminals, to show the right icons and titles.
    safe_void_coroutine TerminalPage::_updateClaudeProcesses()
    {
        struct Terminal
        {
            winrt::weak_ref<Tab> tab;
            winrt::weak_ref<TerminalPaneContent> content;
            bool wantsTitle = false;
            std::wstring title;
        };

        if (_claudeProcessesPending)
        {
            co_return;
        }

        std::vector<Terminal> terminals;
        std::vector<DWORD> processIds;
        for (const auto& projectedTab : _tabs)
        {
            const auto tab = _GetTabImpl(projectedTab);
            const auto rootPane = tab ? tab->GetRootPane() : nullptr;
            if (!rootPane)
            {
                continue;
            }
            rootPane->WalkTree([&](const auto& pane) {
                if (const auto projected = pane->GetContent().try_as<TerminalApp::TerminalPaneContent>())
                {
                    const auto content = winrt::get_self<TerminalPaneContent>(projected);
                    const auto conpty = projected.GetTermControl().Connection().try_as<winrt::Microsoft::Terminal::TerminalConnection::ConptyConnection>();
                    const auto process = conpty ? reinterpret_cast<HANDLE>(conpty.RootProcessHandle()) : nullptr;
                    terminals.push_back({ tab->get_weak(), content->get_weak(), content->IsClaudeUntitled(), {} });
                    processIds.push_back(process ? GetProcessId(process) : 0);
                }
            });
        }
        if (terminals.empty())
        {
            co_return;
        }
        _claudeProcessesPending = true;

        const auto weakThis = get_weak();
        const auto dispatcher = Dispatcher();

        co_await winrt::resume_background();
        const auto processes = ClaudeProcess::Find(processIds);
        for (size_t i = 0; i < processes.size(); ++i)
        {
            if (terminals[i].wantsTitle && !processes[i].sessionId.empty())
            {
                terminals[i].title = ClaudeSessions::LoadTitle(processes[i].workingDirectory, processes[i].sessionId);
            }
        }
        co_await wil::resume_foreground(dispatcher);

        const auto page{ weakThis.get() };
        if (!page)
        {
            co_return;
        }
        page->_claudeProcessesPending = false;

        const auto requestTitles = page->_settings.GlobalSettings().ClaudeRequestTitles();
        auto titlePending = false;
        for (size_t i = 0; i < processes.size(); ++i)
        {
            const auto tab = terminals[i].tab.get();
            const auto content = terminals[i].content.get();
            // The tab or the terminal may have been moved to another window in the meantime, or closed.
            if (!tab || !content || !page->_GetTabIndex(*tab))
            {
                continue;
            }
            if (content->UpdateClaudeProcess(processes[i], terminals[i].title))
            {
                page->_UpdateTabIcon(*tab);
            }
            if (!terminals[i].wantsTitle && content->IsClaudeUntitled())
            {
                // We only know this now. Have another look for something that can be shown instead.
                page->_updateClaudeProcessesThrottled->Run();
            }
            titlePending |= requestTitles && content->TryRequestClaudeTitle();
        }

        if (std::exchange(page->_claudeTitlePending, titlePending) != titlePending)
        {
            page->_updateClaudeProcessTimer();
        }
    }

    // Method Description:
    // - Nobody sees the icons if the window isn't active, or at least not for long. But a title that's about to be requested can't wait.
    void TerminalPage::_updateClaudeProcessTimer()
    {
        if (_activated || _claudeTitlePending)
        {
            if (!_claudeProcessTimer.IsEnabled())
            {
                _claudeProcessTimer.Start();
            }
        }
        else
        {
            _claudeProcessTimer.Stop();
        }
    }

    bool TerminalPage::_isClaudeStatusBarVisible() const
    {
        return _claudeStatusBar && _claudeStatusBar.Visibility() == Visibility::Visible;
    }

    bool TerminalPage::_isClaudeSidebarVisible() const
    {
        return _claudeSidebar && _claudeSidebarHost.Visibility() == Visibility::Visible;
    }

    // Method Description:
    // - Returns how much of the page's width (widthOrHeight = true) or height our UI currently takes up.
    float TerminalPage::ClaudeUiSize(const bool widthOrHeight) const
    {
        if (widthOrHeight)
        {
            return _isClaudeSidebarVisible() ? gsl::narrow_cast<float>(_claudeSidebarHost.ActualWidth()) : 0.0f;
        }
        return _isClaudeStatusBarVisible() ? gsl::narrow_cast<float>(_claudeStatusBar.ActualHeight()) : 0.0f;
    }

    // Method Description:
    // - Returns how much space our UI takes up in a new window. This can be called before there's any UI.
    winrt::Windows::Foundation::Size TerminalPage::ClaudeUiLaunchSize(const GlobalAppSettings& settings)
    {
        // These have to match TerminalPage.xaml and ClaudeStatusBar.xaml.
        static constexpr auto sidebarWidth = 300.0f;
        static constexpr auto statusBarHeight = 24.0f;
        return {
            settings.ShowClaudeSidebar() ? sidebarWidth : 0.0f,
            settings.ShowStatusBar() ? statusBarHeight : 0.0f,
        };
    }

    void TerminalPage::_createClaudeSidebar()
    {
        const auto weakThis{ get_weak() };
        const TerminalApp::ClaudeSidebar sidebar;

        // Without this, none of the key bindings would work while the sidebar has the focus.
        sidebar.KeyDown({ get_weak(), &TerminalPage::_KeyDownHandler });

        sidebar.TabRequested([weakThis](auto&&, const TerminalApp::Tab& tab) {
            const auto page{ weakThis.get() };
            if (const auto index = page && tab ? page->_GetTabIndex(tab) : std::nullopt)
            {
                page->_goToClaudeTab(*index, tab.ClaudeStatus().State);
            }
        });
        sidebar.NewSessionRequested([weakThis](auto&&, auto&&) {
            if (const auto page{ weakThis.get() })
            {
                page->_openClaudeTab({});
            }
        });
        sidebar.ContinueRequested([weakThis](auto&&, auto&&) {
            if (const auto page{ weakThis.get() })
            {
                page->_openClaudeTab(L"--continue");
            }
        });
        sidebar.ResumePickerRequested([weakThis](auto&&, auto&&) {
            if (const auto page{ weakThis.get() })
            {
                page->_openClaudeTab(L"--resume");
            }
        });
        sidebar.ResumeRequested([weakThis](auto&&, const winrt::hstring& sessionId) {
            // The ID was read from a file, and it's about to become a part of a command line.
            const auto page{ weakThis.get() };
            if (page && _isSessionId(sessionId))
            {
                page->_openClaudeTab(L"--resume " + sessionId);
            }
        });
        sidebar.TabGroupRequested([weakThis](auto&&, const winrt::hstring& id) {
            if (const auto page{ weakThis.get() })
            {
                page->_openTabGroup(id);
            }
        });
        sidebar.SaveTabGroupRequested([weakThis](auto&&, auto&&) {
            if (const auto page{ weakThis.get() })
            {
                page->_showTabGroupDialog(winrt::hstring{});
            }
        });
        sidebar.RenameTabGroupRequested([weakThis](auto&&, const winrt::hstring& id) {
            if (const auto page{ weakThis.get() })
            {
                page->_showTabGroupDialog(id);
            }
        });
        sidebar.DeleteTabGroupRequested([weakThis](auto&&, const winrt::hstring& id) {
            if (const auto page{ weakThis.get() })
            {
                page->_deleteTabGroup(id);
            }
        });
        sidebar.CloseRequested([weakThis](auto&&, auto&&) {
            if (const auto page{ weakThis.get() })
            {
                page->_showClaudeSidebar = false;
                page->_updateClaudeLayout();
            }
        });

        _claudeSidebarHost.Child(sidebar);
        _claudeSidebar = sidebar;
    }

    void TerminalPage::_openClaudeTab(const std::wstring_view extraArguments)
    {
        LOG_IF_FAILED(_OpenNewTab(_claudeTerminalArgs(extraArguments)));
    }

    // Method Description:
    // - Goes to the given tab and, if it has multiple panes, to the pane whose program is in the given state.
    void TerminalPage::_goToClaudeTab(const uint32_t tabIndex, const ProgramState state)
    {
        const auto tab = _GetTabImpl(_tabs.GetAt(tabIndex));
        if (!tab)
        {
            return;
        }

        // Look for the pane first, because results are cleared as soon as the tab gets the focus.
        std::optional<uint32_t> paneId;
        if (const auto rootPane = tab->GetRootPane(); rootPane && state != ProgramState::None)
        {
            const auto activePane = tab->GetActivePane();
            rootPane->WalkTree([&](const auto& pane) {
                const auto content = pane->GetContent().try_as<TerminalApp::TerminalPaneContent>();
                if (content && content.ProgramStatus().State == state && (!paneId || pane == activePane))
                {
                    paneId = pane->Id();
                }
            });
        }

        _SelectTab(tabIndex);
        if (paneId)
        {
            tab->FocusPane(*paneId);
        }
        // If the tab was already selected, the focus may still be somewhere else.
        _FocusCurrentTab(true);
    }

    // Method Description:
    // - Goes to the next tab, from left to right, that is in the given state.
    void TerminalPage::_goToNextClaudeTab(const ProgramState state)
    {
        const auto count = _tabs.Size();
        const auto focused = _GetFocusedTabIndex().value_or(0);

        // The current tab comes last, because it may be the only one.
        for (uint32_t i = 1; i <= count; ++i)
        {
            const auto tabIndex = (focused + i) % count;
            if (_tabs.GetAt(tabIndex).ClaudeStatus().State == state)
            {
                _goToClaudeTab(tabIndex, state);
                return;
            }
        }
    }

    // Method Description:
    // - Summons this window and goes to the given terminal.
    // Return Value:
    // - false if the terminal isn't in this window.
    bool TerminalPage::_goToTerminal(const uint64_t contentId)
    {
        for (uint32_t i = 0; i < _tabs.Size(); ++i)
        {
            const auto tab = _GetTabImpl(_tabs.GetAt(i));
            const auto rootPane = tab ? tab->GetRootPane() : nullptr;
            const auto pane = !rootPane ? nullptr : rootPane->WalkTree([&](const auto& pane) -> std::shared_ptr<Pane> {
                const auto control = pane->GetTerminalControl();
                return control && control.ContentId() == contentId ? pane : nullptr;
            });
            if (pane)
            {
                SummonWindowRequested.raise(*this, nullptr);
                _SelectTab(i);
                if (const auto paneId = pane->Id())
                {
                    tab->FocusPane(*paneId);
                }
                _FocusCurrentTab(true);
                return true;
            }
        }
        return false;
    }

    // What we need to remember about a tab to notify the user about it.
    struct TerminalPage::ClaudeAlert
    {
        struct Pending
        {
            winrt::weak_ref<TerminalApp::TerminalPaneContent> content;
            ProgramStatusInfo status;
        };

        // What the user wasn't notified about yet, because the last notification
        // was just a moment ago. There's at most one of these per pane.
        std::vector<Pending> pending;
        std::chrono::steady_clock::time_point nextAllowed{};
        SafeDispatcherTimer timer;
    };

    void TerminalPage::_registerClaudeEvents(Tab& hostingTab)
    {
        hostingTab.WindowActivated(_activated);

        hostingTab.ClaudeStatusChanged([weakThis{ get_weak() }](auto&&, auto&&) {
            if (const auto page{ weakThis.get() })
            {
                page->_queueClaudeUiUpdate();
            }
        });

        // The tab's status only tells us about the most important pane, but the user should hear about all of them.
        hostingTab.ClaudeNeedsAttention([weakThis{ get_weak() }, alert = std::make_shared<ClaudeAlert>()](const TerminalApp::Tab& tab, const TerminalApp::TerminalPaneContent& content) {
            if (const auto page{ weakThis.get() })
            {
                std::erase_if(alert->pending, [&](const auto& pending) { return pending.content.get() == content; });
                alert->pending.emplace_back(content, content.ProgramStatus());
                page->_raiseClaudeAlert(tab, alert);
            }
        });
    }

    // Method Description:
    // - Notifies the user about what's pending in the given tab, unless they're looking at it.
    // - There's a limit to how often this happens per tab. If it's exceeded, the notification is delayed, not dropped.
    void TerminalPage::_raiseClaudeAlert(const TerminalApp::Tab& tab, const std::shared_ptr<ClaudeAlert>& alert)
    {
        static constexpr auto minimumInterval = std::chrono::seconds{ 3 };

        if (_activated && tab == _GetFocusedTab())
        {
            alert->pending.clear();
            return;
        }

        // In the meantime the program may have moved on, the user may have seen the result, or the pane may be gone.
        const auto tabImpl = _GetTabImpl(tab);
        const auto rootPane = tabImpl ? tabImpl->GetRootPane() : nullptr;
        std::erase_if(alert->pending, [&](const auto& pending) {
            const auto content = pending.content.get();
            return !content || !rootPane || content.ProgramStatus().State != pending.status.State ||
                   !rootPane->WalkTree([&](const auto& pane) -> bool { return pane->GetContent().try_as<TerminalApp::TerminalPaneContent>() == content; });
        });
        if (alert->pending.empty())
        {
            return;
        }

        const auto now = std::chrono::steady_clock::now();
        if (now < alert->nextAllowed)
        {
            if (!alert->timer)
            {
                alert->timer.Interval(minimumInterval);
                alert->timer.Tick([weakThis{ get_weak() }, weakTab{ winrt::make_weak(tab) }, weakAlert{ std::weak_ptr{ alert } }](auto&&, auto&&) {
                    if (const auto alert{ weakAlert.lock() })
                    {
                        alert->timer.Stop();

                        const auto page{ weakThis.get() };
                        const auto tab{ weakTab.get() };
                        if (page && tab && page->_GetTabIndex(tab))
                        {
                            page->_raiseClaudeAlert(tab, alert);
                        }
                    }
                });
            }
            if (!alert->timer.IsEnabled())
            {
                alert->timer.Interval(std::chrono::duration_cast<winrt::Windows::Foundation::TimeSpan>(alert->nextAllowed - now) + std::chrono::milliseconds{ 10 });
                alert->timer.Start();
            }
            return;
        }

        const auto style = _settings.GlobalSettings().ClaudeNotifications();
        if (style == ClaudeNotificationStyle::None)
        {
            alert->pending.clear();
            return;
        }
        alert->nextAllowed = now + minimumInterval;

        if (style == ClaudeNotificationStyle::Toast)
        {
            static constexpr size_t maxTitleLength = 100;
            const winrt::hstring title{ ClaudeStatusBar::PlainText(tab.Title(), maxTitleLength) };
            const auto& next = alert->pending.front();

            // By the time the user clicks the toast, the terminal may be in another window.
            const auto shown = ClaudeNotifier::ShowToast(
                title,
                ClaudeStatusBar::Describe(next.status),
                [contentId = next.content.get().GetTermControl().ContentId()]() {
                    // This is a copy, because summoning a window may do anything.
                    for (const auto& weakPage : std::vector{ _allPages() })
                    {
                        if (const auto page{ weakPage.get() }; page && page->_goToTerminal(contentId))
                        {
                            break;
                        }
                    }
                });
            if (shown)
            {
                alert->pending.erase(alert->pending.begin());
                // The other panes have to wait for their turn.
                _raiseClaudeAlert(tab, alert);
                return;
            }
        }

        // One flash is enough for all of them.
        alert->pending.clear();
        // This flashes the taskbar button.
        RaiseVisualBell.raise(nullptr, nullptr);
    }
}
