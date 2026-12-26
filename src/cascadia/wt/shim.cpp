#include <string>
#include <filesystem>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wil/stl.h>
#include <wil/resource.h>
#include <wil/win32_helpers.h>

#pragma warning(suppress : 26461) // we can't change the signature of wWinMain
int __stdcall wWinMain(HINSTANCE, HINSTANCE, LPWSTR pCmdLine, int)
{
    std::filesystem::path module{ wil::GetModuleFileNameW<std::wstring>(nullptr) };

    // Cache our name (claudy, wt)
    std::wstring ourFilename{ module.filename() };

    // The app is next to us. But file names aren't case-sensitive, so if we're called claudy.exe
    // as well, then we have to live in a subfolder of it (bin) and must not start ourselves.
    if (_wcsicmp(ourFilename.c_str(), L"Claudy.exe") == 0)
    {
        module = module.parent_path();
    }
    module.replace_filename(L"Claudy.exe");

    // "--here <folder>" is for Explorer's context menu. The folder can't be a regular argument,
    // because the app would take a semicolon in its name as the start of another command.
    // Everything after the switch is the folder. File names can't contain quotes.
    std::wstring_view args{ pCmdLine };
    std::wstring here;
    static constexpr std::wstring_view hereSwitch{ L"--here " };
    if (args.starts_with(hereSwitch))
    {
        here = args.substr(hereSwitch.size());
        std::erase(here, L'"');
        args = L"-d .";
    }

    // Append the rest of the commandline to the saved name
    std::wstring cmdline{ ourFilename };
    cmdline.push_back(L' ');
    cmdline.append(args);

    // Get our startup info so it can be forwarded
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    GetStartupInfoW(&si);

    // Go!
    wil::unique_process_information pi;
    return !CreateProcessW(module.c_str(), cmdline.data(), nullptr, nullptr, FALSE, 0, nullptr, here.empty() ? nullptr : here.c_str(), &si, &pi);
}
