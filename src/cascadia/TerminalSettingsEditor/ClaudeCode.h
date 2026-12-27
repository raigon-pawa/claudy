// Copyright (c) Microsoft Corporation.
// Licensed under the MIT license.

#pragma once

#include "ClaudeCode.g.h"
#include "ClaudeCodeViewModel.g.h"
#include "ViewModelHelpers.h"
#include "Utils.h"

namespace winrt::Microsoft::Terminal::Settings::Editor::implementation
{
    struct ClaudeCodeViewModel : ClaudeCodeViewModelT<ClaudeCodeViewModel>, ViewModelHelper<ClaudeCodeViewModel>
    {
    public:
        ClaudeCodeViewModel(Model::CascadiaSettings settings);

        // DON'T YOU DARE ADD A `WINRT_CALLBACK(PropertyChanged` TO A CLASS DERIVED FROM ViewModelHelper. Do this instead:
        using ViewModelHelper<ClaudeCodeViewModel>::PropertyChanged;

        PERMANENT_OBSERVABLE_PROJECTED_SETTING(_settings.GlobalSettings(), ShowClaudeSidebar);
        PERMANENT_OBSERVABLE_PROJECTED_SETTING(_settings.GlobalSettings(), ShowStatusBar);
        PERMANENT_OBSERVABLE_PROJECTED_SETTING(_settings.GlobalSettings(), ShowBuddy);
        PERMANENT_OBSERVABLE_PROJECTED_SETTING(_settings.GlobalSettings(), ClaudeRequestTitles);
        PERMANENT_OBSERVABLE_PROJECTED_SETTING(_settings.GlobalSettings(), RememberClosedTabs);
        GETSET_BINDABLE_ENUM_SETTING(ClaudeNotifications, Model::ClaudeNotificationStyle, _settings.GlobalSettings().ClaudeNotifications);

    private:
        Model::CascadiaSettings _settings;
    };

    struct ClaudeCode : public HasScrollViewer<ClaudeCode>, ClaudeCodeT<ClaudeCode>
    {
        ClaudeCode();

        void OnNavigatedTo(const winrt::Windows::UI::Xaml::Navigation::NavigationEventArgs& e);

        til::property_changed_event PropertyChanged;
        WINRT_OBSERVABLE_PROPERTY(Editor::ClaudeCodeViewModel, ViewModel, PropertyChanged.raise, nullptr);
    };
}

namespace winrt::Microsoft::Terminal::Settings::Editor::factory_implementation
{
    BASIC_FACTORY(ClaudeCode);
    BASIC_FACTORY(ClaudeCodeViewModel);
}
