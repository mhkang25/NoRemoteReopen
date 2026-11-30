// No Remote Reopen - a Notepad++ plugin
// Copyright (C) 2026 mhkang25
// SPDX-License-Identifier: GPL-3.0-or-later

#include "NetPath.h"

#include <windows.h>

#include <cstring>
#include <new>

namespace nrr {

namespace {

wchar_t Upper(wchar_t c)
{
    return (c >= L'a' && c <= L'z') ? static_cast<wchar_t>(c - L'a' + L'A') : c;
}

bool IStartsWith(const std::wstring& s, size_t pos, const wchar_t* prefix)
{
    size_t n = std::wcslen(prefix);
    if (pos + n > s.size())
        return false;
    for (size_t i = 0; i < n; ++i)
    {
        if (Upper(s[pos + i]) != Upper(prefix[i]))
            return false;
    }
    return true;
}

bool IContains(const std::wstring& s, const wchar_t* needle)
{
    size_t n = std::wcslen(needle);
    if (n == 0 || s.size() < n)
        return false;
    for (size_t i = 0; i + n <= s.size(); ++i)
    {
        if (IStartsWith(s, i, needle))
            return true;
    }
    return false;
}

bool IsDriveSpec(const std::wstring& s, size_t pos)
{
    if (pos + 1 >= s.size())
        return false;
    wchar_t c = Upper(s[pos]);
    return c >= L'A' && c <= L'Z' && s[pos + 1] == L':';
}

// ---- GetDriveType with a bounded wait ----

struct DriveTypeJob
{
    volatile LONG refs;
    wchar_t root[4];
    UINT result;
};

DWORD WINAPI DriveTypeThread(void* param)
{
    DriveTypeJob* job = static_cast<DriveTypeJob*>(param);
    job->result = ::GetDriveTypeW(job->root);
    if (::InterlockedDecrement(&job->refs) == 0)
        delete job;
    return 0;
}

// The return value is meaningless when timedOut is set
UINT DriveTypeWithTimeout(wchar_t letter, DWORD timeoutMs, bool& timedOut)
{
    timedOut = false;
    DriveTypeJob* job = new (std::nothrow) DriveTypeJob{2, {letter, L':', L'\\', 0}, DRIVE_UNKNOWN};
    if (!job)
    {
        timedOut = true;
        return DRIVE_UNKNOWN;
    }
    HANDLE th = ::CreateThread(nullptr, 64 * 1024, DriveTypeThread, job, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    if (!th)
    {
        delete job;
        timedOut = true; // cannot check: err on the safe side (network)
        return DRIVE_UNKNOWN;
    }
    DWORD w = ::WaitForSingleObject(th, timeoutMs);
    ::CloseHandle(th);
    UINT r = DRIVE_UNKNOWN;
    if (w == WAIT_OBJECT_0)
    {
        r = job->result;
    }
    else
    {
        timedOut = true;
        // The thread is still running code in this DLL. If Notepad++ unloads the DLL on
        // exit the thread would return into unmapped code, so pin the DLL until process exit.
        HMODULE self = nullptr;
        ::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                             reinterpret_cast<LPCWSTR>(&DriveTypeThread), &self);
    }
    if (::InterlockedDecrement(&job->refs) == 0)
        delete job;
    return r;
}

bool IsRememberedNetworkDrive(wchar_t letter)
{
    wchar_t key[] = L"Network\\X";
    key[8] = letter;
    HKEY h = nullptr;
    if (::RegOpenKeyExW(HKEY_CURRENT_USER, key, 0, KEY_READ, &h) == ERROR_SUCCESS)
    {
        ::RegCloseKey(h);
        return true;
    }
    return false;
}

} // namespace

int ClassifyDeviceTarget(const std::wstring& t)
{
    // network redirectors
    if (IStartsWith(t, 0, L"\\Device\\LanmanRedirector") || IStartsWith(t, 0, L"\\Device\\Mup") ||
        IStartsWith(t, 0, L"\\Device\\WebDavRedirector") || IStartsWith(t, 0, L"\\Device\\RdpDr") ||
        IStartsWith(t, 0, L"\\Device\\P9Rdr") || IStartsWith(t, 0, L"\\??\\UNC\\") ||
        IStartsWith(t, 0, L"\\Device\\WinFsp.Net") || IContains(t, L"Redirector"))
        return 1;
    // common local devices
    if (IStartsWith(t, 0, L"\\Device\\HarddiskVolume") || IStartsWith(t, 0, L"\\Device\\Harddisk") ||
        IStartsWith(t, 0, L"\\Device\\CdRom") || IStartsWith(t, 0, L"\\Device\\Floppy") ||
        IStartsWith(t, 0, L"\\Device\\VhdHardDisk") || IStartsWith(t, 0, L"\\??\\Volume{"))
        return 0;
    return -1;
}

NetPathClassifier::NetPathClassifier(unsigned long driveTypeTimeoutMs) : timeoutMs_(driveTypeTimeoutMs)
{
    std::memset(cache_, -1, sizeof(cache_));
}

bool NetPathClassifier::isNetwork(const std::wstring& rawPath)
{
    if (rawPath.size() < 2)
        return false;

    std::wstring p = rawPath;
    for (wchar_t& c : p)
    {
        if (c == L'/')
            c = L'\\';
    }

    // \\?\..., \\.\...
    if (p.size() >= 4 && p[0] == L'\\' && p[1] == L'\\' && (p[2] == L'?' || p[2] == L'.') && p[3] == L'\\')
    {
        if (IStartsWith(p, 4, L"UNC\\"))
            return true;
        if (IsDriveSpec(p, 4))
            return driveIsRemote(Upper(p[4]), 0);
        if (IStartsWith(p, 4, L"GLOBALROOT\\"))
        {
            std::wstring dev = p.substr(4 + 10); // "\Device\..."
            return ClassifyDeviceTarget(dev) == 1;
        }
        return false; // Volume{GUID}, devices, ... - local
    }

    // \\server\share
    if (p[0] == L'\\' && p[1] == L'\\')
        return true;

    if (IsDriveSpec(p, 0))
        return driveIsRemote(Upper(p[0]), 0);

    return false; // untitled tabs such as "new 1", relative paths
}

bool NetPathClassifier::driveIsRemote(wchar_t letter, int depth)
{
    letter = Upper(letter);
    if (letter < L'A' || letter > L'Z')
        return false;
    signed char& slot = cache_[letter - L'A'];
    if (slot < 0)
        slot = classifyDrive(letter, depth) ? 1 : 0;
    return slot == 1;
}

bool NetPathClassifier::classifyDrive(wchar_t letter, int depth)
{
    wchar_t dev[3] = {letter, L':', 0};
    wchar_t target[1024];
    DWORD n = ::QueryDosDeviceW(dev, target, static_cast<DWORD>(sizeof(target) / sizeof(target[0])));
    if (n == 0)
    {
        if (::GetLastError() == ERROR_FILE_NOT_FOUND)
        {
            // Drive not defined right now. If it is a remembered network drive, opening a
            // file on it would try to reconnect, so treat it as network.
            return IsRememberedNetworkDrive(letter);
        }
        // name too long or another error - fall back to GetDriveType below
    }
    else
    {
        std::wstring t(target); // first target only
        int c = ClassifyDeviceTarget(t);
        if (c >= 0)
            return c == 1;
        // subst: \??\D:\folder
        if (IStartsWith(t, 0, L"\\??\\") && IsDriveSpec(t, 4))
        {
            wchar_t inner = Upper(t[4]);
            if (inner == letter || depth >= 8)
                return false;
            return driveIsRemote(inner, depth + 1);
        }
    }

    bool timedOut = false;
    UINT type = DriveTypeWithTimeout(letter, timeoutMs_, timedOut);
    if (timedOut)
        return true;
    return type == DRIVE_REMOTE;
}

} // namespace nrr
