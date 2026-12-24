/*++
Copyright (c) Microsoft Corporation
Licensed under the MIT license.

Module Name:
- ClaudeCodeGenerator

Abstract:
- This is the dynamic profile generator for Claude Code. It looks for the native
  claude.exe in the places its installers use and, if there is one, creates a
  profile to launch it. It never runs claude.exe to do so.

--*/

#pragma once

#include "IDynamicProfileGenerator.h"

namespace winrt::Microsoft::Terminal::Settings::Model
{
    class ClaudeCodeGenerator final : public IDynamicProfileGenerator
    {
    public:
        // The GUID of the generated profile is derived from this name.
        // Changing it disconnects the profile from the user's settings.
        static constexpr std::wstring_view ProfileName{ L"Claude Code" };

        std::wstring_view GetNamespace() const noexcept override;
        std::wstring_view GetDisplayName() const noexcept override;
        std::wstring_view GetIcon() const noexcept override;
        void GenerateProfiles(std::vector<winrt::com_ptr<implementation::Profile>>& profiles) const override;
    };
};
