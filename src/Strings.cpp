// No Remote Reopen - a Notepad++ plugin
// Copyright (C) 2026 mhkang25
// SPDX-License-Identifier: GPL-3.0-or-later

#include "Strings.h"

#include <windows.h>

#include <cwchar>

namespace nrr {

namespace {

Lang g_lang = Lang::English;

const wchar_t* const kEnglish[] = {
    L"No Remote Reopen",
    L"Drop network files from session on exit",
    L"Also clean recent files list",
    L"Also clean Find in Files folder history",
    L"Close network files now",
    L"About",
    L"No network files are open.",
    L"Closed %d network file(s).",
    L"Not closed because they have unsaved changes:",
    L"When Notepad++ exits, files on other computers (UNC paths and mapped\n"
    L"network drives) are removed from the saved session, so the next start\n"
    L"does not wait for the network.\n"
    L"Removed files are added to the recent files list.\n"
    L"Network files with unsaved changes stay in the session.",
    L"Settings: ",
    L"Log: ",
    L"Session: ",
    L"(unknown)",
};

const wchar_t* const kKorean[] = {
    L"원격 파일 다시 안 열기",
    L"끌 때 세션에서 네트워크 파일 빼기",
    L"최근 파일 목록도 정리",
    L"찾기 폴더 기록도 정리",
    L"열린 네트워크 파일 지금 닫기",
    L"정보",
    L"열려 있는 네트워크 파일이 없습니다.",
    L"네트워크 파일 %d개를 닫았습니다.",
    L"수정 중이라 닫지 않은 파일:",
    L"Notepad++ 를 끌 때 다른 PC(네트워크) 파일을 세션에서 빼서\n"
    L"다음 실행 때 네트워크를 기다리지 않게 합니다.\n"
    L"세션에서 뺀 파일은 최근 파일 목록에 넣어 둡니다.\n"
    L"저장 안 한 변경이 있는 네트워크 파일은 세션에 남깁니다.",
    L"설정: ",
    L"기록: ",
    L"세션: ",
    L"(알 수 없음)",
};

static_assert(sizeof(kEnglish) / sizeof(kEnglish[0]) == static_cast<size_t>(Str::Count), "English table size");
static_assert(sizeof(kKorean) / sizeof(kKorean[0]) == static_cast<size_t>(Str::Count), "Korean table size");

} // namespace

void SetLang(Lang lang)
{
    g_lang = lang;
}

Lang CurrentLang()
{
    return g_lang;
}

const wchar_t* T(Str id)
{
    size_t i = static_cast<size_t>(id);
    return g_lang == Lang::Korean ? kKorean[i] : kEnglish[i];
}

Lang LangFromFileName(const wchar_t* fileName)
{
    if (fileName && ::CompareStringOrdinal(fileName, -1, L"korean.xml", -1, TRUE) == CSTR_EQUAL)
        return Lang::Korean;
    return Lang::English;
}

} // namespace nrr
