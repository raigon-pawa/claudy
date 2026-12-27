// Copyright (c) Microsoft Corporation.
// Licensed under the MIT license.

#include "pch.h"

#include "../TerminalSettingsModel/ActionAndArgs.h"
#include "../TerminalSettingsModel/ActionMap.h"
#include "../TerminalSettingsModel/ApplicationState.h"
#include "../TerminalSettingsModel/CascadiaSettings.h"
#include "../TerminalSettingsModel/ClaudeCodeGenerator.h"
#include "../TerminalSettingsModel/DynamicProfileUtils.h"
#include "../TerminalSettingsModel/resource.h"
#include "JsonTestClass.h"
#include "TestUtils.h"

using namespace Microsoft::Console;
using namespace WEX::Logging;
using namespace WEX::TestExecution;
using namespace WEX::Common;
using namespace winrt::Microsoft::Terminal::Settings::Model;
using namespace winrt::Microsoft::Terminal::Control;
using VirtualKeyModifiers = winrt::Windows::System::VirtualKeyModifiers;

namespace SettingsModelUnitTests
{
    // These tests cover the things that Claudy adds to the settings model and its defaults.
    class ClaudyTests : public JsonTestClass
    {
        TEST_CLASS(ClaudyTests);

        TEST_METHOD(ActionNames);
        TEST_METHOD(DefaultKeyBindings);
        TEST_METHOD(Layouts);
        TEST_METHOD(ShowStatusBarSetting);
        TEST_METHOD(ShowClaudeSidebarSetting);
        TEST_METHOD(ClaudeNotificationsSetting);
        TEST_METHOD(ClaudeRequestTitlesSetting);
        TEST_METHOD(RememberClosedTabsSetting);
        TEST_METHOD(SavedTabGroups);
        TEST_METHOD(SavedTabGroupJson);
        TEST_METHOD(ShowBuddySetting);
        TEST_METHOD(DefaultTheme);
        TEST_METHOD(ColorSchemes);
        TEST_METHOD(StaticProfiles);
        TEST_METHOD(FirstRunSettings);
        TEST_METHOD(ClaudeCodeProfileIdentity);
        TEST_METHOD(AppendedCommandLine);

        static winrt::com_ptr<implementation::CascadiaSettings> _load(const std::string_view& userJson)
        {
            return winrt::make_self<implementation::CascadiaSettings>(userJson, implementation::LoadStringResource(IDR_DEFAULTS));
        }

        static Profile _findProfile(const winrt::com_ptr<implementation::CascadiaSettings>& settings, const std::wstring_view& name)
        {
            for (const auto& profile : settings->AllProfiles())
            {
                if (profile.Name() == name)
                {
                    return profile;
                }
            }
            return nullptr;
        }

        // WCAG 2 contrast ratio
        static double _contrast(const winrt::Microsoft::Terminal::Core::Color& a, const winrt::Microsoft::Terminal::Core::Color& b)
        {
            static constexpr auto linear = [](const uint8_t value) {
                const auto v = value / 255.0;
                return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
            };
            static constexpr auto luminance = [](const winrt::Microsoft::Terminal::Core::Color& c) {
                return 0.2126 * linear(c.R) + 0.7152 * linear(c.G) + 0.0722 * linear(c.B);
            };
            const auto la = luminance(a);
            const auto lb = luminance(b);
            return (std::max(la, lb) + 0.05) / (std::min(la, lb) + 0.05);
        }
    };

    // This is how the sidebar starts "claude --resume <id>".
    void ClaudyTests::AppendedCommandLine()
    {
        const NewTerminalArgs args{};
        args.Profile(L"{33977db1-06c9-5139-8dd3-025f19586e02}");
        args.Commandline(L"--resume 01234567-89ab-cdef-0123-456789abcdef");
        args.AppendCommandLine(true);
        VERIFY_ARE_EQUAL(L"--profile \"{33977db1-06c9-5139-8dd3-025f19586e02}\" --appendCommandLine -- --resume 01234567-89ab-cdef-0123-456789abcdef", args.ToCommandline());

        const auto copy = args.Copy().as<NewTerminalArgs>();
        VERIFY_IS_TRUE(copy.AppendCommandLine());
        VERIFY_IS_TRUE(copy.Equals(args));

        args.AppendCommandLine(false);
        args.Commandline(L"claude.exe --continue");
        VERIFY_ARE_EQUAL(L"--profile \"{33977db1-06c9-5139-8dd3-025f19586e02}\" -- \"claude.exe --continue\"", args.ToCommandline());
    }

    void ClaudyTests::ActionNames()
    {
        static constexpr std::array testCases{
            std::pair{ std::string_view{ "toggleClaudeSidebar" }, ShortcutAction::ToggleClaudeSidebar },
            std::pair{ std::string_view{ "toggleStatusBar" }, ShortcutAction::ToggleStatusBar },
            std::pair{ std::string_view{ "nextClaudeTab" }, ShortcutAction::NextClaudeTab },
            std::pair{ std::string_view{ "splitClaude" }, ShortcutAction::SplitClaude },
            std::pair{ std::string_view{ "newClaudeTab" }, ShortcutAction::NewClaudeTab },
            std::pair{ std::string_view{ "saveTabGroup" }, ShortcutAction::SaveTabGroup },
            std::pair{ std::string_view{ "reopenTabGroup" }, ShortcutAction::ReopenTabGroup },
        };

        for (const auto& [name, action] : testCases)
        {
            const Json::Value json{ std::string{ name } };
            std::vector<SettingsLoadWarnings> warnings;
            const auto actionAndArgs = implementation::ActionAndArgs::FromJson(json, warnings);

            VERIFY_IS_TRUE(warnings.empty());
            VERIFY_ARE_EQUAL(action, actionAndArgs->Action());
            VERIFY_IS_NULL(actionAndArgs->Args());
            VERIFY_ARE_EQUAL(toString(json), toString(implementation::ActionAndArgs::ToJson(*actionAndArgs)));
            VERIFY_IS_FALSE(actionAndArgs->GenerateName().empty());
        }
    }

    void ClaudyTests::DefaultKeyBindings()
    {
        const auto settings = _load("{}");
        const auto actionMap = settings->GlobalSettings().ActionMap();

        static constexpr auto ctrlShift = VirtualKeyModifiers::Control | VirtualKeyModifiers::Shift;
        VERIFY_ARE_EQUAL(ShortcutAction::NewClaudeTab, TestUtils::GetActionAndArgs(actionMap, { ctrlShift, static_cast<int32_t>('L'), 0 }).Action());
        VERIFY_ARE_EQUAL(ShortcutAction::SplitClaude, TestUtils::GetActionAndArgs(actionMap, { ctrlShift, static_cast<int32_t>('E'), 0 }).Action());
        VERIFY_ARE_EQUAL(ShortcutAction::NextClaudeTab, TestUtils::GetActionAndArgs(actionMap, { ctrlShift, static_cast<int32_t>('J'), 0 }).Action());

        VERIFY_ARE_EQUAL(ShortcutAction::ToggleClaudeSidebar, TestUtils::GetActionAndArgs(actionMap, { ctrlShift, static_cast<int32_t>('B'), 0 }).Action());
        VERIFY_ARE_EQUAL(ShortcutAction::ToggleStatusBar, TestUtils::GetActionAndArgs(actionMap, { ctrlShift, static_cast<int32_t>('S'), 0 }).Action());

        Log::Comment(L"This is where the command palette gets its entries from");
        const auto commands = actionMap.NameMap();
        for (const auto key : { 'B', 'S', 'O' })
        {
            const auto command = actionMap.GetActionByKeyChord({ ctrlShift, static_cast<int32_t>(key), 0 });
            VERIFY_IS_NOT_NULL(command);
            VERIFY_IS_TRUE(commands.HasKey(command.Name()));
        }

        Log::Comment(L"Claude Code uses Alt+Enter for a newline");
        VERIFY_IS_NULL(actionMap.GetActionByKeyChord({ VirtualKeyModifiers::Menu, VK_RETURN, 0 }));
        VERIFY_ARE_EQUAL(ShortcutAction::ToggleFullscreen, TestUtils::GetActionAndArgs(actionMap, { VirtualKeyModifiers::None, VK_F11, 0 }).Action());

        Log::Comment(L"Win+` belongs to an installed Windows Terminal");
        const auto quakeKeys = actionMap.GetKeyBindingForAction(L"Terminal.QuakeMode");
        VERIFY_IS_NOT_NULL(quakeKeys);
        VERIFY_IS_TRUE(quakeKeys.Modifiers() == (VirtualKeyModifiers::Windows | VirtualKeyModifiers::Menu));
        const auto quakeArgs = TestUtils::GetActionAndArgs(actionMap, quakeKeys).Args().try_as<GlobalSummonArgs>();
        VERIFY_IS_NOT_NULL(quakeArgs);
        VERIFY_ARE_EQUAL(L"_quake", quakeArgs.Name());
        VERIFY_IS_GREATER_THAN(quakeArgs.DropdownDuration(), 0u);
    }

    void ClaudyTests::Layouts()
    {
        const auto settings = _load("{}");
        const auto commands = settings->GlobalSettings().ActionMap().NameMap();

        const auto claudeAndShell = commands.TryLookup(L"Claude + shell");
        VERIFY_IS_NOT_NULL(claudeAndShell);
        const auto claudeAndShellActions = claudeAndShell.ActionAndArgs().Args().as<MultipleActionsArgs>().Actions();
        VERIFY_ARE_EQUAL(3u, claudeAndShellActions.Size());
        VERIFY_ARE_EQUAL(ShortcutAction::NewClaudeTab, claudeAndShellActions.GetAt(0).Action());
        VERIFY_ARE_EQUAL(ShortcutAction::SplitPane, claudeAndShellActions.GetAt(1).Action());
        VERIFY_ARE_EQUAL(ShortcutAction::MoveFocus, claudeAndShellActions.GetAt(2).Action());

        const auto twoClaudes = commands.TryLookup(L"Two Claudes side by side");
        VERIFY_IS_NOT_NULL(twoClaudes);
        const auto twoClaudesActions = twoClaudes.ActionAndArgs().Args().as<MultipleActionsArgs>().Actions();
        VERIFY_ARE_EQUAL(2u, twoClaudesActions.Size());
        VERIFY_ARE_EQUAL(ShortcutAction::NewClaudeTab, twoClaudesActions.GetAt(0).Action());
        VERIFY_ARE_EQUAL(ShortcutAction::SplitClaude, twoClaudesActions.GetAt(1).Action());
    }

    void ClaudyTests::ShowStatusBarSetting()
    {
        VERIFY_IS_TRUE(_load("{}")->GlobalSettings().ShowStatusBar());

        const auto settings = _load(R"({ "showStatusBar": false })");
        VERIFY_IS_FALSE(settings->GlobalSettings().ShowStatusBar());
        VERIFY_IS_FALSE(settings->ToJson()["showStatusBar"].asBool());
    }

    void ClaudyTests::ShowClaudeSidebarSetting()
    {
        VERIFY_IS_FALSE(_load("{}")->GlobalSettings().ShowClaudeSidebar());

        const auto settings = _load(R"({ "showClaudeSidebar": true })");
        VERIFY_IS_TRUE(settings->GlobalSettings().ShowClaudeSidebar());
        VERIFY_IS_TRUE(settings->ToJson()["showClaudeSidebar"].asBool());
    }

    void ClaudyTests::ClaudeNotificationsSetting()
    {
        Log::Comment(L"Toasts write to the registry, so the user has to choose them");
        const auto defaults = _load("{}");
        VERIFY_ARE_EQUAL(ClaudeNotificationStyle::Taskbar, defaults->GlobalSettings().ClaudeNotifications());
        VERIFY_IS_FALSE(defaults->ToJson().isMember("claudeNotifications"));

        static constexpr std::array testCases{
            std::pair{ std::string_view{ "none" }, ClaudeNotificationStyle::None },
            std::pair{ std::string_view{ "taskbar" }, ClaudeNotificationStyle::Taskbar },
            std::pair{ std::string_view{ "toast" }, ClaudeNotificationStyle::Toast },
        };

        for (const auto& [name, style] : testCases)
        {
            const auto settings = _load(fmt::format(FMT_COMPILE(R"({{ "claudeNotifications": "{}" }})"), name));
            VERIFY_ARE_EQUAL(style, settings->GlobalSettings().ClaudeNotifications());
            VERIFY_ARE_EQUAL(std::string{ name }, settings->ToJson()["claudeNotifications"].asString());
        }
    }

    void ClaudyTests::ClaudeRequestTitlesSetting()
    {
        VERIFY_IS_TRUE(_load("{}")->GlobalSettings().ClaudeRequestTitles());

        const auto settings = _load(R"({ "claudeRequestTitles": false })");
        VERIFY_IS_FALSE(settings->GlobalSettings().ClaudeRequestTitles());
        VERIFY_IS_FALSE(settings->ToJson()["claudeRequestTitles"].asBool());
    }

    void ClaudyTests::RememberClosedTabsSetting()
    {
        VERIFY_IS_TRUE(_load("{}")->GlobalSettings().RememberClosedTabs());

        const auto settings = _load(R"({ "rememberClosedTabs": false })");
        VERIFY_IS_FALSE(settings->GlobalSettings().RememberClosedTabs());
        VERIFY_IS_FALSE(settings->ToJson()["rememberClosedTabs"].asBool());
    }

    static WindowLayout _tabGroup(const winrt::hstring& id, const winrt::hstring& name = {})
    {
        ActionAndArgs action;
        action.Action(ShortcutAction::NewTab);
        action.Args(NewTabArgs{ NewTerminalArgs{} });

        WindowLayout group;
        group.TabLayout(winrt::single_threaded_vector<ActionAndArgs>({ action }));
        group.Id(id);
        group.Name(name);
        return group;
    }

    void ClaudyTests::SavedTabGroups()
    {
        const auto folder = std::filesystem::temp_directory_path() / fmt::format(FMT_COMPILE(L"claudy-tests-{}"), GetCurrentProcessId());
        std::filesystem::create_directories(folder);
        const auto cleanup = wil::scope_exit([&]() {
            std::error_code ec;
            std::filesystem::remove(folder / L"state.json", ec);
            std::filesystem::remove(folder / L"elevated-state.json", ec);
            std::filesystem::remove(folder, ec);
        });

        {
            const auto state = winrt::make_self<implementation::ApplicationState>(folder);
            VERIFY_IS_NULL(state->SavedTabGroups());
            state->RemoveTabGroup(L"nothing");

            Log::Comment(L"One without an ID couldn't be opened or deleted");
            state->SaveTabGroup(_tabGroup({}));
            VERIFY_IS_NULL(state->SavedTabGroups());

            state->SaveTabGroup(_tabGroup(L"named", L"Work"));
            for (auto i = 0; i < 12; ++i)
            {
                state->SaveTabGroup(_tabGroup(winrt::to_hstring(i)));
            }

            Log::Comment(L"The newest 10, and the one with a name");
            VERIFY_ARE_EQUAL(11u, state->SavedTabGroups().Size());
            VERIFY_ARE_EQUAL(L"11", state->SavedTabGroups().GetAt(0).Id());
            VERIFY_ARE_EQUAL(L"2", state->SavedTabGroups().GetAt(9).Id());
            VERIFY_ARE_EQUAL(L"named", state->SavedTabGroups().GetAt(10).Id());

            Log::Comment(L"Saving it again moves it to the top");
            state->SaveTabGroup(_tabGroup(L"5"));
            VERIFY_ARE_EQUAL(11u, state->SavedTabGroups().Size());
            VERIFY_ARE_EQUAL(L"5", state->SavedTabGroups().GetAt(0).Id());

            state->RemoveTabGroup(L"5");
            VERIFY_ARE_EQUAL(10u, state->SavedTabGroups().Size());
            VERIFY_ARE_EQUAL(L"11", state->SavedTabGroups().GetAt(0).Id());
        }

        Log::Comment(L"And all of it is still there after a restart");
        const auto state = winrt::make_self<implementation::ApplicationState>(folder);
        VERIFY_IS_NOT_NULL(state->SavedTabGroups());
        VERIFY_ARE_EQUAL(10u, state->SavedTabGroups().Size());
        VERIFY_ARE_EQUAL(L"Work", state->SavedTabGroups().GetAt(9).Name());
    }

    void ClaudyTests::SavedTabGroupJson()
    {
        const auto group = _tabGroup(L"{01234567-89ab-cdef-0123-456789abcdef}", L"Work");
        group.Title(L"Fix the tests, Shell");
        group.SavedAt(1798329600);

        const auto args = group.TabLayout().GetAt(0).Args().as<NewTabArgs>().ContentArgs().as<NewTerminalArgs>();
        args.Commandline(L"--resume 01234567-89ab-cdef-0123-456789abcdef");
        args.AppendCommandLine(true);
        args.ClaudeSessionId(L"fedcba98-7654-3210-fedc-ba9876543210");

        const auto copy = WindowLayout::FromJson(WindowLayout::ToJson(group));
        VERIFY_ARE_EQUAL(group.Id(), copy.Id());
        VERIFY_ARE_EQUAL(group.Name(), copy.Name());
        VERIFY_ARE_EQUAL(group.Title(), copy.Title());
        VERIFY_ARE_EQUAL(group.SavedAt(), copy.SavedAt());

        VERIFY_ARE_EQUAL(1u, copy.TabLayout().Size());
        const auto copiedArgs = copy.TabLayout().GetAt(0).Args().as<NewTabArgs>().ContentArgs().as<NewTerminalArgs>();
        VERIFY_ARE_EQUAL(args.Commandline(), copiedArgs.Commandline());
        VERIFY_IS_TRUE(copiedArgs.AppendCommandLine());
        VERIFY_ARE_EQUAL(args.ClaudeSessionId(), copiedArgs.ClaudeSessionId());
        VERIFY_ARE_EQUAL(args.ClaudeSessionId(), copiedArgs.Copy().as<NewTerminalArgs>().ClaudeSessionId());

        Log::Comment(L"A window that isn't part of a group looks like it does in Windows Terminal");
        VERIFY_IS_TRUE(std::wstring_view{ WindowLayout::ToJson(_tabGroup({})) }.find(L"savedAt") == std::wstring_view::npos);
    }

    void ClaudyTests::ShowBuddySetting()
    {
        VERIFY_IS_TRUE(_load("{}")->GlobalSettings().ShowBuddy());

        const auto settings = _load(R"({ "showBuddy": false })");
        VERIFY_IS_FALSE(settings->GlobalSettings().ShowBuddy());
        VERIFY_IS_FALSE(settings->ToJson()["showBuddy"].asBool());
    }

    void ClaudyTests::DefaultTheme()
    {
        const auto settings = _load("{}");
        VERIFY_ARE_EQUAL(0u, settings->Warnings().Size());

        const auto theme = settings->GlobalSettings().CurrentTheme();
        VERIFY_IS_NOT_NULL(theme);
        VERIFY_ARE_EQUAL(L"claudy", theme.Name());
        VERIFY_ARE_EQUAL(winrt::Windows::UI::Xaml::ElementTheme::Dark, theme.RequestedTheme());
        VERIFY_IS_NOT_NULL(theme.TabRow());
        VERIFY_IS_NOT_NULL(theme.TabRow().Background());

        Log::Comment(L"Built-in themes must not be written into the user's settings");
        VERIFY_ARE_EQUAL(0u, settings->ToJson()["themes"].size());
    }

    void ClaudyTests::ColorSchemes()
    {
        const auto settings = _load("{}");
        const auto schemes = settings->GlobalSettings().ColorSchemes();

        // Programs use black (dark) and bright white (light) as the text color on top of the other
        // colors, so those two are close to the background and can't be readable on top of it.
        for (const auto& [name, exemptIndex] : { std::pair{ L"Claudy Dark", 0u }, std::pair{ L"Claudy Light", 15u } })
        {
            Log::Comment(name);
            const auto scheme = schemes.TryLookup(name);
            VERIFY_IS_NOT_NULL(scheme);

            const auto background = scheme.Background();
            VERIFY_IS_TRUE(_contrast(scheme.Foreground(), background) > 7.0);
            VERIFY_IS_TRUE(_contrast(scheme.Foreground(), scheme.SelectionBackground()) > 4.5);

            const auto table = scheme.Table();
            VERIFY_ARE_EQUAL(16u, table.size());
            for (uint32_t i = 0; i < table.size(); ++i)
            {
                if (i != exemptIndex)
                {
                    VERIFY_IS_TRUE(_contrast(table[i], background) > 4.5);
                }
            }

            Log::Comment(L"Red and green are also used as the background of diffs");
            for (const auto i : { 1u, 2u })
            {
                VERIFY_IS_TRUE(_contrast(table[i], table[exemptIndex]) > 4.5);
            }
        }
    }

    void ClaudyTests::StaticProfiles()
    {
        const auto settings = _load("{}");

        for (const auto& [name, script] : { std::pair{ L"Claudy PowerShell", L"%CLAUDY_ROOT%\\shell\\claudy-init.ps1" }, std::pair{ L"Claudy Cmd", L"%CLAUDY_ROOT%\\shell\\claudy-init.cmd" } })
        {
            Log::Comment(name);
            const auto profile = _findProfile(settings, name);
            VERIFY_IS_NOT_NULL(profile);

            const auto commandline = profile.Commandline();
            VERIFY_IS_TRUE(std::wstring_view{ commandline }.find(script) != std::wstring_view::npos);
            // The script sets the prompt. Setting it here would replace one from the user's environment.
            VERIFY_IS_NULL(profile.EnvironmentVariables());
            VERIFY_ARE_EQUAL(L"Claudy Dark", profile.DefaultAppearance().DarkColorSchemeName());
            VERIFY_ARE_EQUAL(L"Claudy Light", profile.DefaultAppearance().LightColorSchemeName());
        }

        Log::Comment(L"The plain profiles stay available as fallbacks");
        VERIFY_IS_NOT_NULL(_findProfile(settings, L"Windows PowerShell"));
        VERIFY_IS_NOT_NULL(_findProfile(settings, L"Command Prompt"));

        for (const auto& profile : settings->AllProfiles())
        {
            VERIFY_ARE_EQUAL(32000, profile.HistorySize());
            VERIFY_IS_TRUE(profile.ShowMarks());
        }
    }

    void ClaudyTests::FirstRunSettings()
    {
        const auto settings = _load(implementation::LoadStringResource(IDR_USER_DEFAULTS));
        VERIFY_ARE_EQUAL(0u, settings->Warnings().Size());

        const auto defaultProfile = settings->FindProfile(settings->GlobalSettings().DefaultProfile());
        VERIFY_IS_NOT_NULL(defaultProfile);
        VERIFY_ARE_EQUAL(L"Claudy PowerShell", defaultProfile.Name());

        const auto newTabMenu = settings->GlobalSettings().NewTabMenu();
        const auto firstEntry = newTabMenu.GetAt(0).try_as<MatchProfilesEntry>();
        VERIFY_IS_NOT_NULL(firstEntry);
        VERIFY_ARE_EQUAL(L"Claudy.ClaudeCode", firstEntry.Source());
        VERIFY_ARE_EQUAL(NewTabMenuEntryType::RemainingProfiles, newTabMenu.GetAt(1).Type());
    }

    void ClaudyTests::ClaudeCodeProfileIdentity()
    {
        VERIFY_ARE_EQUAL(L"Claudy.ClaudeCode", winrt::hstring{ ClaudeCodeGenerator{}.GetNamespace() });

        // The icon in ProfileIcons is named after this GUID and so are the user's changes to this profile.
        const winrt::guid expected{ Utils::GuidFromString(L"{33977db1-06c9-5139-8dd3-025f19586e02}") };
        const auto profile = CreateDynamicProfile(ClaudeCodeGenerator::ProfileName);
        VERIFY_ARE_EQUAL(L"Claude Code", profile->Name());
        VERIFY_ARE_EQUAL(expected, profile->Guid());
    }
}
