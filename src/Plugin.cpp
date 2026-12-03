// No Remote Reopen - a Notepad++ plugin
// Copyright (C) 2026 mhkang25
// SPDX-License-Identifier: GPL-3.0-or-later

// NoRemoteReopen - when Notepad++ exits, remove files on other computers (network paths)
// from the saved session so the next start does not wait for the network.
//
// When to clean (Notepad++ PowerEditor/src/NppBigSwitch.cpp, case WM_CLOSE; same order in
// 8.7 and 8.9.6.x):
//   NPPN_BEFORESHUTDOWN -> snapshot backup -> collect open files -> close files
//   -> (user cancels: NPPN_CANCELSHUTDOWN and stop)
//   -> NPPN_SHUTDOWN -> saveFindHistory / saveLRFL / saveConfig_xml (config.xml written)
//   -> saveSession (session.xml written) -> ::DestroyWindow(hwnd)
// Every plugin notification arrives *before* the files are written, so the main window is
// subclassed and the files are fixed in WM_DESTROY (right after both files were written, on
// the same UI thread). Only a WM_DESTROY that follows NPPN_SHUTDOWN triggers the cleanup.
//
// Killed or crashed Notepad++ (no exit, no WM_DESTROY): session.xml is also written while
// Notepad++ runs. With snapshot/backup on, FileManager::backupCurrentBuffer (Buffer.cpp) calls
// Notepad_plus::saveCurrentSession -> SendMessage(NPPM_INTERNAL_SAVECURRENTSESSION =
// WM_USER + 39, same in 8.7 and 8.9.9.1) -> NppBigSwitch.cpp writes session.xml. The subclass
// cleans session.xml right after that message is handled, so the file on disk never keeps
// unmodified network files, and a start after a kill does not reopen them.
// Plugins cannot change the session of the current start: NppParameters::load() (winmain.cpp,
// before the main window exists) reads session.xml into memory, plugins are loaded later in
// WM_CREATE (Notepad_plus::init -> loadPlugins), and loadLastSession() opens the in-memory list.
// setInfo still cleans the file on disk, so a second kill/crash in this run does not reopen them.

#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>

#include <cstdio>
#include <string>
#include <vector>

#include "npp/PluginInterface.h"
#include "npp/menuCmdID.h"

#include "Cleaner.h"
#include "MiniXml.h"
#include "NetPath.h"
#include "Strings.h"
#include "Version.h"

using namespace nrr;

namespace {

const wchar_t kIniName[] = L"NoRemoteReopen.ini";
const wchar_t kLogName[] = L"NoRemoteReopen.log";
const wchar_t kBackupSuffix[] = L".nrr-original.bak";
// Names used by the plugin's earlier private builds (NppLocalSession 1.0.x).
const wchar_t kLegacyIniName[] = L"NppLocalSession.ini";
const wchar_t kLegacyLogName[] = L"NppLocalSession.log";
const wchar_t kLegacyBackupSuffix[] = L".nls-original.bak";
const UINT_PTR kSubclassId = 0x4E525231; // 'NRR1'
// Notepad++ resource.h: NOTEPADPLUS_USER_INTERNAL (WM_USER) + 39; writes session.xml at run time
const UINT kNppmInternalSaveCurrentSession = WM_USER + 39;

enum MenuIndex
{
    kMenuSession = 0,
    kMenuRecent,
    kMenuFind,
    kMenuSep1,
    kMenuCloseNow,
    kMenuSep2,
    kMenuAbout,
    kMenuCount
};

struct Settings
{
    bool session = true;     // remove network files from the session on exit
    bool recent = false;     // also remove network entries from the recent files list
    bool findPaths = false;  // also remove network entries from the Find in Files folder history
};

struct PluginState
{
    HINSTANCE hInst = nullptr;
    NppData npp{};
    FuncItem funcs[kMenuCount]{};
    Settings cfg;
    std::wstring cfgDir;      // ...\plugins\Config
    std::wstring iniPath;
    std::wstring logPath;
    std::wstring sessionPath; // session.xml
    std::wstring configPath;  // config.xml
    std::wstring configDir;   // folder of config.xml (also holds nativeLang.xml)
    std::wstring menuName;    // name currently shown in the Plugins menu
    EscapeStyle escapeStyle = EscapeStyle::TinyXml;
    bool shutdownConfirmed = false;
    bool cleanupDone = false;
    std::wstring lastSessionLog; // runtime cleanups log only when the message changes
    bool subclassed = false;
};

PluginState g;

// ------------------------------------------------------------------ strings, log

std::string ToUtf8(const std::wstring& w)
{
    if (w.empty())
        return std::string();
    int n = ::WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), &s[0], n, nullptr, nullptr);
    return s;
}

std::wstring FromUtf8(const std::string& s)
{
    if (s.empty())
        return std::wstring();
    int n = ::MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), &w[0], n);
    return w;
}

bool IEndsWith(const std::wstring& s, const wchar_t* suffix)
{
    size_t n = wcslen(suffix);
    if (s.size() < n)
        return false;
    return ::CompareStringOrdinal(s.c_str() + (s.size() - n), static_cast<int>(n), suffix, static_cast<int>(n), TRUE) ==
           CSTR_EQUAL;
}

bool IsDirectory(const std::wstring& p)
{
    DWORD a = ::GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

std::wstring JoinPath(std::wstring dir, const wchar_t* name)
{
    if (!dir.empty() && dir.back() != L'\\' && dir.back() != L'/')
        dir += L'\\';
    return dir + name;
}

// Keeps the log short: past 256 KB only the newer half is kept. Log lines are English.
void Log(const std::wstring& line)
{
    if (g.logPath.empty())
        return;
    try
    {
        std::string old;
        bool exists = false;
        if (ReadWholeFile(g.logPath, old, exists) && old.size() > 256 * 1024)
        {
            size_t cut = old.find('\n', old.size() / 2);
            std::string keep = "\xEF\xBB\xBF" + (cut == std::string::npos ? std::string() : old.substr(cut + 1));
            HANDLE t = ::CreateFileW(g.logPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (t != INVALID_HANDLE_VALUE)
            {
                DWORD w = 0;
                ::WriteFile(t, keep.data(), static_cast<DWORD>(keep.size()), &w, nullptr);
                ::CloseHandle(t);
            }
        }

        HANDLE h = ::CreateFileW(g.logPath.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS,
                                 FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE)
            return;
        bool isNew = ::GetLastError() != ERROR_ALREADY_EXISTS;
        SYSTEMTIME st;
        ::GetLocalTime(&st);
        wchar_t ts[40];
        swprintf_s(ts, L"%04u-%02u-%02u %02u:%02u:%02u  ", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
        std::string text = (isNew ? "\xEF\xBB\xBF" : "") + ToUtf8(ts + line) + "\r\n";
        DWORD w = 0;
        ::WriteFile(h, text.data(), static_cast<DWORD>(text.size()), &w, nullptr);
        ::CloseHandle(h);
    }
    catch (...)
    {
    }
}

std::wstring JoinList(const std::vector<std::wstring>& v)
{
    std::wstring s;
    for (const std::wstring& x : v)
    {
        if (!s.empty())
            s += L", ";
        s += x;
    }
    return s;
}

// ------------------------------------------------------------------ settings, paths

void LoadSettings()
{
    if (g.iniPath.empty())
        return;
    g.cfg.session = ::GetPrivateProfileIntW(L"Settings", L"Session", 1, g.iniPath.c_str()) != 0;
    g.cfg.recent = ::GetPrivateProfileIntW(L"Settings", L"RecentFiles", 0, g.iniPath.c_str()) != 0;
    g.cfg.findPaths = ::GetPrivateProfileIntW(L"Settings", L"FindFolders", 0, g.iniPath.c_str()) != 0;
}

void SaveSettings()
{
    if (g.iniPath.empty())
        return;
    ::WritePrivateProfileStringW(L"Settings", L"Session", g.cfg.session ? L"1" : L"0", g.iniPath.c_str());
    ::WritePrivateProfileStringW(L"Settings", L"RecentFiles", g.cfg.recent ? L"1" : L"0", g.iniPath.c_str());
    ::WritePrivateProfileStringW(L"Settings", L"FindFolders", g.cfg.findPaths ? L"1" : L"0", g.iniPath.c_str());
}

// -settingsDir=<path> on the command line (Notepad++ winmain.cpp FLAG_SETTINGS_DIR)
std::wstring CmdLineSettingsDir()
{
    std::wstring result;
    int argc = 0;
    LPWSTR* argv = ::CommandLineToArgvW(::GetCommandLineW(), &argc);
    if (!argv)
        return result;
    const wchar_t prefix[] = L"-settingsDir=";
    const int plen = static_cast<int>(wcslen(prefix));
    for (int i = 1; i < argc; ++i)
    {
        if (static_cast<int>(wcslen(argv[i])) > plen &&
            ::CompareStringOrdinal(argv[i], plen, prefix, plen, TRUE) == CSTR_EQUAL)
        {
            result = argv[i] + plen;
        }
    }
    ::LocalFree(argv);
    if (!result.empty() && !IsDirectory(result))
        result.clear(); // Notepad++ ignores it too
    return result;
}

// Same rules as NppParameters::load() in Parameters.cpp (8.7 and 8.9.6.x):
//   _userPath = install folder (doLocalConf.xml) or %APPDATA%\Notepad++  (= two levels above plugins\Config)
//   session.xml : _userPath, or the -settingsDir folder. Never the cloud folder.
//   config.xml  : -settingsDir > cloud folder (_userPath\cloud\choice) > _userPath
void ResolvePaths()
{
    std::wstring dir = g.cfgDir;
    while (!dir.empty() && (dir.back() == L'\\' || dir.back() == L'/'))
        dir.pop_back();
    if (!IEndsWith(dir, L"\\plugins\\Config"))
    {
        Log(L"Unknown settings folder layout, cleanup disabled: " + g.cfgDir);
        return;
    }
    const std::wstring userPath = dir.substr(0, dir.size() - wcslen(L"\\plugins\\Config"));

    std::wstring configDir = userPath;
    std::wstring sessionDir = userPath;

    std::string choice;
    bool exists = false;
    if (ReadWholeFile(JoinPath(userPath, L"cloud\\choice"), choice, exists))
    {
        std::wstring cloud = FromUtf8(choice);
        if (!cloud.empty() && IsDirectory(cloud))
            configDir = cloud;
    }

    std::wstring settingsDir = CmdLineSettingsDir();
    if (!settingsDir.empty())
    {
        configDir = settingsDir;
        sessionDir = settingsDir;
    }

    g.configDir = configDir;
    g.sessionPath = JoinPath(sessionDir, L"session.xml");
    g.configPath = JoinPath(configDir, L"config.xml");
}

// Notepad++ >= 8.9.3 writes config.xml with pugixml, older versions with TinyXml.
void DetectNppVersion()
{
    LRESULT v = ::SendMessageW(g.npp._nppHandle, NPPM_GETNPPVERSION, TRUE, 0);
    int major = HIWORD(v);
    int minor = LOWORD(v); // zero padded: 8.9.3 -> 930
    g.escapeStyle = (major > 8 || (major == 8 && minor >= 930)) ? EscapeStyle::Standard : EscapeStyle::TinyXml;
}

// ------------------------------------------------------------------ UI language

// Before NPPN_READY: nativeLang.xml next to config.xml holds the selected localization
// (<NotepadPlus><Native-Langue filename="korean.xml">). No file means English.
Lang LangFromNativeLangXml()
{
    if (g.configDir.empty())
        return Lang::English;
    std::string text;
    bool exists = false;
    if (!ReadWholeFile(JoinPath(g.configDir, L"nativeLang.xml"), text, exists))
        return Lang::English;
    XmlDoc doc;
    std::string err;
    if (!doc.parse(text, err))
        return Lang::English;
    int nl = doc.firstChild(doc.root(), "Native-Langue");
    if (nl < 0)
        return Lang::English;
    const XmlAttr* fn = doc.at(nl).attr("filename");
    return fn ? LangFromFileName(fn->value.c_str()) : Lang::English;
}

// After NPPN_READY: ask Notepad++ which localization file is in use.
Lang LangFromNpp()
{
    HWND npp = g.npp._nppHandle;
    LRESULT len = ::SendMessageW(npp, NPPM_GETNATIVELANGFILENAME, 0, 0);
    if (len <= 0 || len > 1024)
        return Lang::English;
    std::string name(static_cast<size_t>(len) + 1, '\0');
    ::SendMessageW(npp, NPPM_GETNATIVELANGFILENAME, static_cast<WPARAM>(len + 1), reinterpret_cast<LPARAM>(&name[0]));
    name.resize(strlen(name.c_str()));
    return LangFromFileName(FromUtf8(name).c_str());
}

// ------------------------------------------------------------------ exit cleanup

// The original is backed up once. A backup made by the earlier NppLocalSession builds counts too
// (it holds the real original; a new backup now would only copy an already cleaned file).
bool BackupOriginalOnce(const std::wstring& path, std::wstring& err)
{
    if (::GetFileAttributesW((path + kLegacyBackupSuffix).c_str()) != INVALID_FILE_ATTRIBUTES)
        return true;
    return BackupOnce(path, kBackupSuffix, err);
}

// Moves NppLocalSession.ini/.log to the new names if the new files do not exist yet.
void MigrateLegacyFiles()
{
    const std::wstring oldIni = JoinPath(g.cfgDir, kLegacyIniName);
    if (::GetFileAttributesW(oldIni.c_str()) != INVALID_FILE_ATTRIBUTES &&
        ::GetFileAttributesW(g.iniPath.c_str()) == INVALID_FILE_ATTRIBUTES)
        ::MoveFileExW(oldIni.c_str(), g.iniPath.c_str(), MOVEFILE_COPY_ALLOWED);
    const std::wstring oldLog = JoinPath(g.cfgDir, kLegacyLogName);
    if (::GetFileAttributesW(oldLog.c_str()) != INVALID_FILE_ATTRIBUTES &&
        ::GetFileAttributesW(g.logPath.c_str()) == INVALID_FILE_ATTRIBUTES)
        ::MoveFileExW(oldLog.c_str(), g.logPath.c_str(), MOVEFILE_COPY_ALLOWED);
}

// quiet: runtime cleanup (may run often) - a log line is written only when it differs from the last one
void SessionLog(const std::wstring& line, bool quiet)
{
    if (quiet && line == g.lastSessionLog)
        return;
    g.lastSessionLog = line;
    Log(line);
}

void CleanSessionFile(NetPathClassifier& cls, std::vector<std::wstring>& removed, const wchar_t* when = L"", bool quiet = false)
{
    std::string in;
    bool exists = false;
    if (!ReadWholeFile(g.sessionPath, in, exists))
    {
        if (exists)
            Log(L"session: cannot read, left untouched - " + g.sessionPath);
        return;
    }
    SessionCleanResult r = CleanSessionXml(in, cls);
    if (!r.ok)
    {
        Log(L"session: " + FromUtf8(r.err) + L" - file left untouched");
        return;
    }
    if (!r.keptDirty.empty())
        SessionLog(std::wstring(L"session") + when + L": kept (unsaved changes) - " + JoinList(r.keptDirty), quiet);
    if (r.output == in)
        return;

    std::wstring err;
    if (!BackupOriginalOnce(g.sessionPath, err) || !ReplaceFileAtomically(g.sessionPath, r.output, in, err))
    {
        Log(L"session: " + err + L" - original kept");
        return;
    }
    removed = r.removed;
    SessionLog(std::wstring(L"session") + when + L": removed " + std::to_wstring(r.removed.size()) + L" network file(s) - " +
                   JoinList(r.removed), quiet);
}

// session.xml only, while Notepad++ runs (start, and every time Notepad++ writes it)
void RunSessionCleanup(const wchar_t* when, bool quiet)
{
    if (!g.cfg.session || g.sessionPath.empty())
        return;
    try
    {
        NetPathClassifier cls;
        std::vector<std::wstring> removed;
        CleanSessionFile(cls, removed, when, quiet);
    }
    catch (...)
    {
        Log(L"exception, session cleanup stopped - file untouched");
    }
}

void CleanConfigFile(NetPathClassifier& cls, const std::vector<std::wstring>& removedFromSession)
{
    std::string in;
    bool exists = false;
    if (!ReadWholeFile(g.configPath, in, exists))
    {
        if (exists)
            Log(L"config: cannot read, left untouched - " + g.configPath);
        return;
    }
    ConfigCleanOptions opt;
    opt.cleanRecent = g.cfg.recent;
    opt.cleanFindPaths = g.cfg.findPaths;
    // Files removed from the session go on top of the recent files list so they are easy to
    // reopen (not when the recent list is being cleaned).
    opt.addToRecent = removedFromSession;
    opt.escapeStyle = g.escapeStyle;

    ConfigCleanResult r = CleanConfigXml(in, opt, cls);
    if (!r.ok)
    {
        Log(L"config: " + FromUtf8(r.err) + L" - file left untouched");
        return;
    }
    if (r.output == in)
        return;

    std::wstring err;
    if (!BackupOriginalOnce(g.configPath, err) || !ReplaceFileAtomically(g.configPath, r.output, in, err))
    {
        Log(L"config: " + err + L" - original kept");
        return;
    }
    Log(L"config: recent files removed " + std::to_wstring(r.recentRemoved) + L", added " +
        std::to_wstring(r.recentAdded) + L"; find folder history removed " + std::to_wstring(r.findRemoved));
}

void RunExitCleanup()
{
    try
    {
        const ULONGLONG t0 = ::GetTickCount64();
        NetPathClassifier cls;
        std::vector<std::wstring> removed;
        if (g.cfg.session && !g.sessionPath.empty())
            CleanSessionFile(cls, removed);
        if (!g.configPath.empty() && (g.cfg.recent || g.cfg.findPaths || !removed.empty()))
            CleanConfigFile(cls, removed);
        const ULONGLONG ms = ::GetTickCount64() - t0;
        if (ms >= 200 || !removed.empty())
            Log(L"exit cleanup took " + std::to_wstring(ms) + L" ms");
    }
    catch (...)
    {
        Log(L"exception, cleanup stopped - remaining files untouched");
    }
}

LRESULT CALLBACK MainWndSubclass(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR)
{
    if (msg == kNppmInternalSaveCurrentSession)
    {
        // Notepad++ writes session.xml while handling it; clean right after (not during exit:
        // the exit cleanup in WM_DESTROY handles that and also fixes config.xml)
        LRESULT res = ::DefSubclassProc(hwnd, msg, wp, lp);
        if (!g.shutdownConfirmed)
            RunSessionCleanup(L" (running)", true);
        return res;
    }
    if (msg == WM_DESTROY)
    {
        // Notepad++ finishes writing config.xml and session.xml right before DestroyWindow.
        if (g.shutdownConfirmed && !g.cleanupDone)
        {
            g.cleanupDone = true;
            RunExitCleanup();
        }
    }
    else if (msg == WM_NCDESTROY)
    {
        ::RemoveWindowSubclass(hwnd, MainWndSubclass, id);
        g.subclassed = false;
    }
    return ::DefSubclassProc(hwnd, msg, wp, lp);
}

// ------------------------------------------------------------------ menu commands

void SetCheck(int index, bool on)
{
    ::SendMessageW(g.npp._nppHandle, NPPM_SETMENUITEMCHECK, static_cast<WPARAM>(g.funcs[index]._cmdID), on ? TRUE : FALSE);
}

void ToggleSession()
{
    g.cfg.session = !g.cfg.session;
    SaveSettings();
    SetCheck(kMenuSession, g.cfg.session);
}

void ToggleRecent()
{
    g.cfg.recent = !g.cfg.recent;
    SaveSettings();
    SetCheck(kMenuRecent, g.cfg.recent);
}

void ToggleFind()
{
    g.cfg.findPaths = !g.cfg.findPaths;
    SaveSettings();
    SetCheck(kMenuFind, g.cfg.findPaths);
}

std::wstring BufferPath(UINT_PTR buf)
{
    HWND npp = g.npp._nppHandle;
    LRESULT len = ::SendMessageW(npp, NPPM_GETFULLPATHFROMBUFFERID, buf, 0);
    if (len <= 0)
        return std::wstring();
    std::wstring s(static_cast<size_t>(len) + 1, L'\0');
    ::SendMessageW(npp, NPPM_GETFULLPATHFROMBUFFERID, buf, reinterpret_cast<LPARAM>(&s[0]));
    s.resize(wcslen(s.c_str()));
    return s;
}

bool CurrentDocModified()
{
    int which = -1;
    ::SendMessageW(g.npp._nppHandle, NPPM_GETCURRENTSCINTILLA, 0, reinterpret_cast<LPARAM>(&which));
    HWND sci = (which == 1) ? g.npp._scintillaSecondHandle : g.npp._scintillaMainHandle;
    return ::SendMessageW(sci, SCI_GETMODIFY, 0, 0) != 0;
}

void CloseNetworkFilesNow()
{
    HWND npp = g.npp._nppHandle;
    NetPathClassifier cls;
    const UINT_PTR current = static_cast<UINT_PTR>(::SendMessageW(npp, NPPM_GETCURRENTBUFFERID, 0, 0));
    int closed = 0;
    std::vector<std::wstring> dirty;

    for (int view = MAIN_VIEW; view <= SUB_VIEW; ++view)
    {
        int n = static_cast<int>(::SendMessageW(npp, NPPM_GETNBOPENFILES, 0, view == MAIN_VIEW ? PRIMARY_VIEW : SECOND_VIEW));
        for (int i = n - 1; i >= 0; --i)
        {
            UINT_PTR buf = static_cast<UINT_PTR>(::SendMessageW(npp, NPPM_GETBUFFERIDFROMPOS, i, view));
            if (!buf)
                continue;
            std::wstring path = BufferPath(buf);
            if (!cls.isNetwork(path))
                continue;
            ::SendMessageW(npp, NPPM_ACTIVATEDOC, view, i);
            if (CurrentDocModified())
            {
                bool seen = false;
                for (const std::wstring& d : dirty)
                    seen = seen || d == path;
                if (!seen)
                    dirty.push_back(path);
                continue;
            }
            ::SendMessageW(npp, NPPM_MENUCOMMAND, 0, IDM_FILE_CLOSE);
            ++closed;
        }
    }

    if (current)
    {
        LRESULT pos = ::SendMessageW(npp, NPPM_GETPOSFROMBUFFERID, current, MAIN_VIEW);
        if (pos != -1)
            ::SendMessageW(npp, NPPM_ACTIVATEDOC, (pos >> 30) & 0x3, pos & 0x3FFFFFFF);
    }

    std::wstring msg;
    if (closed == 0 && dirty.empty())
    {
        msg = T(Str::CloseNoneOpen);
    }
    else
    {
        wchar_t buf[128];
        swprintf_s(buf, T(Str::CloseClosedFmt), closed);
        msg = buf;
    }
    if (!dirty.empty())
    {
        msg += L"\n\n";
        msg += T(Str::CloseKeptDirty);
        msg += L"\n";
        for (const std::wstring& d : dirty)
            msg += L"  " + d + L"\n";
    }
    ::MessageBoxW(npp, msg.c_str(), T(Str::PluginName), MB_OK | MB_ICONINFORMATION);
}

void ShowAbout()
{
    // same line in every UI language
    static const wchar_t kDeveloper[] = L"developed by : KangSinJung(mhkang25@gmail.com)";
    std::wstring msg = std::wstring(T(Str::PluginName)) + L" " NRR_VERSION_W L"\n" + kDeveloper + L"\n\n" +
                       T(Str::AboutBody) + L"\n\n" +
                       T(Str::AboutSettings) + g.iniPath + L"\n" + T(Str::AboutLog) + g.logPath + L"\n" +
                       T(Str::AboutSession) + (g.sessionPath.empty() ? std::wstring(T(Str::Unknown)) : g.sessionPath);
    ::MessageBoxW(g.npp._nppHandle, msg.c_str(), T(Str::PluginName), MB_OK | MB_ICONINFORMATION);
}

const Str kMenuText[kMenuCount] = {Str::MenuSession, Str::MenuRecent, Str::MenuFind, Str::Count,
                                   Str::MenuCloseNow, Str::Count, Str::MenuAbout};

void SetItem(int index, PFUNCPLUGINCMD fn, bool checked)
{
    FuncItem& f = g.funcs[index];
    const wchar_t* text = kMenuText[index] == Str::Count ? L"" : T(kMenuText[index]);
    wcsncpy_s(f._itemName, text, _TRUNCATE);
    f._pFunc = fn;
    f._init2Check = checked;
    f._pShKey = nullptr;
}

void BuildMenu()
{
    SetItem(kMenuSession, ToggleSession, g.cfg.session);
    SetItem(kMenuRecent, ToggleRecent, g.cfg.recent);
    SetItem(kMenuFind, ToggleFind, g.cfg.findPaths);
    SetItem(kMenuSep1, nullptr, false);
    SetItem(kMenuCloseNow, CloseNetworkFilesNow, false);
    SetItem(kMenuSep2, nullptr, false);
    SetItem(kMenuAbout, ShowAbout, false);
    g.menuName = T(Str::PluginName);
}

// Re-labels the already created menu after the UI language changed.
void RelabelMenu()
{
    HMENU plugins = reinterpret_cast<HMENU>(::SendMessageW(g.npp._nppHandle, NPPM_GETMENUHANDLE, NPPPLUGINMENU, 0));
    if (!plugins)
        return;

    const bool checks[kMenuCount] = {g.cfg.session, g.cfg.recent, g.cfg.findPaths, false, false, false, false};
    for (int i = 0; i < kMenuCount; ++i)
    {
        if (kMenuText[i] == Str::Count)
            continue;
        UINT id = static_cast<UINT>(g.funcs[i]._cmdID);
        ::ModifyMenuW(plugins, id, MF_BYCOMMAND | MF_STRING | (checks[i] ? MF_CHECKED : MF_UNCHECKED), id, T(kMenuText[i]));
        wcsncpy_s(g.funcs[i]._itemName, T(kMenuText[i]), _TRUNCATE);
    }

    // the submenu title
    const std::wstring newName = T(Str::PluginName);
    int count = ::GetMenuItemCount(plugins);
    for (int pos = 0; pos < count; ++pos)
    {
        HMENU sub = ::GetSubMenu(plugins, pos);
        if (!sub)
            continue;
        wchar_t text[128] = {0};
        ::GetMenuStringW(plugins, static_cast<UINT>(pos), text, _countof(text), MF_BYPOSITION);
        if (g.menuName == text)
        {
            ::ModifyMenuW(plugins, static_cast<UINT>(pos), MF_BYPOSITION | MF_POPUP | MF_STRING,
                          reinterpret_cast<UINT_PTR>(sub), newName.c_str());
            break;
        }
    }
    g.menuName = newName;
    ::DrawMenuBar(g.npp._nppHandle);
}

void ApplyLang(Lang lang)
{
    if (lang == CurrentLang())
        return;
    SetLang(lang);
    RelabelMenu();
}

} // namespace

// ------------------------------------------------------------------ Notepad++ plugin entry points

BOOL APIENTRY DllMain(HINSTANCE hInst, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        g.hInst = hInst;
        ::DisableThreadLibraryCalls(hInst);
    }
    return TRUE;
}

extern "C" __declspec(dllexport) void setInfo(NppData data)
{
    g.npp = data;

    wchar_t buf[MAX_PATH * 4] = {0};
    if (::SendMessageW(g.npp._nppHandle, NPPM_GETPLUGINSCONFIGDIR, _countof(buf), reinterpret_cast<LPARAM>(buf)) && buf[0])
    {
        g.cfgDir = buf;
        g.iniPath = JoinPath(g.cfgDir, kIniName);
        g.logPath = JoinPath(g.cfgDir, kLogName);
        MigrateLegacyFiles();
        LoadSettings();
        ResolvePaths();
        // The session of this start is already in memory (see the top of this file); clean the
        // file so a kill or crash before the next write does not bring the network files back.
        RunSessionCleanup(L" (start)", false);
    }
    DetectNppVersion();
    SetLang(LangFromNativeLangXml());
    BuildMenu();
}

extern "C" __declspec(dllexport) const wchar_t* getName()
{
    return T(Str::PluginName);
}

extern "C" __declspec(dllexport) FuncItem* getFuncsArray(int* nbF)
{
    *nbF = kMenuCount;
    return g.funcs;
}

extern "C" __declspec(dllexport) void beNotified(SCNotification* n)
{
    if (!n || n->nmhdr.hwndFrom != g.npp._nppHandle)
        return;
    switch (n->nmhdr.code)
    {
    case NPPN_READY:
        if (!g.subclassed && ::SetWindowSubclass(g.npp._nppHandle, MainWndSubclass, kSubclassId, 0))
            g.subclassed = true;
        if (!g.subclassed)
            Log(L"subclassing the main window failed - no cleanup on exit");
        ApplyLang(LangFromNpp());
        break;
    case NPPN_NATIVELANGCHANGED:
        ApplyLang(LangFromNpp());
        break;
    case NPPN_SHUTDOWN:
        g.shutdownConfirmed = true;
        break;
    case NPPN_CANCELSHUTDOWN:
        g.shutdownConfirmed = false;
        break;
    default:
        break;
    }
}

extern "C" __declspec(dllexport) LRESULT messageProc(UINT, WPARAM, LPARAM)
{
    return TRUE;
}

extern "C" __declspec(dllexport) BOOL isUnicode()
{
    return TRUE;
}
