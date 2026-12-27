// Copyright (c) Microsoft Corporation.
// Licensed under the MIT license.

#include "pch.h"
#include "TerminalPaneContent.h"

#include <mmsystem.h>

#include "ClaudeSessions.h"
#include "Tab.h"
#include "TerminalSettingsCache.h"
#include "../../types/inc/utils.hpp"

#include "BellEventArgs.g.cpp"
#include "TerminalPaneContent.g.cpp"

using namespace winrt::Windows::Foundation;
using namespace winrt::Windows::UI::Xaml;
using namespace winrt::Microsoft::Terminal::Settings::Model;
using namespace winrt::Microsoft::Terminal::Control;
using namespace winrt::Microsoft::Terminal::TerminalConnection;

namespace winrt::TerminalApp::implementation
{
    TerminalPaneContent::TerminalPaneContent(const winrt::Microsoft::Terminal::Settings::Model::Profile& profile,
                                             const std::shared_ptr<TerminalSettingsCache>& cache,
                                             const winrt::Microsoft::Terminal::Control::TermControl& control) :
        _control{ control },
        _cache{ cache },
        _profile{ profile }
    {
        // If the control was moved here from another window, then this isn't news and there won't be an event for it.
        _programStatus = _control.ProgramStatus();
        _programStatusActive = _control.IsProgramStatusActive();
        _reportedState = ProgramStatus().State;

        _setupControlEvents();
    }

    void TerminalPaneContent::_setupControlEvents()
    {
        _controlEvents._ConnectionStateChanged = _control.ConnectionStateChanged(winrt::auto_revoke, { this, &TerminalPaneContent::_controlConnectionStateChangedHandler });
        _controlEvents._WarningBell = _control.WarningBell(winrt::auto_revoke, { get_weak(), &TerminalPaneContent::_controlWarningBellHandler });
        _controlEvents._CloseTerminalRequested = _control.CloseTerminalRequested(winrt::auto_revoke, { get_weak(), &TerminalPaneContent::_closeTerminalRequestedHandler });
        _controlEvents._RestartTerminalRequested = _control.RestartTerminalRequested(winrt::auto_revoke, { get_weak(), &TerminalPaneContent::_restartTerminalRequestedHandler });

        _controlEvents._TitleChanged = _control.TitleChanged(winrt::auto_revoke, { get_weak(), &TerminalPaneContent::_controlTitleChanged });
        _controlEvents._TabColorChanged = _control.TabColorChanged(winrt::auto_revoke, { get_weak(), &TerminalPaneContent::_controlTabColorChanged });
        _controlEvents._SetTaskbarProgress = _control.SetTaskbarProgress(winrt::auto_revoke, { get_weak(), &TerminalPaneContent::_controlSetTaskbarProgress });
        _controlEvents._ProgramStatusChanged = _control.ProgramStatusChanged(winrt::auto_revoke, { get_weak(), &TerminalPaneContent::_controlProgramStatusChanged });
        _controlEvents._ReadOnlyChanged = _control.ReadOnlyChanged(winrt::auto_revoke, { get_weak(), &TerminalPaneContent::_controlReadOnlyChanged });
        _controlEvents._FocusFollowMouseRequested = _control.FocusFollowMouseRequested(winrt::auto_revoke, { get_weak(), &TerminalPaneContent::_controlFocusFollowMouseRequested });

        _controlEvents._CharSent = _control.CharSent(winrt::auto_revoke, [weakThis{ get_weak() }](auto&&, auto&&) {
            if (const auto self{ weakThis.get() })
            {
                self->_hasUserInput = true;
            }
        });
        _controlEvents._KeySent = _control.KeySent(winrt::auto_revoke, [weakThis{ get_weak() }](auto&&, const KeySentEventArgs& args) {
            // Ignore the modifiers, because they may turn out to be a part of one of our shortcuts.
            const auto key = args.VKey();
            const auto isModifier = (key >= VK_SHIFT && key <= VK_MENU) || (key >= VK_LSHIFT && key <= VK_RMENU) || key == VK_LWIN || key == VK_RWIN || key == VK_CAPITAL;
            if (const auto self{ weakThis.get() }; self && args.KeyDown() && !isModifier)
            {
                self->_hasUserInput = true;
            }
        });
        _controlEvents._StringSent = _control.StringSent(winrt::auto_revoke, [weakThis{ get_weak() }](auto&&, auto&&) {
            if (const auto self{ weakThis.get() })
            {
                self->_hasUserInput = true;
            }
        });
    }
    void TerminalPaneContent::_removeControlEvents()
    {
        _controlEvents = {};
    }

    winrt::Windows::UI::Xaml::FrameworkElement TerminalPaneContent::GetRoot()
    {
        return _control;
    }
    winrt::Microsoft::Terminal::Control::TermControl TerminalPaneContent::GetTermControl()
    {
        return _control;
    }
    winrt::Windows::Foundation::Size TerminalPaneContent::MinimumSize()
    {
        return _control.MinimumSize();
    }
    void TerminalPaneContent::Focus(winrt::Windows::UI::Xaml::FocusState reason)
    {
        _control.Focus(reason);
    }
    void TerminalPaneContent::Close()
    {
        // We deliberately remove the event handlers before closing the control.
        // This is to prevent reentrancy issues, pointless callbacks, etc.
        _removeControlEvents();

        _control.Close();

        // Clear out our media player callbacks, and stop any playing media. This
        // will prevent the callback from being triggered after we've closed, and
        // also make sure that our sound stops when we're closed.
        if (_bellPlayer)
        {
            _bellPlayer.Pause();
            _bellPlayer.Source(nullptr);
            _bellPlayer.Close();
            _bellPlayer = nullptr;
            _bellPlayerCreated = false;
        }
    }

    winrt::hstring TerminalPaneContent::Icon() const
    {
        // If it's Claude Code's own profile, then its icon is already the right one, and the user may have picked another.
        if (_isClaudeRunning && _isClaudeRemote)
        {
            return L"ms-appx:///ProfileGeneratorIcons/ClaudeCodeRemote.png";
        }
        if (_isClaudeRunning && _profile.Source() != ClaudeCodeProfileSource)
        {
            return L"ms-appx:///ProfileGeneratorIcons/ClaudeCode.png";
        }
        return _profile.Icon().Resolved();
    }

    // Claude Code uses its own name as the title, until the session gets one. There may be a symbol in front of it.
    static bool _isGenericClaudeTitle(std::wstring_view title) noexcept
    {
        static constexpr std::wstring_view name{ L"Claude Code" };
        if (const auto space = title.find(L' '); space != std::wstring_view::npos && space <= 2 && !title.starts_with(name))
        {
            title.remove_prefix(space + 1);
        }
        return title == name;
    }

    winrt::hstring TerminalPaneContent::Title()
    {
        const auto title = _control.Title();
        return !_claudeTitle.empty() && _isGenericClaudeTitle(title) ? _claudeTitle : title;
    }

    // Method Description:
    // - Returns true if there's a Claude Code that doesn't have a title for its session.
    bool TerminalPaneContent::IsClaudeUntitled() const
    {
        // Without the application's title we don't know, and the user chose the one that's shown.
        return _isClaudeRunning && !_control.Settings().SuppressApplicationTitle() && _isGenericClaudeTitle(_control.Title());
    }

    // Method Description:
    // - Must be called whenever there's news about the Claude Code in this terminal.
    // Arguments:
    // - info: what's currently running in here.
    // - title: is shown for as long as IsClaudeUntitled. It's the user's first prompt, so it may be empty.
    // Return Value:
    // - true if our Icon has changed.
    bool TerminalPaneContent::UpdateClaudeProcess(const ClaudeProcess::Info& info, const std::wstring_view title)
    {
        // This also works if it runs somewhere else, for instance in WSL or on another computer. But if
        // we've seen its process, then that's more reliable, because it may be gone without a last report.
        const auto isReported = IsProgramStatusActive() && til::starts_with_insensitive_ascii(std::wstring_view{ _programStatus.App }, L"claude");

        const auto previousIcon = Icon();
        _isClaudeLocal = info.isRunning || (_isClaudeLocal && isReported);
        _isClaudeRunning = info.isRunning || (isReported && !_isClaudeLocal);
        _isClaudeRemote = info.isRemote;
        _claudeSessionId = info.sessionId;
        SetClaudeProcess(info);

        if (const winrt::hstring newTitle{ IsClaudeUntitled() ? title : std::wstring_view{} }; _claudeTitle != newTitle)
        {
            _claudeTitle = newTitle;
            TitleChanged.raise(*this, nullptr);
        }
        return Icon() != previousIcon;
    }

    // Method Description:
    // - Asks Claude Code to come up with a title for its session, if it has none. Sessions that were started with
    //   Remote Control never get one on their own. There's no other way to ask than its /rename command.
    // - This only happens once per session, right after a turn, and never if there may be an unfinished prompt.
    // Return Value:
    // - true if this should be called again in a moment.
    bool TerminalPaneContent::TryRequestClaudeTitle()
    {
        // A regular session gets its title at about the time when the first turn ends.
        static constexpr auto patience = std::chrono::seconds{ 5 };

        if (_claudeSessionId.empty() || _claudeSessionId == _claudeTitledSessionId || !IsClaudeUntitled() || !_control.IsPromptEmpty())
        {
            _claudeUntitledSince.reset();
            return false;
        }

        const auto now = std::chrono::steady_clock::now();
        if (!_claudeUntitledSince)
        {
            _claudeUntitledSince = now;
        }
        if (now - *_claudeUntitledSince < patience)
        {
            return true;
        }

        _claudeUntitledSince.reset();
        if (_control.TrySubmitCommand(L"/rename"))
        {
            _claudeTitledSessionId = _claudeSessionId;
            _claudeTitleRequested = true;
        }
        return false;
    }

    // Method Description:
    // - Remembers which session has to be resumed if this terminal is closed and then opened again.
    //   Unlike UpdateClaudeProcess, it doesn't change anything that's visible.
    void TerminalPaneContent::SetClaudeProcess(const ClaudeProcess::Info& info)
    {
        _claudeProcess = info;
        if (!info.sessionId.empty())
        {
            _claudeSessionToResume.clear();
        }
    }

    // Method Description:
    // - Returns true if there's a Claude Code in this terminal whose session can be resumed later on.
    bool TerminalPaneContent::HasResumableClaude() const noexcept
    {
        return (_claudeProcess.isRunning && _claudeProcess.isResumable) || !_claudeSessionToResume.empty();
    }

    // Method Description:
    // - Tells the shell in this terminal to resume the given session, as soon as it's running.
    //   It's typed into the shell, so that you get back to it once you leave Claude Code. Just like before.
    void TerminalPaneContent::ResumeClaudeSession(const winrt::hstring& sessionId)
    {
        // This may come from a file, and it's going to be a part of a command.
        if (ClaudeSessions::IsPlainGuid(sessionId))
        {
            _claudeSessionToResume = sessionId;
            _claudeResumePending = true;
        }
    }

    // Method Description:
    // - Returns true if this is a profile's shell that nobody has used yet.
    bool TerminalPaneContent::IsUntouched() const
    {
        return !_hasUserInput && !_isClaudeRunning && !HasResumableClaude() && !_isDefTermSession &&
               _connectionState <= ConnectionState::Connected &&
               _profile.Source() != ClaudeCodeProfileSource &&
               _control.Settings().Commandline() == _profile.Commandline();
    }

    // Method Description:
    // - Changes the arguments for a new terminal such that it resumes the session that's open in this one.
    void TerminalPaneContent::_addClaudeSession(const NewTerminalArgs& args) const
    {
        if (!_claudeProcess.isRunning || !_claudeProcess.isResumable)
        {
            if (!_claudeSessionToResume.empty())
            {
                args.ClaudeSessionId(winrt::hstring{ _claudeSessionToResume });
            }
            return;
        }

        // Claude Code only finds its sessions in the folder that they belong to.
        args.StartingDirectory(winrt::hstring{ _claudeProcess.workingDirectory });

        // Keep what the profile says, for instance which model to use.
        const auto commandline = args.Commandline();
        const std::wstring profileCommandline{ _profile.Commandline() };
        const auto startedByProfile = commandline == profileCommandline || til::starts_with(std::wstring_view{ commandline }, std::wstring_view{ profileCommandline + L" --resume " });
        if (_claudeProcess.isRoot && (_profile.Source() == ClaudeCodeProfileSource || startedByProfile))
        {
            args.Commandline(winrt::hstring{ L"--resume " + _claudeProcess.sessionId });
            args.AppendCommandLine(true);
        }
        else if (const auto resume = ClaudeProcess::ResumeCommandline(commandline, _claudeProcess.sessionId, _claudeProcess.isRoot))
        {
            if (resume->empty())
            {
                args.ClaudeSessionId(winrt::hstring{ _claudeProcess.sessionId });
            }
            else
            {
                args.Commandline(winrt::hstring{ *resume });
            }
        }
    }

    Windows::Foundation::IReference<winrt::Windows::UI::Color> TerminalPaneContent::TabColor() const noexcept
    {
        return _control.TabColor();
    }

    INewContentArgs TerminalPaneContent::GetNewTerminalArgs(const BuildStartupKind kind) const
    {
        NewTerminalArgs args{};
        const auto& controlSettings = _control.Settings();

        args.Profile(::Microsoft::Console::Utils::GuidToString(_profile.Guid()));
        // If we know the user's working directory use it instead of the profile.
        if (const auto dir = _control.WorkingDirectory(); !dir.empty())
        {
            args.StartingDirectory(dir);
        }
        else
        {
            args.StartingDirectory(controlSettings.StartingDirectory());
        }
        args.TabTitle(controlSettings.StartingTitle());
        args.Commandline(controlSettings.Commandline());
        args.SuppressApplicationTitle(controlSettings.SuppressApplicationTitle());
        if (controlSettings.TabColor() || controlSettings.StartingTabColor())
        {
            til::color c;
            // StartingTabColor is prioritized over other colors
            if (const auto color = controlSettings.StartingTabColor())
            {
                c = til::color(color.Value());
            }
            else
            {
                c = til::color(controlSettings.TabColor().Value());
            }

            args.TabColor(winrt::Windows::Foundation::IReference<winrt::Windows::UI::Color>{ static_cast<winrt::Windows::UI::Color>(c) });
        }

        // TODO:GH#9800 - we used to be able to persist the color scheme that a
        // TermControl was initialized with, by name. With the change to having the
        // control own its own copy of its settings, this wasn't possible anymore.
        // It probably is once again possible, but Dustin doesn't know how to undo
        // the damage done in the ControlSettings migration.

        switch (kind)
        {
        case BuildStartupKind::Content:
        case BuildStartupKind::MovePane:
            // Only fill in the ContentId if absolutely needed. If you fill in a number
            // here (even 0), we'll serialize that number, AND treat that action as an
            // "attach existing" rather than a "create"
            args.ContentId(_control.ContentId());
            break;
        case BuildStartupKind::Persist:
        {
            const auto connection = _control.Connection();
            const auto id = connection ? connection.SessionId() : winrt::guid{};
            if (id != winrt::guid{})
            {
                args.SessionId(id);
            }
            _addClaudeSession(args);
            break;
        }
        case BuildStartupKind::None:
        case BuildStartupKind::SavedTabs:
            _addClaudeSession(args);
            break;
        default:
            break;
        }

        return args;
    }

    void TerminalPaneContent::_controlTitleChanged(const IInspectable&, const IInspectable&)
    {
        TitleChanged.raise(*this, nullptr);
    }
    void TerminalPaneContent::_controlTabColorChanged(const IInspectable&, const IInspectable&)
    {
        TabColorChanged.raise(*this, nullptr);
    }
    void TerminalPaneContent::_controlSetTaskbarProgress(const IInspectable&, const IInspectable&)
    {
        TaskbarProgressChanged.raise(*this, nullptr);
    }

    static bool _isResult(const ProgramState state) noexcept
    {
        return state == ProgramState::Done || state == ProgramState::Error;
    }

    // Method Description:
    // - The control raises this on the UI thread and has already throttled it.
    void TerminalPaneContent::_controlProgramStatusChanged(const IInspectable&, const IInspectable&)
    {
        const auto previousState = _reportedState;
        const auto previousMessage = _programStatus.Message;

        _programStatus = _control.ProgramStatus();
        _programStatusActive = _control.IsProgramStatusActive();
        _reportedState = ProgramStatus().State;
        ProgramStatusChanged.raise(*this, nullptr);

        // The status also changes if there's merely some progress. But while the program is
        // waiting for the user, a different message means that there's another question.
        const auto isBlocked = _reportedState == ProgramState::Blocked;
        if ((isBlocked || _isResult(_reportedState)) &&
            (previousState != _reportedState || (isBlocked && previousMessage != _programStatus.Message)))
        {
            // The user didn't ask for a title, so they don't need to hear that it's done.
            if (std::exchange(_claudeTitleRequested, false) && _reportedState == ProgramState::Done)
            {
                return;
            }
            ProgramNeedsAttention.raise(*this, nullptr);
        }
    }

    ProgramStatusInfo TerminalPaneContent::ProgramStatus() const
    {
        if (_isResult(_programStatus.State) && _control.IsProgramStatusAcknowledged())
        {
            // The result is old news. What's left is a program that's waiting for its next task, or nothing at all.
            ProgramStatusInfo status{};
            if (_programStatusActive)
            {
                status.State = ProgramState::Idle;
                status.App = _programStatus.App;
            }
            return status;
        }
        return _programStatus;
    }

    // Method Description:
    // - Returns true while there's a status from a program that's still around.
    bool TerminalPaneContent::IsProgramStatusActive() const noexcept
    {
        return _programStatusActive && _programStatus.State != ProgramState::None;
    }

    // Method Description:
    // - Call this when the user has seen the status. It doesn't raise ProgramStatusChanged.
    void TerminalPaneContent::AcknowledgeProgramStatus()
    {
        if (_isResult(_programStatus.State))
        {
            _control.AcknowledgeProgramStatus();
            _reportedState = ProgramStatus().State;
        }
    }

    void TerminalPaneContent::_controlReadOnlyChanged(const IInspectable&, const IInspectable&)
    {
        ReadOnlyChanged.raise(*this, nullptr);
    }
    void TerminalPaneContent::_controlFocusFollowMouseRequested(const IInspectable&, const IInspectable&)
    {
        FocusRequested.raise(*this, nullptr);
    }

    // Method Description:
    // - Called when our attached control is closed. Triggers listeners to our close
    //   event, if we're a leaf pane.
    // - If this was called, and we became a parent pane (due to work on another
    //   thread), this function will do nothing (allowing the control's new parent
    //   to handle the event instead).
    // Arguments:
    // - <none>
    // Return Value:
    // - <none>
    safe_void_coroutine TerminalPaneContent::_controlConnectionStateChangedHandler(const winrt::Windows::Foundation::IInspectable& sender,
                                                                                   const winrt::Windows::Foundation::IInspectable& args)
    {
        ConnectionStateChanged.raise(sender, args);
        auto newConnectionState = ConnectionState::Closed;
        if (const auto coreState = sender.try_as<ICoreState>())
        {
            newConnectionState = coreState.ConnectionState();
        }

        const auto previousConnectionState = std::exchange(_connectionState, newConnectionState);
        if (newConnectionState == ConnectionState::Connected && std::exchange(_claudeResumePending, false))
        {
            _control.RawWriteString(winrt::hstring{ L"claude --resume " + _claudeSessionToResume + L"\r" });
        }
        if (newConnectionState < ConnectionState::Closed)
        {
            // Pane doesn't care if the connection isn't entering a terminal state.
            co_return;
        }

        const auto weakThis = get_weak();
        co_await wil::resume_foreground(_control.Dispatcher());
        const auto strongThis = weakThis.get();
        if (!strongThis)
        {
            co_return;
        }

        // It's possible that this event handler started being executed, scheduled
        // on the UI thread, another child got created. So our control is
        // actually no longer _our_ control, and instead could be a descendant.
        //
        // When the control's new Pane takes ownership of the control, the new
        // parent will register its own event handler. That event handler will get
        // fired after this handler returns, and will properly cleanup state.

        if (previousConnectionState < ConnectionState::Connected && newConnectionState >= ConnectionState::Failed)
        {
            // A failure to complete the connection (before it has _connected_) is not covered by "closeOnExit".
            // This is to prevent a misconfiguration (closeOnExit: always, startingDirectory: garbage) resulting
            // in Terminal flashing open and immediately closed.
            co_return;
        }

        if (_profile)
        {
            const auto mode = _profile.CloseOnExit();

            if (
                // This one is obvious: If the user asked for "always" we do just that.
                (mode == CloseOnExitMode::Always) ||
                // Otherwise, and unless the user asked for the opposite of "always",
                // close the pane when the connection closed gracefully (not failed).
                (mode != CloseOnExitMode::Never && newConnectionState == ConnectionState::Closed) ||
                // However, defterm handoff can result in Windows Terminal randomly opening which may be annoying,
                // so by default we should at least always close the pane, even if the command failed.
                // See GH #13325 for discussion.
                (mode == CloseOnExitMode::Automatic && _isDefTermSession))
            {
                CloseRequested.raise(nullptr, nullptr);
            }
        }
    }

    // Method Description:
    // - Plays a warning note when triggered by the BEL control character,
    //   using the sound configured for the "Critical Stop" system event.`
    //   This matches the behavior of the Windows Console host.
    // - Will also flash the taskbar if the bellStyle setting for this profile
    //   has the 'visual' flag set
    // Arguments:
    // - <unused>
    void TerminalPaneContent::_controlWarningBellHandler(const winrt::Windows::Foundation::IInspectable& /*sender*/,
                                                         const winrt::Windows::Foundation::IInspectable& /*eventArgs*/)
    {
        if (_profile)
        {
            // We don't want to do anything if nothing is set, so check for that first
            if (static_cast<int>(_profile.BellStyle()) != 0)
            {
                if (WI_IsFlagSet(_profile.BellStyle(), winrt::Microsoft::Terminal::Settings::Model::BellStyle::Audible))
                {
                    // Audible is set, play the sound
                    auto sounds{ _profile.BellSound() };
                    if (sounds && sounds.Size() > 0)
                    {
                        winrt::hstring soundPath{ sounds.GetAt(rand() % sounds.Size()).Resolved() };
                        winrt::Windows::Foundation::Uri uri{ soundPath };
                        _playBellSound(uri);
                    }
                    else
                    {
                        const auto soundAlias = reinterpret_cast<LPCTSTR>(SND_ALIAS_SYSTEMHAND);
                        PlaySound(soundAlias, NULL, SND_ALIAS_ID | SND_ASYNC | SND_SENTRY);
                    }
                }

                if (WI_IsFlagSet(_profile.BellStyle(), winrt::Microsoft::Terminal::Settings::Model::BellStyle::Window))
                {
                    _control.BellLightOn();
                }

                // raise the event with the bool value corresponding to the taskbar flag
                BellRequested.raise(*this,
                                    *winrt::make_self<TerminalApp::implementation::BellEventArgs>(WI_IsFlagSet(_profile.BellStyle(), BellStyle::Taskbar)));
            }
        }
    }

    safe_void_coroutine TerminalPaneContent::_playBellSound(winrt::Windows::Foundation::Uri uri)
    {
        auto weakThis{ get_weak() };
        co_await wil::resume_foreground(_control.Dispatcher());
        if (auto pane{ weakThis.get() })
        {
            if (!_bellPlayerCreated)
            {
                // The MediaPlayer might not exist on Windows N SKU.
                try
                {
                    _bellPlayerCreated = true;
                    _bellPlayer = winrt::Windows::Media::Playback::MediaPlayer();
                    // GH#12258: The media keys (like play/pause) should have no effect on our bell sound.
                    _bellPlayer.CommandManager().IsEnabled(false);
                }
                CATCH_LOG();
            }
            if (_bellPlayer)
            {
                const auto source{ winrt::Windows::Media::Core::MediaSource::CreateFromUri(uri) };
                const auto item{ winrt::Windows::Media::Playback::MediaPlaybackItem(source) };
                _bellPlayer.Source(item);
                _bellPlayer.Play();
            }
        }
    }
    void TerminalPaneContent::_closeTerminalRequestedHandler(const winrt::Windows::Foundation::IInspectable& /*sender*/,
                                                             const winrt::Windows::Foundation::IInspectable& /*args*/)
    {
        CloseRequested.raise(nullptr, nullptr);
    }

    void TerminalPaneContent::_restartTerminalRequestedHandler(const winrt::Windows::Foundation::IInspectable& /*sender*/,
                                                               const winrt::Windows::Foundation::IInspectable& /*args*/)
    {
        RestartTerminalRequested.raise(*this, nullptr);
    }

    void TerminalPaneContent::UpdateSettings(const CascadiaSettings& settings)
    {
        // Reload our profile from the settings model to propagate bell mode, icon, and close on exit mode (anything that uses _profile).
        const auto profile{ settings.FindProfile(_profile.Guid()) };
        _profile = profile ? profile : settings.ProfileDefaults();

        if (const auto settings{ _cache->TryLookup(_profile) })
        {
            _control.UpdateControlSettings(settings->DefaultSettings(), settings->UnfocusedSettings());
        }
    }

    // Method Description:
    // - Should be called when this pane is created via a default terminal handoff
    // - Finalizes our configuration given the information that we have been
    //   created via default handoff
    void TerminalPaneContent::MarkAsDefterm()
    {
        _isDefTermSession = true;
    }

    winrt::Windows::UI::Xaml::Media::Brush TerminalPaneContent::BackgroundBrush()
    {
        return _control.BackgroundBrush();
    }

    float TerminalPaneContent::SnapDownToGrid(const TerminalApp::PaneSnapDirection direction, const float sizeToSnap)
    {
        return _control.SnapDimensionToGrid(direction == PaneSnapDirection::Width, sizeToSnap);
    }
    Windows::Foundation::Size TerminalPaneContent::GridUnitSize()
    {
        return _control.CharacterDimensions();
    }
}
