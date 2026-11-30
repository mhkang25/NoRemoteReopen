// No Remote Reopen - a Notepad++ plugin
// Copyright (C) 2026 mhkang25
// SPDX-License-Identifier: GPL-3.0-or-later

// UI strings. English is the default; Korean is used when Notepad++ runs with the Korean UI
// (NPPM_GETNATIVELANGFILENAME == "korean.xml", or nativeLang.xml says so before NPPN_READY).
#pragma once

namespace nrr {

enum class Lang
{
    English,
    Korean
};

enum class Str
{
    PluginName,
    MenuSession,
    MenuRecent,
    MenuFind,
    MenuCloseNow,
    MenuAbout,
    CloseNoneOpen,
    CloseClosedFmt,      // %d
    CloseKeptDirty,
    AboutBody,           // followed by paths
    AboutSettings,
    AboutLog,
    AboutSession,
    Unknown,
    Count
};

void SetLang(Lang lang);
Lang CurrentLang();
const wchar_t* T(Str id);

// "korean.xml" (case-insensitive) -> Korean, anything else -> English
Lang LangFromFileName(const wchar_t* fileName);

} // namespace nrr
