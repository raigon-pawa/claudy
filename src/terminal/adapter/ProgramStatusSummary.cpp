// Copyright (c) Microsoft Corporation.
// Licensed under the MIT license.

#include "ProgramStatusSummary.hpp"

#include <algorithm>

using namespace Microsoft::Console::VirtualTerminal::ProgramStatus;

namespace
{
    bool isActive(const Record& record) noexcept
    {
        return record.state == State::Working || record.state == State::Blocked;
    }

    // Ongoing work matters more than anything that has finished. An idle program is the least interesting:
    // It must not hide the result of one of its tasks, or that result would first show up when the program exits.
    int priority(const Record& record) noexcept
    {
        switch (record.state)
        {
        case State::Blocked:
            return 5;
        case State::Working:
            return 4;
        case State::Error:
            return 3;
        case State::Done:
            return 2;
        default:
            return 1;
        }
    }
}

// The parser already rejects control characters, but this function makes no assumptions about its input.
// It removes the bidirectional formatting characters, since they could be used to make the
// text or the UI around it read differently. Joiners and natural right-to-left text are kept.
std::wstring Microsoft::Console::VirtualTerminal::ProgramStatus::DisplayText(const std::wstring_view text)
{
    std::wstring result;
    result.reserve(text.size());
    for (const auto ch : text)
    {
        if (ch >= 0x20 && !(ch >= 0x7f && ch <= 0x9f) && ch != 0x2028 && ch != 0x2029 &&
            ch != 0x061c && ch != 0x200e && ch != 0x200f &&
            !(ch >= 0x202a && ch <= 0x202e) && !(ch >= 0x2066 && ch <= 0x2069))
        {
            result.push_back(ch);
        }
    }
    return result;
}

Summary Microsoft::Console::VirtualTerminal::ProgramStatus::Summarize(const Snapshot& snapshot)
{
    Summary summary;

    // The records are sorted by ID and max_element returns the first of equals.
    // This keeps the choice stable while multiple tasks are reporting, and
    // prefers the root record (it has no ID), which speaks for the entire program.
    const auto current = std::max_element(snapshot.records.begin(), snapshot.records.end(), [](const auto& a, const auto& b) {
        return priority(a) < priority(b);
    });
    if (current == snapshot.records.end())
    {
        return summary;
    }

    summary.state = current->state;
    summary.revision = current->revision;
    if (current->progress && std::count_if(snapshot.records.begin(), snapshot.records.end(), isActive) == 1)
    {
        summary.progress = *current->progress;
    }
    if (current->effectiveApp)
    {
        // The parser only accepts ASCII here.
        summary.app.assign(current->effectiveApp->begin(), current->effectiveApp->end());
    }
    if (current->message)
    {
        summary.message = DisplayText(*current->message);
    }
    if (summary.message.empty() && current->title)
    {
        summary.message = DisplayText(*current->title);
    }
    return summary;
}
