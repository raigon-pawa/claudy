// Copyright (c) Microsoft Corporation.
// Licensed under the MIT license.

#pragma once

#include "ProgramStatus.hpp"

// ProgramStatus.hpp keeps every record that the programs in a terminal reported.
// This reduces them to the single status that the UI shows for that terminal.
namespace Microsoft::Console::VirtualTerminal::ProgramStatus
{
    struct Summary
    {
        std::optional<State> state; // Empty if there are no records.
        uint32_t progress = 0; // 0-100. 0 if there's no unambiguous progress.
        std::wstring app;
        std::wstring message;
        // Changes whenever the record's content does, so that a Done which follows
        // another Done can be told apart from a repeated report.
        uint64_t revision = 0;

        bool operator==(const Summary&) const = default;
    };

    [[nodiscard]] std::wstring DisplayText(std::wstring_view text);
    [[nodiscard]] Summary Summarize(const Snapshot& snapshot);
}
