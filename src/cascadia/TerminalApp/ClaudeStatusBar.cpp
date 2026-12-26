// Copyright (c) Microsoft Corporation.
// Licensed under the MIT license.

#include "pch.h"
#include "ClaudeStatusBar.h"

#include "ClaudeStatusBar.g.cpp"

using namespace winrt::Microsoft::Terminal::Control;
using namespace winrt::Windows::UI::Xaml;
using namespace winrt::Windows::UI::Xaml::Automation;
using namespace winrt::Windows::UI::Xaml::Automation::Peers;
using namespace winrt::Windows::UI::Xaml::Controls;

namespace winrt
{
    using IInspectable = Windows::Foundation::IInspectable;
}

namespace winrt::TerminalApp::implementation
{
    static constexpr size_t MaxDirectoryLength = 400;
    static constexpr size_t MaxBranchLength = 100;
    static constexpr size_t MaxMessageLength = 200;

    static Visibility _visibleIf(const bool visible) noexcept
    {
        return visible ? Visibility::Visible : Visibility::Collapsed;
    }

    // Returns the last folders of the given path, because they say more than the first ones.
    static std::wstring _shortenPath(const std::wstring& path, const size_t maxLength)
    {
        static constexpr std::wstring_view separators{ L"\\/" };

        if (path.size() <= maxLength)
        {
            return path;
        }

        auto separator = path.find_first_of(separators, path.size() - maxLength);
        if (separator == std::wstring::npos || separator + 1 == path.size())
        {
            // Not even the last folder fits. The TextBlock will trim it.
            separator = path.find_last_of(separators, path.size() - 2);
        }
        return separator == std::wstring::npos ? path : L"\x2026" + path.substr(separator);
    }

    ClaudeStatusBar::ClaudeStatusBar()
    {
        InitializeComponent();
    }

    // Method Description:
    // - Makes untrusted text presentable: Removes control characters and those
    //   that change the direction of the text, and limits its length.
    std::wstring ClaudeStatusBar::PlainText(const std::wstring_view text, const size_t maxLength)
    {
        std::wstring result;
        for (const auto ch : text)
        {
            // These are the same characters that ProgramStatus::DisplayText removes from status messages.
            if (ch < 0x20 || (ch >= 0x7f && ch <= 0x9f) || ch == 0x2028 || ch == 0x2029 ||
                ch == 0x061c || ch == 0x200e || ch == 0x200f ||
                (ch >= 0x202a && ch <= 0x202e) || (ch >= 0x2066 && ch <= 0x2069))
            {
                continue;
            }
            if (result.size() >= maxLength)
            {
                if (!result.empty() && IS_HIGH_SURROGATE(result.back()))
                {
                    result.pop_back();
                }
                result.push_back(L'\x2026');
                break;
            }
            result.push_back(ch);
        }
        return result;
    }

    // Method Description:
    // - Gets a text for the given status, like "Working: Fixing the tests",
    //   or an empty string if there's nothing to show.
    winrt::hstring ClaudeStatusBar::Describe(const ProgramStatusInfo& status)
    {
        winrt::hstring state;
        switch (status.State)
        {
        case ProgramState::Idle:
            state = RS_(L"ClaudeStatus_Idle");
            break;
        case ProgramState::Working:
            state = status.Progress == 0 ? RS_(L"ClaudeStatus_Working") :
                                           winrt::hstring{ RS_fmt(L"ClaudeStatusBar_WorkingProgress", status.Progress) };
            break;
        case ProgramState::Blocked:
            state = RS_(L"ClaudeStatus_Blocked");
            break;
        case ProgramState::Done:
            state = RS_(L"ClaudeStatus_Done");
            break;
        case ProgramState::Error:
            state = RS_(L"ClaudeStatus_Error");
            break;
        default:
            return {};
        }

        const auto message = PlainText(status.Message, MaxMessageLength);
        return message.empty() ? state : winrt::hstring{ RS_fmt(L"ClaudeStatus_WithMessage", state, message) };
    }

    void ClaudeStatusBar::UpdateDirectory(const winrt::hstring& directory)
    {
        if (_directory == directory)
        {
            return;
        }
        _directory = directory;

        const winrt::hstring text{ PlainText(directory, MaxDirectoryLength) };
        const winrt::hstring description{ RS_fmt(L"ClaudeStatusBar_Directory", text) };
        _showDirectory();
        AutomationProperties::SetName(DirectoryText(), description);
        ToolTipService::SetToolTip(DirectoryText(), winrt::box_value(description));
        DirectoryPanel().Visibility(_visibleIf(!text.empty()));
    }

    // Method Description:
    // - Shows as much of the directory as there's room for.
    void ClaudeStatusBar::_showDirectory()
    {
        // This is only an estimate: A character is about 6 pixels wide, and
        // the other half of the space is for the branch and the buttons.
        const auto hasStatus = StatusPanel().Visibility() == Visibility::Visible;
        const auto maxLength = std::max(16.0, RootGrid().ActualWidth() / (hasStatus ? 20.0 : 12.0));
        DirectoryText().Text(_shortenPath(PlainText(_directory, MaxDirectoryLength), gsl::narrow_cast<size_t>(maxLength)));
    }

    void ClaudeStatusBar::_sizeChanged(const winrt::IInspectable& /*sender*/, const SizeChangedEventArgs& args)
    {
        if (args.PreviousSize().Width != args.NewSize().Width)
        {
            _showDirectory();
        }
    }

    void ClaudeStatusBar::UpdateBranch(const winrt::hstring& branch)
    {
        if (_branch == branch)
        {
            return;
        }
        _branch = branch;

        const winrt::hstring text{ PlainText(branch, MaxBranchLength) };
        const winrt::hstring description{ RS_fmt(L"ClaudeStatusBar_Branch", text) };
        BranchText().Text(text);
        AutomationProperties::SetName(BranchText(), description);
        ToolTipService::SetToolTip(BranchText(), winrt::box_value(description));
        BranchPanel().Visibility(_visibleIf(!text.empty()));
    }

    // Method Description:
    // - Shows the status of the active Claude.
    void ClaudeStatusBar::UpdateStatus(const ProgramStatusInfo& status)
    {
        if (_status == status)
        {
            return;
        }
        const auto stateChanged = _status.State != status.State;
        _status = status;

        WorkingIcon().Visibility(_visibleIf(status.State == ProgramState::Working));
        BlockedIcon().Visibility(_visibleIf(status.State == ProgramState::Blocked));
        DoneIcon().Visibility(_visibleIf(status.State == ProgramState::Done));
        ErrorIcon().Visibility(_visibleIf(status.State == ProgramState::Error));

        const auto text = Describe(status);
        StatusText().Text(text);
        ToolTipService::SetToolTip(StatusText(), winrt::box_value(text));
        StatusPanel().Visibility(_visibleIf(!text.empty()));
        StatusColumn().Width(text.empty() ? GridLengthHelper::Auto() : GridLengthHelper::FromValueAndType(1, GridUnitType::Star));
        _showDirectory();

        // Let screen readers know, but only if it's something that the user may want to react to.
        if (stateChanged && (status.State == ProgramState::Blocked || status.State == ProgramState::Done || status.State == ProgramState::Error))
        {
            if (const auto peer = FrameworkElementAutomationPeer::FromElement(StatusText()))
            {
                peer.RaiseAutomationEvent(AutomationEvents::LiveRegionChanged);
            }
        }
    }

    // Method Description:
    // - Shows how many tabs have a Claude in them that's working or that's waiting for the user.
    void ClaudeStatusBar::UpdateCounts(const uint32_t working, const uint32_t waiting)
    {
        if (_working != working)
        {
            _working = working;
            WorkingButton().Content(winrt::box_value(winrt::hstring{ RS_fmt(L"ClaudeStatusBar_WorkingCount", working) }));
            WorkingButton().Visibility(_visibleIf(working != 0));
        }
        if (_waiting != waiting)
        {
            _waiting = waiting;
            WaitingButton().Content(winrt::box_value(winrt::hstring{ RS_fmt(L"ClaudeStatusBar_WaitingCount", waiting) }));
            WaitingButton().Visibility(_visibleIf(waiting != 0));
        }
    }

    // Method Description:
    // - Shows or hides the goose, and lets it react to what's going on.
    void ClaudeStatusBar::UpdateBuddy(const bool visible, const ProgramState mood)
    {
        BuddyButton().Visibility(_visibleIf(visible));
        if (!visible)
        {
            _buddyTimer.Stop();
            return;
        }

        if (_buddyPoses.empty())
        {
            for (size_t i = 0; i < static_cast<size_t>(ClaudeBuddy::Pose::Count); ++i)
            {
                _buddyPoses.emplace_back(ClaudeBuddy::Draw(static_cast<ClaudeBuddy::Pose>(i)));
                BuddyPoses().Children().Append(_buddyPoses.back());
            }
            _buddyTimer.Interval(std::chrono::milliseconds{ 450 });
            _buddyTimer.Tick([weakThis = get_weak()](auto&&, auto&&) {
                if (const auto self = weakThis.get())
                {
                    ++self->_buddyFrame;
                    self->_buddyHonks -= self->_buddyHonks != 0;
                    self->_animateBuddy();
                }
            });
        }
        else if (_buddyMood == mood)
        {
            return;
        }
        _buddyMood = mood;

        winrt::hstring description;
        switch (mood)
        {
        case ProgramState::Blocked:
            description = RS_(L"ClaudeBuddy_Blocked");
            break;
        case ProgramState::Error:
            description = RS_(L"ClaudeBuddy_Error");
            break;
        case ProgramState::Working:
            description = RS_(L"ClaudeBuddy_Working");
            break;
        case ProgramState::Done:
            description = RS_(L"ClaudeBuddy_Done");
            break;
        default:
            description = RS_(L"ClaudeBuddy_Asleep");
            break;
        }
        AutomationProperties::SetName(BuddyButton(), description);
        ToolTipService::SetToolTip(BuddyButton(), winrt::box_value(description));
        _animateBuddy();
    }

    // Method Description:
    // - Shows the current frame, and makes sure that the timer only runs if there's another one.
    void ClaudeStatusBar::_animateBuddy()
    {
        using ClaudeBuddy::Pose;

        const auto second = (_buddyFrame & 1) != 0;
        auto isMoving = true;

        if (_buddyHonks != 0 || _buddyMood == ProgramState::Blocked)
        {
            _showBuddy(second ? Pose::Honk : Pose::Walk2, second);
        }
        else if (_buddyMood == ProgramState::Working)
        {
            _showBuddy(second ? Pose::Walk2 : Pose::Walk1, false);
        }
        else
        {
            isMoving = false;
            _showBuddy(_buddyMood == ProgramState::Done  ? Pose::Happy :
                       _buddyMood == ProgramState::Error ? Pose::Sad :
                                                           Pose::Sleep,
                       false);
        }

        // Some people turn off the animations in Windows. A goose that stands still tells them the same.
        if (isMoving && !Windows::UI::ViewManagement::UISettings{}.AnimationsEnabled())
        {
            isMoving = false;
            _buddyHonks = 0;
            _showBuddy(_buddyMood == ProgramState::Blocked ? Pose::Honk : Pose::Walk1, false);
        }

        if (!isMoving)
        {
            _buddyTimer.Stop();
        }
        else if (!_buddyTimer.IsEnabled())
        {
            _buddyTimer.Start();
        }
    }

    void ClaudeStatusBar::_showBuddy(const ClaudeBuddy::Pose pose, const bool hop)
    {
        for (size_t i = 0; i < _buddyPoses.size(); ++i)
        {
            til::at(_buddyPoses, i).Visibility(_visibleIf(i == static_cast<size_t>(pose)));
        }
        BuddyPoses().Margin(ThicknessHelper::FromLengths(0, hop ? 0 : 2, 0, hop ? 2 : 0));
    }

    // Method Description:
    // - Brings the user to the tab that the goose is excited about. If there's none, it just honks.
    void ClaudeStatusBar::_buddyClick(const winrt::IInspectable& /*sender*/, const RoutedEventArgs& /*args*/)
    {
        if (_buddyMood == ProgramState::Blocked)
        {
            NextWaitingRequested.raise(*this, nullptr);
        }
        else if (_buddyMood == ProgramState::Working)
        {
            NextWorkingRequested.raise(*this, nullptr);
        }
        else
        {
            _buddyFrame = 1;
            _buddyHonks = 4;
            _animateBuddy();
        }
    }

    // Method Description:
    // - Sets the background and picks the theme (= the text colors) that's readable on it.
    void ClaudeStatusBar::UpdateColors(const Media::Brush& background, const ElementTheme& theme)
    {
        if (background)
        {
            RootGrid().Background(background);
        }
        else
        {
            // This brings back the background from the style in ClaudeStatusBar.xaml.
            RootGrid().ClearValue(Panel::BackgroundProperty());
        }
        RequestedTheme(theme);
    }

    void ClaudeStatusBar::_workingClick(const winrt::IInspectable& /*sender*/, const RoutedEventArgs& /*args*/)
    {
        NextWorkingRequested.raise(*this, nullptr);
    }

    void ClaudeStatusBar::_waitingClick(const winrt::IInspectable& /*sender*/, const RoutedEventArgs& /*args*/)
    {
        NextWaitingRequested.raise(*this, nullptr);
    }
}
