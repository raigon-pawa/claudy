// Copyright (c) Microsoft Corporation.
// Licensed under the MIT license.

#include "pch.h"
#include "ClaudeNotifier.h"

#include <WtExeUtils.h>

#include <winrt/Windows.Data.Xml.Dom.h>
#include <winrt/Windows.UI.Notifications.h>

using namespace winrt::Windows::Data::Xml::Dom;
using namespace winrt::Windows::System;
using namespace winrt::Windows::UI::Notifications;

namespace winrt::TerminalApp::implementation
{
    // Make sure this matches main.cpp and Jumplist.cpp. IdentityKey has to end with it.
    static constexpr const wchar_t* AppUserModelId{ L"Claudy.Terminal" };
    static constexpr const wchar_t* IdentityKey{ L"Software\\Classes\\AppUserModelId\\Claudy.Terminal" };

    // Windows cuts off longer text anyway.
    static constexpr size_t MaxTitleLength = 100;
    static constexpr size_t MaxBodyLength = 300;
    // The notification center shows at most 20 toasts per app.
    static constexpr size_t MaxLiveToasts = 20;

    // The Activated event is only raised for as long as the ToastNotification object exists. The user can still
    // click a toast after it moved to the notification center, so we have to hold on to it until it's gone from there.
    struct LiveToasts
    {
        struct Entry
        {
            uint64_t id;
            ToastNotifier notifier;
            ToastNotification toast;
        };

        std::mutex mutex;
        std::deque<Entry> entries;
        uint64_t nextId = 0;

        uint64_t Add(const ToastNotifier& notifier, const ToastNotification& toast)
        {
            const std::scoped_lock lock{ mutex };
            const auto id = nextId++;
            entries.emplace_back(Entry{ id, notifier, toast });
            return id;
        }

        // The entry is returned, so that it's destroyed outside of the lock.
        std::optional<Entry> Remove(const uint64_t id)
        {
            const std::scoped_lock lock{ mutex };
            const auto it = std::find_if(entries.begin(), entries.end(), [&](const auto& e) { return e.id == id; });
            if (it == entries.end())
            {
                return std::nullopt;
            }
            auto entry = std::move(*it);
            entries.erase(it);
            return entry;
        }

        std::optional<Entry> RemoveExcess()
        {
            const std::scoped_lock lock{ mutex };
            if (entries.size() <= MaxLiveToasts)
            {
                return std::nullopt;
            }
            auto entry = std::move(entries.front());
            entries.pop_front();
            return entry;
        }
    };

    static LiveToasts& _liveToasts()
    {
        // This is leaked on purpose: Events may arrive on other threads until the
        // process exits, and it's too late to release WinRT objects by then.
        static auto* const instance = std::make_unique<LiveToasts>().release();
        return *instance;
    }

    // Method Description:
    // - Titles and messages come from whatever is running in the terminal. This removes line breaks, characters that
    //   aren't allowed in XML and those that could change the direction of the text, and limits the length.
    //   It doesn't escape anything. That's what the XML document does.
    static std::wstring _displayText(const std::wstring_view text, const size_t maxLength)
    {
        std::wstring result;
        result.reserve(std::min(text.size(), maxLength));

        for (size_t i = 0; i < text.size(); ++i)
        {
            const auto ch = text[i];
            std::wstring_view next{ &text[i], 1 };

            if (IS_HIGH_SURROGATE(ch) && i + 1 < text.size() && IS_LOW_SURROGATE(text[i + 1]))
            {
                next = text.substr(i, 2);
                ++i;
            }
            else if (ch == L'\t' || ch == L'\r' || ch == L'\n' || ch == 0x2028 || ch == 0x2029)
            {
                next = L" ";
            }
            else if (ch < 0x20 || (ch >= 0x7f && ch <= 0x9f) ||
                     IS_HIGH_SURROGATE(ch) || IS_LOW_SURROGATE(ch) || ch >= 0xfffe ||
                     ch == 0x061c || ch == 0x200e || ch == 0x200f ||
                     (ch >= 0x202a && ch <= 0x202e) || (ch >= 0x2066 && ch <= 0x2069))
            {
                continue;
            }

            // Leave space for the ellipsis.
            if (result.size() + next.size() >= maxLength)
            {
                result.push_back(L'\u2026');
                break;
            }
            result.append(next);
        }

        return result;
    }

    static void _setRegistryString(const wchar_t* const name, const std::wstring& value)
    {
        const auto size = gsl::narrow<DWORD>((value.size() + 1) * sizeof(wchar_t));
        THROW_IF_WIN32_ERROR(RegSetKeyValueW(HKEY_CURRENT_USER, IdentityKey, name, REG_SZ, value.c_str(), size));
    }

    // Method Description:
    // - Windows drops the notifications of apps it doesn't know. Packages are known, but for everything else
    //   this registry key has to exist. The settings editor tells the user about it.
    // - This is done for each toast, because the user may have deleted the key or moved the app in the meantime.
    static void _registerIdentity()
    {
        _setRegistryString(L"DisplayName", L"Claudy");

        std::filesystem::path icon{ wil::GetModuleFileNameW<std::wstring>(nullptr) };
        icon.replace_filename(L"ProfileGeneratorIcons\\ClaudeCode.png");
        std::error_code ec;
        if (std::filesystem::exists(icon, ec))
        {
            _setRegistryString(L"IconUri", icon.native());
        }
    }

    static bool _notificationsEnabled(const ToastNotifier& notifier)
    {
        try
        {
            return notifier.Setting() == NotificationSetting::Enabled;
        }
        catch (...)
        {
            // This fails with "element not found" until the app has shown its first toast.
            return true;
        }
    }

    // Method Description:
    // - Shows a toast. If the app isn't packaged, this writes to the registry (see _registerIdentity),
    //   so it must only be called if the user has set "claudeNotifications" to "toast".
    // - This doesn't limit how often toasts are shown. That's up to the caller, who knows which tab they are for.
    // Arguments:
    // - title, body: plain text. It may come from an untrusted source.
    // - onActivated: called on the calling thread if the user clicks the toast. This may be much later,
    //   so it should only capture weak references.
    // Return Value:
    // - false if the toast can't be shown, for instance because the user has turned off notifications for this app.
    bool ClaudeNotifier::ShowToast(const winrt::hstring& title, const winrt::hstring& body, std::function<void()> onActivated)
    try
    {
        const auto queue = DispatcherQueue::GetForCurrentThread();
        const auto titleText = _displayText(title, MaxTitleLength);
        const auto bodyText = _displayText(body, MaxBodyLength);
        if (!queue || (titleText.empty() && bodyText.empty()))
        {
            return false;
        }

        ToastNotifier notifier{ nullptr };
        if (IsPackaged())
        {
            notifier = ToastNotificationManager::CreateToastNotifier();
        }
        else
        {
            _registerIdentity();
            notifier = ToastNotificationManager::CreateToastNotifier(AppUserModelId);
        }

        if (!_notificationsEnabled(notifier))
        {
            return false;
        }

        // We handle clicks with the Activated event below, but if there's a shortcut for our AppUserModelID (a pinned
        // taskbar button for instance) Windows may additionally launch it with the "launch" attribute as its arguments.
        // "--from-toast" tells that instance that there's nothing to do.
        XmlDocument xml;
        xml.LoadXml(LR"(<toast launch="--from-toast"><visual><binding template="ToastGeneric"><text hint-maxLines="1"/><text/></binding></visual></toast>)");
        const auto textNodes = xml.GetElementsByTagName(L"text");
        // Setting the text of a node, as opposed to concatenating strings, takes care of escaping it.
        textNodes.Item(0).InnerText(titleText);
        textNodes.Item(1).InnerText(bodyText);

        const ToastNotification toast{ xml };
        const auto id = _liveToasts().Add(notifier, toast);

        // These events are raised on a background thread.
        toast.Activated([id, queue, onActivated = std::move(onActivated)](const auto&, const auto&) {
            // This keeps the toast, and thus this lambda and its captures, alive until we return.
            const auto entry = _liveToasts().Remove(id);
            if (onActivated)
            {
                queue.TryEnqueue([onActivated]() {
                    try
                    {
                        onActivated();
                    }
                    CATCH_LOG();
                });
            }
        });
        toast.Dismissed([id](const auto&, const ToastDismissedEventArgs& args) {
            // After a timeout the toast is still in the notification center.
            if (args.Reason() != ToastDismissalReason::TimedOut)
            {
                const auto entry = _liveToasts().Remove(id);
            }
        });
        toast.Failed([id](const auto&, const ToastFailedEventArgs& args) {
            LOG_HR(static_cast<HRESULT>(args.ErrorCode()));
            const auto entry = _liveToasts().Remove(id);
        });

        try
        {
            notifier.Show(toast);
        }
        catch (...)
        {
            LOG_CAUGHT_EXCEPTION();
            const auto entry = _liveToasts().Remove(id);
            return false;
        }

        // Clicking a toast that we have let go of wouldn't do anything, so take it out of the notification center as well.
        if (const auto excess = _liveToasts().RemoveExcess())
        {
            try
            {
                excess->notifier.Hide(excess->toast);
            }
            CATCH_LOG();
        }

        return true;
    }
    catch (...)
    {
        // The caller is supposed to fall back to something else.
        LOG_CAUGHT_EXCEPTION();
        return false;
    }
}
