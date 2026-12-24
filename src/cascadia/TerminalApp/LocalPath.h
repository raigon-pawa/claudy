/*++
Copyright (c) Microsoft Corporation
Licensed under the MIT license.

Module Name:
- LocalPath.h

Module Description:
- Checks for paths that come from an untrusted source, like the working
  directory that a program reports to the terminal. None of them access the path.
--*/

#pragma once

namespace LocalPath
{
    // Returns true for paths like C:\foo. There are many ways to write a path to
    // another machine (\\server, \??\UNC\server, ...), so nothing else is accepted.
    inline bool IsDrivePath(const std::wstring_view path) noexcept
    {
        return path.size() >= 3 &&
               ((path[0] >= L'A' && path[0] <= L'Z') || (path[0] >= L'a' && path[0] <= L'z')) &&
               path[1] == L':' &&
               (path[2] == L'\\' || path[2] == L'/') &&
               path.find(L':', 2) == std::wstring_view::npos;
    }

    // Returns true for paths like \\wsl.localhost\Ubuntu\home. They look like
    // network paths, but lead to a Linux distribution on this machine.
    inline bool IsWslPath(const std::wstring_view path) noexcept
    {
        return til::starts_with_insensitive_ascii(path, L"\\\\wsl.localhost\\") ||
               til::starts_with_insensitive_ascii(path, L"\\\\wsl$\\");
    }
}
