// No Remote Reopen - a Notepad++ plugin
// Copyright (C) 2026 mhkang25
// SPDX-License-Identifier: GPL-3.0-or-later

// Pure logic that removes network entries from session.xml / config.xml (no file I/O),
// plus safe file replacement helpers.
#pragma once

#include <string>
#include <vector>

#include "MiniXml.h"

namespace nrr {

class NetPathClassifier;

struct SessionCleanResult
{
    bool ok = false;               // false: err says why; do not write output
    std::string err;
    std::string output;            // cleaned text (equal to the input when nothing changed)
    std::vector<std::wstring> removed;    // network files removed from the session
    std::vector<std::wstring> keptDirty;  // network files kept because they have unsaved changes (snapshot)
};

// <NotepadPlus><Session><mainView|subView><File filename=... backupFilePath=...>
// - Removes a <File> whose filename is a network path and whose backupFilePath is empty.
// - Keeps it when backupFilePath is set (unsaved changes live in the snapshot) to protect data.
// - Fixes each view's activeIndex and the Session's activeView for the remaining tabs.
SessionCleanResult CleanSessionXml(const std::string& input, NetPathClassifier& cls);

struct ConfigCleanOptions
{
    bool cleanRecent = false;        // remove network entries from <History><File filename>
    bool cleanFindPaths = false;     // remove network entries from <FindHistory><Path name>
    std::vector<std::wstring> addToRecent; // files to put on top of the recent list (removed from the session)
    EscapeStyle escapeStyle = EscapeStyle::TinyXml; // how to encode added entries (depends on the Notepad++ version)
};

struct ConfigCleanResult
{
    bool ok = false;
    std::string err;
    std::string output;
    int recentRemoved = 0;
    int recentAdded = 0;
    int findRemoved = 0;
};

ConfigCleanResult CleanConfigXml(const std::string& input, const ConfigCleanOptions& opt, NetPathClassifier& cls);

// ---- files ----

bool ReadWholeFile(const std::wstring& path, std::string& out, bool& exists);

// Writes a temp file in the same folder, flushes it, reads it back to verify, then replaces
// the original with MoveFileEx(REPLACE_EXISTING | WRITE_THROUGH). On failure the original stays.
// expectedCurrent: right before replacing, the original must still have this content
// (gives up if something else changed it meanwhile).
bool ReplaceFileAtomically(const std::wstring& path, const std::string& data, const std::string& expectedCurrent,
                           std::wstring& err);

// Copies path to path + suffix only if that copy does not exist yet (first time). True if it exists.
bool BackupOnce(const std::wstring& path, const std::wstring& suffix, std::wstring& err);

} // namespace nrr
