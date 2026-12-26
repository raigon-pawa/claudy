// Copyright (c) Microsoft Corporation.
// Licensed under the MIT license.

// The goose that lives in the status bar. It isn't the one from Claude Code's /buddy command, which only
// Claude Code itself can draw and which knows about a single session. This one watches all of them.

#pragma once

namespace ClaudeBuddy
{
    enum class Pose : size_t
    {
        Walk1,
        Walk2,
        Honk,
        Happy,
        Sad,
        Sleep,
        Count,
    };

    inline constexpr int Width = 18;
    inline constexpr int Height = 16;

    winrt::Windows::UI::Xaml::Controls::Canvas Draw(Pose pose);
}
