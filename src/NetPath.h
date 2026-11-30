// No Remote Reopen - a Notepad++ plugin
// Copyright (C) 2026 mhkang25
// SPDX-License-Identifier: GPL-3.0-or-later

// Decides whether a path is on another computer (network).
//
// - Decided from the string alone: \server\share, \?\UNC\..., //server/share
// - Drive letters (X:) are checked once per drive and cached:
//   1) QueryDosDevice - only reads kernel object names, never touches the network.
//      \Device\LanmanRedirector\..., \Device\Mup\..., \??\UNC\... mean network.
//      For subst drives (\??\D:\...) the target drive is classified instead.
//   2) If the drive is not defined right now, HKCU\Network\X (a remembered network drive) is checked.
//   3) If the device name is unknown, GetDriveType runs on a separate thread with a short timeout.
//      A timeout counts as network (local disks do not take that long).
// - Local extended paths such as \?\C:\... and \?\Volume{...}\ are local.
//
// Classification never opens the file itself (no CreateFile / GetFileAttributes).
#pragma once

#include <string>

namespace nrr {

class NetPathClassifier
{
public:
    explicit NetPathClassifier(unsigned long driveTypeTimeoutMs = 300);

    bool isNetwork(const std::wstring& path);

    // for tests: classify a single drive
    bool isRemoteDrive(wchar_t letter) { return driveIsRemote(letter, 0); }

private:
    bool driveIsRemote(wchar_t letter, int depth);
    bool classifyDrive(wchar_t letter, int depth);

    unsigned long timeoutMs_;
    signed char cache_[26]; // -1 unknown, 0 local, 1 network
};

// For tests / diagnostics: is a QueryDosDevice target a network device name?
// 1 network, 0 local, -1 unknown
int ClassifyDeviceTarget(const std::wstring& target);

} // namespace nrr
