// Copyright (c) Microsoft Corporation.
// Licensed under the MIT license.

#pragma once
#include "TerminalPaneContent.g.h"
#include "BellEventArgs.g.h"
#include "BasicPaneEvents.h"
#include "ClaudeProcess.h"

namespace winrt::TerminalApp::implementation
{
    struct TerminalSettingsCache;

    struct BellEventArgs : public BellEventArgsT<BellEventArgs>
    {
    public:
        BellEventArgs(bool flashTaskbar) :
            FlashTaskbar(flashTaskbar) {}

        til::property<bool> FlashTaskbar;
    };

    struct TerminalPaneContent : TerminalPaneContentT<TerminalPaneContent>, BasicPaneEvents
    {
        TerminalPaneContent(const winrt::Microsoft::Terminal::Settings::Model::Profile& profile,
                            const std::shared_ptr<TerminalSettingsCache>& cache,
                            const winrt::Microsoft::Terminal::Control::TermControl& control);

        winrt::Windows::UI::Xaml::FrameworkElement GetRoot();
        winrt::Microsoft::Terminal::Control::TermControl GetTermControl();
        winrt::Windows::Foundation::Size MinimumSize();
        void Focus(winrt::Windows::UI::Xaml::FocusState reason = winrt::Windows::UI::Xaml::FocusState::Programmatic);
        void Close();

        winrt::Microsoft::Terminal::Settings::Model::INewContentArgs GetNewTerminalArgs(BuildStartupKind kind) const;

        void UpdateSettings(const winrt::Microsoft::Terminal::Settings::Model::CascadiaSettings& settings);

        void MarkAsDefterm();

        winrt::Microsoft::Terminal::Settings::Model::Profile GetProfile() const
        {
            return _profile;
        }

        winrt::hstring Title();
        uint64_t TaskbarState() { return _control.TaskbarState(); }
        uint64_t TaskbarProgress() { return _control.TaskbarProgress(); }
        bool ReadOnly() { return _control.ReadOnly(); }
        winrt::hstring Icon() const;
        Windows::Foundation::IReference<winrt::Windows::UI::Color> TabColor() const noexcept;
        winrt::Windows::UI::Xaml::Media::Brush BackgroundBrush();

        float SnapDownToGrid(const TerminalApp::PaneSnapDirection direction, const float sizeToSnap);
        Windows::Foundation::Size GridUnitSize();

        winrt::Microsoft::Terminal::Control::ProgramStatusInfo ProgramStatus() const;
        bool IsProgramStatusActive() const noexcept;
        void AcknowledgeProgramStatus();

        bool IsClaudeUntitled() const;
        bool UpdateClaudeProcess(const ClaudeProcess::Info& info, std::wstring_view title);
        bool TryRequestClaudeTitle();

        void SetClaudeProcess(const ClaudeProcess::Info& info);
        bool HasResumableClaude() const noexcept;
        void ResumeClaudeSession(const winrt::hstring& sessionId);
        bool IsUntouched() const;

        til::typed_event<> ProgramStatusChanged;
        til::typed_event<> ProgramNeedsAttention;
        til::typed_event<TerminalApp::TerminalPaneContent, winrt::Windows::Foundation::IInspectable> RestartTerminalRequested;

        // See BasicPaneEvents for most generic event definitions

    private:
        winrt::Microsoft::Terminal::Control::TermControl _control{ nullptr };
        winrt::Microsoft::Terminal::TerminalConnection::ConnectionState _connectionState{ winrt::Microsoft::Terminal::TerminalConnection::ConnectionState::NotConnected };
        winrt::Microsoft::Terminal::Settings::Model::Profile _profile{ nullptr };
        std::shared_ptr<TerminalSettingsCache> _cache{};
        bool _isDefTermSession{ false };

        // Copies of the control's properties, as of its last ProgramStatusChanged event (or our creation).
        winrt::Microsoft::Terminal::Control::ProgramStatusInfo _programStatus{};
        bool _programStatusActive{ false };
        // The State of our ProgramStatus() at that time, or since the user has seen it.
        winrt::Microsoft::Terminal::Control::ProgramState _reportedState{ winrt::Microsoft::Terminal::Control::ProgramState::None };

        // What we know about the Claude Code in this terminal. See UpdateClaudeProcess.
        bool _isClaudeRunning{ false };
        bool _isClaudeRemote{ false };
        bool _isClaudeLocal{ false }; // Its process is or was on this computer.
        std::wstring _claudeSessionId;
        ClaudeProcess::Info _claudeProcess;
        std::wstring _claudeSessionToResume; // Until we've seen that session.
        bool _claudeResumePending{ false }; // The shell doesn't know yet.
        bool _hasUserInput{ false };
        std::wstring _claudeTitledSessionId; // The one that was already asked for a title.
        winrt::hstring _claudeTitle;
        bool _claudeTitleRequested{ false }; // And it isn't done with that yet.
        std::optional<std::chrono::steady_clock::time_point> _claudeUntitledSince;

        winrt::Windows::Media::Playback::MediaPlayer _bellPlayer{ nullptr };
        bool _bellPlayerCreated{ false };

        struct ControlEventTokens
        {
            winrt::Microsoft::Terminal::Control::TermControl::ConnectionStateChanged_revoker _ConnectionStateChanged;
            winrt::Microsoft::Terminal::Control::TermControl::WarningBell_revoker _WarningBell;
            winrt::Microsoft::Terminal::Control::TermControl::CloseTerminalRequested_revoker _CloseTerminalRequested;
            winrt::Microsoft::Terminal::Control::TermControl::RestartTerminalRequested_revoker _RestartTerminalRequested;

            winrt::Microsoft::Terminal::Control::TermControl::TitleChanged_revoker _TitleChanged;
            winrt::Microsoft::Terminal::Control::TermControl::TabColorChanged_revoker _TabColorChanged;
            winrt::Microsoft::Terminal::Control::TermControl::SetTaskbarProgress_revoker _SetTaskbarProgress;
            winrt::Microsoft::Terminal::Control::TermControl::ProgramStatusChanged_revoker _ProgramStatusChanged;
            winrt::Microsoft::Terminal::Control::TermControl::ReadOnlyChanged_revoker _ReadOnlyChanged;
            winrt::Microsoft::Terminal::Control::TermControl::FocusFollowMouseRequested_revoker _FocusFollowMouseRequested;

            winrt::Microsoft::Terminal::Control::TermControl::CharSent_revoker _CharSent;
            winrt::Microsoft::Terminal::Control::TermControl::KeySent_revoker _KeySent;
            winrt::Microsoft::Terminal::Control::TermControl::StringSent_revoker _StringSent;

        } _controlEvents;
        void _setupControlEvents();
        void _removeControlEvents();
        void _addClaudeSession(const winrt::Microsoft::Terminal::Settings::Model::NewTerminalArgs& args) const;

        safe_void_coroutine _playBellSound(winrt::Windows::Foundation::Uri uri);

        safe_void_coroutine _controlConnectionStateChangedHandler(const winrt::Windows::Foundation::IInspectable& sender, const winrt::Windows::Foundation::IInspectable& /*args*/);
        void _controlWarningBellHandler(const winrt::Windows::Foundation::IInspectable& sender,
                                        const winrt::Windows::Foundation::IInspectable& e);
        void _controlReadOnlyChangedHandler(const winrt::Windows::Foundation::IInspectable& sender, const winrt::Windows::Foundation::IInspectable& e);

        void _controlTitleChanged(const winrt::Windows::Foundation::IInspectable& sender, const winrt::Windows::Foundation::IInspectable& args);
        void _controlTabColorChanged(const winrt::Windows::Foundation::IInspectable& sender, const winrt::Windows::Foundation::IInspectable& args);
        void _controlSetTaskbarProgress(const winrt::Windows::Foundation::IInspectable& sender, const winrt::Windows::Foundation::IInspectable& args);
        void _controlProgramStatusChanged(const winrt::Windows::Foundation::IInspectable& sender, const winrt::Windows::Foundation::IInspectable& args);
        void _controlReadOnlyChanged(const winrt::Windows::Foundation::IInspectable& sender, const winrt::Windows::Foundation::IInspectable& args);
        void _controlFocusFollowMouseRequested(const winrt::Windows::Foundation::IInspectable& sender, const winrt::Windows::Foundation::IInspectable& args);

        void _closeTerminalRequestedHandler(const winrt::Windows::Foundation::IInspectable& sender, const winrt::Windows::Foundation::IInspectable& /*args*/);
        void _restartTerminalRequestedHandler(const winrt::Windows::Foundation::IInspectable& sender, const winrt::Windows::Foundation::IInspectable& /*args*/);
    };
}
