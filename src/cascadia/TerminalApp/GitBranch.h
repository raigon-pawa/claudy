/*++
Copyright (c) Microsoft Corporation
Licensed under the MIT license.

Module Name:
- GitBranch.h

Module Description:
- Finds out which git branch is checked out in a directory by reading .git/HEAD.
  It doesn't run git.
--*/

#pragma once

namespace GitBranch
{
    // Method Description:
    // - Gets the name of the branch that's checked out in the given directory.
    // - This reads files. Don't call it on the UI thread.
    // - The directory may come from an untrusted source: Paths and links that lead to
    //   another machine are never opened, because Windows would try to log in to it.
    // Return Value:
    // - The branch, an abbreviated commit ID if no branch is checked out, or an empty string if there's
    //   neither. This text is untrusted: It's length-limited, but may contain any character.
    std::wstring Read(std::wstring_view directory) noexcept;
}
