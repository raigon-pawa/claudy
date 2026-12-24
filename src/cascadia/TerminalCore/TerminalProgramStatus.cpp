// Copyright (c) Microsoft Corporation.
// Licensed under the MIT license.

#include "pch.h"
#include "Terminal.hpp"

using namespace Microsoft::Terminal::Core;
using namespace Microsoft::Console::VirtualTerminal;

// This file connects the Program Status Protocol (OSC 7501) to its record store.
// Methods that are called by AdaptDispatch run in stream order, under the terminal lock.

ProgramStatus::Snapshot Terminal::GetProgramStatusSnapshot() const
{
    const auto lock = LockForReading();
    return _programStatus.GetSnapshot();
}

// Method Description:
// - Drops everything but results. Call this after the connection has delivered its final output.
void Terminal::ProgramStatusProcessExited()
{
    const auto lock = LockForWriting();
    if (_programStatus.ProcessExited())
    {
        _notifyProgramStatusChanged();
    }
}

void Terminal::ProgramStatusChangedCallback(std::function<void()> pfn) noexcept
{
    _pfnProgramStatusChanged.swap(pfn);
}

void Terminal::EnableProgramStatus(const bool enabled) noexcept
{
    _programStatusEnabled = enabled;
}

// Method Description:
// - If this returns false, queries aren't answered and reports are ignored.
bool Terminal::SupportsProgramStatus() const noexcept
{
    return _programStatusEnabled;
}

void Terminal::ApplyProgramStatus(const ProgramStatus::Command& command)
{
    _assertLocked();
    if (_programStatus.Apply(command))
    {
        _notifyProgramStatusChanged();
    }
}

// Method Description:
// - A new shell prompt (OSC 133;A) means that whatever was running before is gone,
//   even if it was killed and had no chance to clear its status.
void Terminal::ProgramStatusPromptStarted()
{
    _assertLocked();
    if (_programStatus.PromptStarted())
    {
        _notifyProgramStatusChanged();
    }
}

void Terminal::ResetProgramStatus()
{
    _assertLocked();
    if (_programStatus.Reset())
    {
        _notifyProgramStatusChanged();
    }
}

void Terminal::_notifyProgramStatusChanged() const
{
    if (_pfnProgramStatusChanged)
    {
        _pfnProgramStatusChanged();
    }
}
