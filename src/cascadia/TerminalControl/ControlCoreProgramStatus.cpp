// Copyright (c) Microsoft Corporation.
// Licensed under the MIT license.

#include "pch.h"
#include "ControlCore.h"

namespace PS = ::Microsoft::Console::VirtualTerminal::ProgramStatus;

// This file contains the parts of ControlCore that deal with the Program Status Protocol (OSC 7501).
namespace winrt::Microsoft::Terminal::Control::implementation
{
    static Control::ProgramState programStateFromSummary(const PS::Summary& summary) noexcept
    {
        if (!summary.state)
        {
            return ProgramState::None;
        }
        switch (*summary.state)
        {
        case PS::State::Working:
            return ProgramState::Working;
        case PS::State::Blocked:
            return ProgramState::Blocked;
        case PS::State::Done:
            return ProgramState::Done;
        case PS::State::Error:
            return ProgramState::Error;
        default:
            return ProgramState::Idle;
        }
    }

    // Method Description:
    // - Gets the most important status that the programs in this terminal have reported.
    // - Done and Error persist until they're replaced, cleared or the connection is replaced.
    //   It's up to the UI to remember whether the user has seen them.
    Control::ProgramStatusInfo ControlCore::ProgramStatus() const
    {
        const auto summary = PS::Summarize(_terminal->GetProgramStatusSnapshot());
        return {
            programStateFromSummary(summary),
            summary.progress,
            hstring{ summary.app },
            hstring{ summary.message },
        };
    }

    // Method Description:
    // - Returns true from a program's first report, until it clears its status, a new shell
    //   prompt appears or the connection ends. ProgramStatus() may return a Done or Error for longer.
    bool ControlCore::IsProgramStatusActive() const
    {
        return _terminal->GetProgramStatusSnapshot().nativeLeaseActive;
    }

    // Method Description:
    // - These two must only be called on the UI thread.
    bool ControlCore::IsProgramStatusAcknowledged() const
    {
        return _programStatusAcknowledged;
    }

    void ControlCore::AcknowledgeProgramStatus()
    {
        _programStatusAcknowledged = true;
    }

    // Method Description:
    // - Keeps track of whether there may be an unfinished prompt in the program's input field. We can't
    //   look into it, so any input counts as one, until enter is pressed while the program is waiting for it.
    // Arguments:
    // - isEnter: true if the input was just the enter key, or some text that ends with it.
    void ControlCore::_userInputSent(const bool isEnter)
    {
        ++_userInputCount;
        _isPromptEmpty = false;

        // While the program is busy, enter may also answer a question or queue up a
        // command that opens a menu. And after a backslash it only adds another line.
        const auto state = ProgramStatus().State;
        _promptSubmitted = isEnter && !_afterBackslash && state != ProgramState::Working && state != ProgramState::Blocked;
        _afterBackslash = false;
    }

    bool ControlCore::IsPromptEmpty() const noexcept
    {
        return _isPromptEmpty && !_isReadOnly;
    }

    // Method Description:
    // - Sends a command to the program in this terminal on behalf of the UI. It must not end up in the
    //   middle of what the user is writing, which is why this does nothing unless IsPromptEmpty.
    // Return Value:
    // - true if the command was typed.
    bool ControlCore::TrySubmitCommand(const winrt::hstring& command)
    {
        if (!IsPromptEmpty() || _IsClosing() || command.empty())
        {
            return false;
        }
        _isPromptEmpty = false;
        _writeInput(command);

        // If it all came at once, it'd look like pasted text, in which enter is just a line break.
        if (!_submitTimer)
        {
            _submitTimer = _dispatcher.CreateTimer();
            _submitTimer.Interval(std::chrono::milliseconds{ 150 });
            _submitTimer.IsRepeating(false);
        }
        _submitTimerRevoker = _submitTimer.Tick(winrt::auto_revoke, [weakThis = get_weak(), inputCount = _userInputCount](auto&&, auto&&) {
            // If the user started to type in the meantime, then it's up to them.
            if (const auto self = weakThis.get(); self && !self->_IsClosing() && self->_userInputCount == inputCount)
            {
                self->_writeInput(L"\r");
            }
        });
        _submitTimer.Start();
        return true;
    }

    // Method Description:
    // - Called whenever we're attached to a (new) UI thread. What we've published so far is
    //   kept, so that moving a terminal to another window doesn't look like a new status.
    void ControlCore::_setupProgramStatusNotifier()
    {
        _programStatusNotifier.store(std::make_shared<ThrottledFunc<>>(
            _dispatcher,
            til::throttled_func_options{
                .delay = std::chrono::milliseconds{ 200 },
                .trailing = true,
            },
            [weakThis = get_weak()]() {
                if (const auto self = weakThis.get(); self && !self->_IsClosing())
                {
                    self->_raiseProgramStatusChanged();
                }
            }));
    }

    // Method Description:
    // - The Terminal calls this while it's locked, usually on the connection's output thread.
    //   As such, this must neither block nor take any other lock.
    void ControlCore::_queueProgramStatusChanged() const
    {
        if (const auto notifier = _programStatusNotifier.load())
        {
            notifier->Run();
        }
    }

    // Method Description:
    // - Runs on the UI thread. Programs may repeat their reports as a sort of heartbeat.
    //   Those don't raise an event, because the UI may have already dismissed that status.
    void ControlCore::_raiseProgramStatusChanged()
    {
        const auto snapshot = _terminal->GetProgramStatusSnapshot();
        auto summary = PS::Summarize(snapshot);
        if (_publishedProgramStatus != summary || _publishedProgramStatusActive != snapshot.nativeLeaseActive)
        {
            // If all that happened is that the program is gone now, then a result that the user has seen stays seen.
            if (snapshot.nativeLeaseActive || _publishedProgramStatus != summary)
            {
                _programStatusAcknowledged = false;
            }

            const auto isBusy = [](const PS::Summary& s) { return s.state == PS::State::Working || s.state == PS::State::Blocked; };
            const auto isReady = [](const PS::Summary& s) { return s.state == PS::State::Done || s.state == PS::State::Idle; };
            if (isBusy(_publishedProgramStatus) && isReady(summary) && snapshot.nativeLeaseActive)
            {
                _isPromptEmpty = _promptSubmitted && !_promptMayBeStashed;
            }
            else if (!isReady(summary) || !snapshot.nativeLeaseActive)
            {
                _isPromptEmpty = false;
            }

            _publishedProgramStatus = std::move(summary);
            _publishedProgramStatusActive = snapshot.nativeLeaseActive;
            ProgramStatusChanged.raise(*this, nullptr);
        }
    }
}
