// No Remote Reopen - a Notepad++ plugin
// Copyright (C) 2026 mhkang25
// SPDX-License-Identifier: GPL-3.0-or-later

#include "Cleaner.h"

#include "MiniXml.h"
#include "NetPath.h"

#include <windows.h>

#include <cwchar>

namespace nrr {

namespace {

bool SamePath(const std::wstring& a, const std::wstring& b)
{
    return ::CompareStringOrdinal(a.c_str(), static_cast<int>(a.size()), b.c_str(), static_cast<int>(b.size()), TRUE) ==
           CSTR_EQUAL;
}

// The attribute value if it is a non-negative integer, otherwise -1
long ParseIndex(const XmlAttr* a)
{
    if (!a || a->value.empty())
        return -1;
    wchar_t* endp = nullptr;
    long v = std::wcstol(a->value.c_str(), &endp, 10);
    if (!endp || *endp != L'\0' || v < 0)
        return -1;
    return v;
}

std::string DetectEol(const std::string& text)
{
    return text.find("\r\n") != std::string::npos ? "\r\n" : "\n";
}

// Indentation of the element's line (only when just whitespace precedes it)
std::string LineIndent(const std::string& text, size_t elemBegin)
{
    size_t b = elemBegin;
    while (b > 0 && (text[b - 1] == ' ' || text[b - 1] == '\t'))
        --b;
    if (b == 0 || text[b - 1] == '\n')
        return text.substr(b, elemBegin - b);
    return std::string();
}

std::vector<std::wstring> AttrValues(const XmlDoc& doc, const std::vector<int>& elems, const char* attrName)
{
    std::vector<std::wstring> r;
    for (int i : elems)
    {
        const XmlAttr* a = doc.at(i).attr(attrName);
        r.push_back(a ? a->value : std::wstring());
    }
    return r;
}

} // namespace

// ------------------------------------------------------------------ session.xml

SessionCleanResult CleanSessionXml(const std::string& input, NetPathClassifier& cls)
{
    SessionCleanResult res;
    XmlDoc doc;
    std::string err;
    if (!doc.parse(input, err))
    {
        res.err = "session.xml parse error: " + err;
        return res;
    }
    if (doc.at(doc.root()).name != "NotepadPlus")
    {
        res.err = "session.xml root is not NotepadPlus";
        return res;
    }

    int session = doc.firstChild(doc.root(), "Session");
    if (session < 0)
    {
        res.ok = true;
        res.output = input;
        return res;
    }

    static const char* const kViews[2] = {"mainView", "subView"};
    std::vector<TextEdit> edits;
    std::vector<std::wstring> expected[2];
    bool viewPresent[2] = {false, false};
    size_t keptCount[2] = {0, 0};

    for (int v = 0; v < 2; ++v)
    {
        int view = doc.firstChild(session, kViews[v]);
        if (view < 0)
            continue;
        viewPresent[v] = true;
        std::vector<int> files = doc.childrenNamed(view, "File");
        std::vector<bool> remove(files.size(), false);

        for (size_t i = 0; i < files.size(); ++i)
        {
            const XmlElem& f = doc.at(files[i]);
            const XmlAttr* fn = f.attr("filename");
            if (!fn || !cls.isNetwork(fn->value))
                continue;
            const XmlAttr* bp = f.attr("backupFilePath");
            if (bp && !bp->value.empty())
            {
                res.keptDirty.push_back(fn->value);
                continue;
            }
            remove[i] = true;
            res.removed.push_back(fn->value);
        }

        for (size_t i = 0; i < files.size(); ++i)
        {
            const XmlElem& f = doc.at(files[i]);
            if (remove[i])
            {
                edits.push_back(RemoveElementEdit(input, f));
            }
            else
            {
                const XmlAttr* fn = f.attr("filename");
                expected[v].push_back(fn ? fn->value : std::wstring());
                ++keptCount[v];
            }
        }

        // activeIndex: shift by the removed tabs. If the active tab was removed, use the next one (or the previous one).
        const XmlAttr* ai = doc.at(view).attr("activeIndex");
        long oldIdx = ParseIndex(ai);
        if (oldIdx >= 0 && static_cast<size_t>(oldIdx) < files.size())
        {
            size_t before = 0;
            for (size_t i = 0; i < static_cast<size_t>(oldIdx); ++i)
            {
                if (!remove[i])
                    ++before;
            }
            size_t newIdx;
            if (!remove[static_cast<size_t>(oldIdx)])
                newIdx = before;
            else if (before < keptCount[v])
                newIdx = before;
            else
                newIdx = keptCount[v] > 0 ? keptCount[v] - 1 : 0;
            if (newIdx != static_cast<size_t>(oldIdx))
                edits.push_back(TextEdit{ai->rawBegin, ai->rawEnd, std::to_string(newIdx)});
        }
    }

    // activeView: if the active view became empty and the other has tabs, switch to it
    const XmlAttr* av = doc.at(session).attr("activeView");
    long activeView = ParseIndex(av);
    if ((activeView == 0 || activeView == 1) && !res.removed.empty())
    {
        int other = 1 - static_cast<int>(activeView);
        if (keptCount[activeView] == 0 && keptCount[other] > 0)
            edits.push_back(TextEdit{av->rawBegin, av->rawEnd, std::to_string(other)});
    }

    if (edits.empty())
    {
        res.ok = true;
        res.output = input;
        return res;
    }

    if (!ApplyEdits(input, edits, res.output))
    {
        res.err = "overlapping edits (internal error)";
        res.output.clear();
        return res;
    }

    // Verify: re-parse and check that exactly the expected files remain, in order
    XmlDoc check;
    if (!check.parse(res.output, err))
    {
        res.err = "verification failed (parse): " + err;
        res.output.clear();
        return res;
    }
    int s2 = check.firstChild(check.root(), "Session");
    for (int v = 0; v < 2; ++v)
    {
        if (!viewPresent[v])
            continue;
        int view2 = check.firstChild(s2, kViews[v]);
        std::vector<std::wstring> got = AttrValues(check, check.childrenNamed(view2, "File"), "filename");
        if (view2 < 0 || got != expected[v])
        {
            res.err = "verification failed (file list mismatch)";
            res.output.clear();
            return res;
        }
    }
    res.ok = true;
    return res;
}

// ------------------------------------------------------------------ config.xml

ConfigCleanResult CleanConfigXml(const std::string& input, const ConfigCleanOptions& opt, NetPathClassifier& cls)
{
    ConfigCleanResult res;
    XmlDoc doc;
    std::string err;
    if (!doc.parse(input, err))
    {
        res.err = "config.xml parse error: " + err;
        return res;
    }
    if (doc.at(doc.root()).name != "NotepadPlus")
    {
        res.err = "config.xml root is not NotepadPlus";
        return res;
    }

    std::vector<TextEdit> edits;
    const std::string eol = DetectEol(input);

    // ---- recent files <History nbMaxFile="10"><File filename="..."/>... (last = most recent)
    int history = doc.firstChild(doc.root(), "History");
    bool checkHistory = false;
    std::vector<std::wstring> expectedHistory;
    if (history >= 0)
    {
        std::vector<int> files = doc.childrenNamed(history, "File");
        std::vector<std::wstring> names = AttrValues(doc, files, "filename");
        std::vector<bool> remove(files.size(), false);

        if (opt.cleanRecent)
        {
            for (size_t i = 0; i < files.size(); ++i)
            {
                if (!names[i].empty() && cls.isNetwork(names[i]))
                {
                    remove[i] = true;
                    ++res.recentRemoved;
                }
            }
        }

        std::vector<std::wstring> add;
        if (!opt.cleanRecent)
        {
            for (const std::wstring& p : opt.addToRecent)
            {
                if (p.empty())
                    continue;
                bool dup = false;
                for (std::wstring& q : add)
                {
                    if (SamePath(p, q))
                        dup = true;
                }
                if (!dup)
                    add.push_back(p);
            }
        }

        if (!add.empty())
        {
            long nbMax = ParseIndex(doc.at(history).attr("nbMaxFile"));
            if (nbMax < 0)
                nbMax = 10;
            if (add.size() > static_cast<size_t>(nbMax))
                add.erase(add.begin(), add.end() - nbMax);

            // If already listed, drop the old entry and append it again as the most recent
            for (size_t i = 0; i < files.size(); ++i)
            {
                for (const std::wstring& p : add)
                {
                    if (!remove[i] && SamePath(names[i], p))
                        remove[i] = true;
                }
            }
            size_t kept = 0;
            for (size_t i = 0; i < files.size(); ++i)
            {
                if (!remove[i])
                    ++kept;
            }
            // Over the limit: drop the oldest (front) entries
            size_t total = kept + add.size();
            size_t overflow = total > static_cast<size_t>(nbMax) ? total - static_cast<size_t>(nbMax) : 0;
            for (size_t i = 0; i < files.size() && overflow > 0; ++i)
            {
                if (!remove[i])
                {
                    remove[i] = true;
                    --overflow;
                }
            }
        }

        for (size_t i = 0; i < files.size(); ++i)
        {
            if (remove[i])
                edits.push_back(RemoveElementEdit(input, doc.at(files[i])));
            else
                expectedHistory.push_back(names[i]);
        }

        if (!add.empty())
        {
            const XmlElem& h = doc.at(history);
            std::string hIndent = LineIndent(input, h.begin);
            std::string cIndent = files.empty() ? hIndent + "    " : LineIndent(input, doc.at(files[0]).begin);
            if (cIndent.empty())
                cIndent = hIndent + "    ";

            std::string lines;
            for (const std::wstring& p : add)
            {
                lines += cIndent + "<File filename=\"" + NppAttrEscape(p, opt.escapeStyle) + "\" />" + eol;
                expectedHistory.push_back(p);
            }

            if (h.selfClosing)
            {
                // <History nbMaxFile="10" />  ->  <History nbMaxFile="10" >\n  <File .../>\n</History>
                edits.push_back(TextEdit{h.end - 2, h.end, ">" + eol + lines + hIndent + "</History>"});
            }
            else
            {
                size_t l = h.endTagBegin;
                size_t l0 = l;
                while (l0 > 0 && (input[l0 - 1] == ' ' || input[l0 - 1] == '\t'))
                    --l0;
                if (l0 > h.startTagEnd && input[l0 - 1] == '\n')
                    edits.push_back(TextEdit{l0, l0, lines});
                else
                    edits.push_back(TextEdit{l, l, eol + lines + hIndent});
            }
            res.recentAdded = static_cast<int>(add.size());
        }
        checkHistory = true;
    }

    // ---- Find in Files folder history <FindHistory ...><Path name="..."/>
    int findHistory = doc.firstChild(doc.root(), "FindHistory");
    size_t expectedPaths = 0;
    if (findHistory >= 0)
    {
        std::vector<int> paths = doc.childrenNamed(findHistory, "Path");
        for (int pi : paths)
        {
            const XmlAttr* n = doc.at(pi).attr("name");
            if (opt.cleanFindPaths && n && cls.isNetwork(n->value))
            {
                edits.push_back(RemoveElementEdit(input, doc.at(pi)));
                ++res.findRemoved;
            }
            else
            {
                ++expectedPaths;
            }
        }
    }

    if (edits.empty())
    {
        res.ok = true;
        res.output = input;
        return res;
    }
    if (!ApplyEdits(input, edits, res.output))
    {
        res.err = "overlapping edits (internal error)";
        res.output.clear();
        return res;
    }

    XmlDoc check;
    if (!check.parse(res.output, err))
    {
        res.err = "verification failed (parse): " + err;
        res.output.clear();
        return res;
    }
    if (checkHistory)
    {
        int h2 = check.firstChild(check.root(), "History");
        if (h2 < 0 || AttrValues(check, check.childrenNamed(h2, "File"), "filename") != expectedHistory)
        {
            res.err = "verification failed (recent files mismatch)";
            res.output.clear();
            return res;
        }
    }
    if (findHistory >= 0)
    {
        int f2 = check.firstChild(check.root(), "FindHistory");
        if (f2 < 0 || check.childrenNamed(f2, "Path").size() != expectedPaths)
        {
            res.err = "verification failed (find history mismatch)";
            res.output.clear();
            return res;
        }
    }
    res.ok = true;
    return res;
}

// ------------------------------------------------------------------ files

bool ReadWholeFile(const std::wstring& path, std::string& out, bool& exists)
{
    out.clear();
    exists = false;
    HANDLE h = ::CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                             nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE)
    {
        DWORD e = ::GetLastError();
        exists = !(e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND);
        return false;
    }
    exists = true;
    LARGE_INTEGER size{};
    if (!::GetFileSizeEx(h, &size) || size.QuadPart > 64LL * 1024 * 1024)
    {
        ::CloseHandle(h);
        return false;
    }
    out.resize(static_cast<size_t>(size.QuadPart));
    size_t done = 0;
    while (done < out.size())
    {
        DWORD got = 0;
        DWORD want = static_cast<DWORD>(out.size() - done > 0x10000000 ? 0x10000000 : out.size() - done);
        if (!::ReadFile(h, &out[done], want, &got, nullptr) || got == 0)
        {
            ::CloseHandle(h);
            out.clear();
            return false;
        }
        done += got;
    }
    ::CloseHandle(h);
    return true;
}

namespace {

std::wstring LastErrorText(const wchar_t* what)
{
    DWORD e = ::GetLastError();
    wchar_t buf[64];
    swprintf_s(buf, L" (error %lu)", e);
    return std::wstring(what) + buf;
}

} // namespace

bool ReplaceFileAtomically(const std::wstring& path, const std::string& data, const std::string& expectedCurrent,
                           std::wstring& err)
{
    const std::wstring tmp = path + L".nrr-tmp";

    HANDLE h = ::CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE)
    {
        err = LastErrorText(L"cannot create temp file");
        return false;
    }
    size_t done = 0;
    bool ok = true;
    while (done < data.size())
    {
        DWORD wrote = 0;
        DWORD want = static_cast<DWORD>(data.size() - done > 0x10000000 ? 0x10000000 : data.size() - done);
        if (!::WriteFile(h, data.data() + done, want, &wrote, nullptr) || wrote == 0)
        {
            ok = false;
            break;
        }
        done += wrote;
    }
    if (ok && !::FlushFileBuffers(h))
        ok = false;
    if (!ok)
        err = LastErrorText(L"writing temp file failed");
    ::CloseHandle(h);

    std::string verify;
    bool exists = false;
    if (ok && (!ReadWholeFile(tmp, verify, exists) || verify != data))
    {
        ok = false;
        err = L"temp file verification failed (content differs)";
    }

    std::string current;
    if (ok && (!ReadWholeFile(path, current, exists) || current != expectedCurrent))
    {
        ok = false;
        err = L"original changed meanwhile, replacement abandoned";
    }

    if (ok && !::MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
    {
        ok = false;
        err = LastErrorText(L"replacing the original failed");
    }

    if (!ok)
        ::DeleteFileW(tmp.c_str());
    return ok;
}

bool BackupOnce(const std::wstring& path, const std::wstring& suffix, std::wstring& err)
{
    const std::wstring bak = path + suffix;
    if (::GetFileAttributesW(bak.c_str()) != INVALID_FILE_ATTRIBUTES)
        return true;
    if (!::CopyFileW(path.c_str(), bak.c_str(), TRUE))
    {
        if (::GetLastError() == ERROR_FILE_EXISTS)
            return true;
        err = LastErrorText(L"backing up the original failed");
        return false;
    }
    return true;
}

} // namespace nrr
