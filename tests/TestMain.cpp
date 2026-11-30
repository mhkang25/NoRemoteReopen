// No Remote Reopen - a Notepad++ plugin
// Copyright (C) 2026 mhkang25
// SPDX-License-Identifier: GPL-3.0-or-later

// NoRemoteReopen unit tests. build.ps1 builds and runs them.
// Set NRR_TEST_REMOTE_DRIVE=Y to also check that drive Y: is classified as a network drive.

#include <windows.h>

#include <cstdio>
#include <string>
#include <vector>

#include "Cleaner.h"
#include "MiniXml.h"
#include "NetPath.h"
#include "Strings.h"

using namespace nrr;

static int g_fail = 0;
static int g_pass = 0;

#define CHECK(cond)                                                    \
    do                                                                 \
    {                                                                  \
        if (cond)                                                      \
            ++g_pass;                                                  \
        else                                                           \
        {                                                              \
            ++g_fail;                                                  \
            std::printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); \
        }                                                              \
    } while (0)

static std::string Lines(std::initializer_list<const char*> lines)
{
    std::string s;
    for (const char* l : lines)
    {
        s += l;
        s += "\r\n";
    }
    return s;
}

// ------------------------------------------------------------------ parser

static void TestParser()
{
    std::puts("[parser]");
    XmlDoc d;
    std::string err;

    std::string ok = "\xEF\xBB\xBF<?xml version=\"1.0\" encoding=\"UTF-8\" ?>\r\n<!-- c -->\r\n"
                     "<A x='1' y=\"&#xD55C;&#xAE00;&amp;&lt;&#65;\"><B/><![CDATA[<raw>]]>t&gt;<C k=\"v\"></C></A>\r\n";
    CHECK(d.parse(ok, err));
    CHECK(d.at(d.root()).name == "A");
    CHECK(d.at(d.root()).attr("y")->value == L"\uD55C\uAE00&<A");
    CHECK(d.childrenNamed(d.root(), "B").size() == 1);
    int c = d.firstChild(d.root(), "C");
    CHECK(c >= 0 && ok.substr(d.at(c).begin, d.at(c).end - d.at(c).begin) == "<C k=\"v\"></C>");
    // raw attribute range
    const XmlAttr* y = d.at(d.root()).attr("y");
    CHECK(ok.substr(y->rawBegin, y->rawEnd - y->rawBegin) == "&#xD55C;&#xAE00;&amp;&lt;&#65;");
    // surrogate halves (TinyXml style), full code point (pugixml style) and raw UTF-8
    CHECK(d.parse("<A p=\"&#xD83D;&#xDE00;\" r=\"&#x1F600;\" q=\"\xED\x95\x9C\"/>", err));
    CHECK(d.at(d.root()).attr("p")->value == L"\U0001F600");
    CHECK(d.at(d.root()).attr("r")->value == L"\U0001F600");
    CHECK(d.at(d.root()).attr("q")->value == L"\uD55C");

    const char* bad[] = {
        "<A><B></A></B>",
        "<A x=\"1></A>",
        "<!DOCTYPE A><A/>",
        "<A x=\"&bogus;\"/>",
        "<A x=\"1\" x=\"2\"/>",
        "<A/><B/>",
        "<A x=\"a<b\"/>",
        "<A>",
        "",
        "<A x=\"\xC3\"/>",
        "<A x=\"&#0;\"/>",
        "<A>&</A>",
        "<A x=\"1\"y=\"2\"/>",
    };
    for (const char* b : bad)
    {
        bool parsed = d.parse(b, err);
        if (parsed)
            std::printf("  accepted bad XML: %s\n", b);
        CHECK(!parsed);
    }

    CHECK(NppAttrEscape(L"C:\\\uD55C&\"<>'x") == "C:\\&#xD55C;&amp;&quot;&lt;&gt;&apos;x");
    // non-BMP: TinyXml style keeps surrogate halves, Standard (pugixml) writes one code point
    CHECK(NppAttrEscape(L"a\U0001F600", EscapeStyle::TinyXml) == "a&#xD83D;&#xDE00;");
    CHECK(NppAttrEscape(L"a\U0001F600", EscapeStyle::Standard) == "a&#x1F600;");
    CHECK(NppAttrEscape(L"\uD55C", EscapeStyle::Standard) == "&#xD55C;");
    CHECK(d.parse("<A p=\"" + NppAttrEscape(L"x\U0001F600", EscapeStyle::Standard) + "\"/>", err) &&
          d.at(d.root()).attr("p")->value == L"x\U0001F600");
}

// ------------------------------------------------------------------ strings

static void TestStrings()
{
    std::puts("[strings]");
    CHECK(LangFromFileName(L"korean.xml") == Lang::Korean);
    CHECK(LangFromFileName(L"KOREAN.XML") == Lang::Korean);
    CHECK(LangFromFileName(L"english.xml") == Lang::English);
    CHECK(LangFromFileName(nullptr) == Lang::English);
    SetLang(Lang::English);
    CHECK(std::wstring(T(Str::PluginName)) == L"No Remote Reopen");
    SetLang(Lang::Korean);
    CHECK(std::wstring(T(Str::PluginName)) == L"\uC6D0\uACA9 \uD30C\uC77C \uB2E4\uC2DC \uC548 \uC5F4\uAE30"); // \uC6D0\uACA9 \uD30C\uC77C \uB2E4\uC2DC \uC548 \uC5F4\uAE30
    for (int i = 0; i < static_cast<int>(Str::Count); ++i)
        CHECK(T(static_cast<Str>(i))[0] != L'\0');
    SetLang(Lang::English);
}

// ------------------------------------------------------------------ path classification

static void TestNetPath()
{
    std::puts("[network path classification]");
    NetPathClassifier cls;
    CHECK(cls.isNetwork(L"\\\\192.0.2.10\\home\\a.txt"));
    CHECK(cls.isNetwork(L"\\\\server\\share"));
    CHECK(cls.isNetwork(L"//server/share/x.txt"));
    CHECK(cls.isNetwork(L"\\\\?\\UNC\\server\\share\\x.txt"));
    CHECK(cls.isNetwork(L"\\\\?\\GLOBALROOT\\Device\\Mup\\server\\share\\x.txt"));
    CHECK(!cls.isNetwork(L"\\\\?\\C:\\long\\path.txt"));
    CHECK(!cls.isNetwork(L"\\\\?\\Volume{00000000-0000-0000-0000-000000000000}\\x.txt"));
    CHECK(!cls.isNetwork(L"C:\\Windows\\win.ini"));
    CHECK(!cls.isNetwork(L"c:/windows/win.ini"));
    CHECK(!cls.isNetwork(L"new 1"));
    CHECK(!cls.isNetwork(L"\uC0C8\uB85C\uC6B4 1"));
    CHECK(!cls.isNetwork(L""));
    CHECK(!cls.isNetwork(L"x"));

    CHECK(ClassifyDeviceTarget(L"\\Device\\LanmanRedirector\\;Z:0000000000012345\\fileserver\\home") == 1);
    CHECK(ClassifyDeviceTarget(L"\\Device\\Mup\\;RdpDr\\;:1\\tsclient\\C") == 1);
    CHECK(ClassifyDeviceTarget(L"\\??\\UNC\\server\\share") == 1);
    CHECK(ClassifyDeviceTarget(L"\\Device\\HarddiskVolume3") == 0);
    CHECK(ClassifyDeviceTarget(L"\\Device\\CdRom0") == 0);
    CHECK(ClassifyDeviceTarget(L"\\Device\\SomethingElse") == -1);

    // an undefined drive that is not a remembered network drive is local
    DWORD mask = ::GetLogicalDrives();
    for (int i = 25; i >= 3; --i)
    {
        if (mask & (1u << i))
            continue;
        wchar_t key[] = L"Network\\X";
        key[8] = static_cast<wchar_t>(L'A' + i);
        HKEY h;
        if (::RegOpenKeyExW(HKEY_CURRENT_USER, key, 0, KEY_READ, &h) == ERROR_SUCCESS)
        {
            ::RegCloseKey(h);
            continue;
        }
        std::wstring p = std::wstring(1, static_cast<wchar_t>(L'A' + i)) + L":\\x.txt";
        DWORD t0 = ::GetTickCount();
        CHECK(!cls.isNetwork(p));
        CHECK(::GetTickCount() - t0 < 1000);
        break;
    }

    wchar_t env[8] = {0};
    if (::GetEnvironmentVariableW(L"NRR_TEST_REMOTE_DRIVE", env, 8) && env[0])
    {
        std::wstring p = std::wstring(1, env[0]) + L":\\x.txt";
        DWORD t0 = ::GetTickCount();
        bool r = cls.isNetwork(p);
        std::printf("  %lc: classified %s (%lu ms)\n", env[0], r ? "network" : "local", ::GetTickCount() - t0);
        CHECK(r);
    }
}

// ------------------------------------------------------------------ session.xml

static void TestSession()
{
    std::puts("[session.xml]");
    NetPathClassifier cls;

    const std::string head = Lines({
        "<?xml version=\"1.0\" encoding=\"UTF-8\" ?>",
        "<NotepadPlus>",
        "    <Session activeView=\"0\">",
        "        <mainView activeIndex=\"2\">",
    });
    const std::string local = Lines({"            <File firstVisibleLine=\"0\" lang=\"None (Normal Text)\" encoding=\"-1\" "
                                     "filename=\"C:\\&#xB85C;&#xCEEC;\\a.txt\" backupFilePath=\"\" tabColourId=\"-1\" />"});
    const std::string net1 = Lines({
        "            <File firstVisibleLine=\"5\" filename=\"\\\\fileserver\\share\\&#xD55C;&#xAE00;.txt\" backupFilePath=\"\">",
        "                <Mark line=\"3\" />",
        "                <Fold line=\"10\" />",
        "            </File>",
    });
    const std::string untitled = Lines({"            <File filename=\"new 1\" backupFilePath=\"C:\\npp\\backup\\new 1@2026-11-30_150000\" />"});
    const std::string netDirty = Lines({"            <File filename=\"\\\\?\\UNC\\srv\\x\\b.txt\" backupFilePath=\"C:\\npp\\backup\\b.txt@2026-11-30_150001\" />"});
    const std::string longLocal = Lines({"            <File filename=\"\\\\?\\C:\\long\\c.txt\" backupFilePath=\"\" />"});
    const std::string mid = Lines({"        </mainView>", "        <subView activeIndex=\"0\">"});
    const std::string net2 = Lines({"            <File filename=\"//srv/share/d.txt\" backupFilePath=\"\" />"});
    const std::string tail = Lines({"        </subView>", "    </Session>", "</NotepadPlus>"});

    std::string in = head + local + net1 + untitled + netDirty + longLocal + mid + net2 + tail;
    SessionCleanResult r = CleanSessionXml(in, cls);
    CHECK(r.ok);
    CHECK(r.removed.size() == 2);
    CHECK(r.keptDirty.size() == 1 && r.keptDirty[0] == L"\\\\?\\UNC\\srv\\x\\b.txt");

    // activeIndex 2 ("new 1") -> 1; everything except the removed lines is byte-identical.
    // Removal starts at the line break before the element, so the break after the last child stays.
    std::string headFixed = head;
    headFixed.replace(headFixed.find("activeIndex=\"2\""), 15, "activeIndex=\"1\"");
    std::string expected = headFixed + local + untitled + netDirty + longLocal + mid + tail;
    if (r.output != expected)
        std::printf("  --- got ---\n%s\n  --- expected ---\n%s\n", r.output.c_str(), expected.c_str());
    CHECK(r.output == expected);

    // if the active view becomes empty, switch to the other view
    std::string in2 = in;
    in2.replace(in2.find("activeView=\"0\""), 14, "activeView=\"1\"");
    SessionCleanResult r2 = CleanSessionXml(in2, cls);
    CHECK(r2.ok && r2.output.find("activeView=\"0\"") != std::string::npos);

    // removed active tab that was last -> previous tab
    std::string in3 = head + local + net1 + mid + tail;
    in3.replace(in3.find("activeIndex=\"2\""), 15, "activeIndex=\"1\"");
    SessionCleanResult r3 = CleanSessionXml(in3, cls);
    CHECK(r3.ok && r3.output.find("<mainView activeIndex=\"0\">") != std::string::npos);
    // active 2 (longLocal) -> 1 because net1 before it is removed
    std::string in4 = head + local + net1 + longLocal + mid + tail;
    SessionCleanResult r4 = CleanSessionXml(in4, cls);
    CHECK(r4.ok && r4.output.find("<mainView activeIndex=\"1\">") != std::string::npos);

    // nothing to change -> unchanged
    std::string in5 = head + local + untitled + mid + tail;
    SessionCleanResult r5 = CleanSessionXml(in5, cls);
    CHECK(r5.ok && r5.output == in5 && r5.removed.empty());

    // broken file -> failure (the caller leaves the file alone)
    SessionCleanResult r6 = CleanSessionXml(in.substr(0, in.size() / 2), cls);
    CHECK(!r6.ok && r6.output.empty());
    SessionCleanResult r7 = CleanSessionXml("<Other/>", cls);
    CHECK(!r7.ok);
    // no Session -> unchanged
    SessionCleanResult r8 = CleanSessionXml("<NotepadPlus />", cls);
    CHECK(r8.ok && r8.output == "<NotepadPlus />");

    // pugixml style (Notepad++ 8.9.3+): raw UTF-8 paths, self-closing empty subView
    std::string pugi = Lines({
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>",
        "<NotepadPlus>",
        "    <Session activeView=\"0\">",
        "        <mainView activeIndex=\"1\">",
        "            <File filename=\"C:\\\xEB\xA1\x9C\xEC\xBB\xAC\\a.txt\" backupFilePath=\"\" />",
        "            <File filename=\"\\\\srv\\\xED\x95\x9C.txt\" backupFilePath=\"\" />",
        "        </mainView>",
        "        <subView activeIndex=\"0\" />",
        "    </Session>",
        "</NotepadPlus>",
    });
    SessionCleanResult r9 = CleanSessionXml(pugi, cls);
    CHECK(r9.ok && r9.removed.size() == 1 && r9.removed[0] == L"\\\\srv\\\uD55C.txt");
    CHECK(r9.output.find("C:\\\xEB\xA1\x9C\xEC\xBB\xAC\\a.txt") != std::string::npos);
    CHECK(r9.output.find("<mainView activeIndex=\"0\">") != std::string::npos);
}

// ------------------------------------------------------------------ config.xml

static std::vector<std::wstring> HistoryOf(const std::string& xml)
{
    std::vector<std::wstring> r;
    XmlDoc d;
    std::string err;
    if (!d.parse(xml, err))
        return r;
    for (int f : d.childrenNamed(d.firstChild(d.root(), "History"), "File"))
        r.push_back(d.at(f).attr("filename")->value);
    return r;
}

static std::vector<std::wstring> FindPathsOf(const std::string& xml)
{
    std::vector<std::wstring> r;
    XmlDoc d;
    std::string err;
    if (!d.parse(xml, err))
        return r;
    for (int f : d.childrenNamed(d.firstChild(d.root(), "FindHistory"), "Path"))
        r.push_back(d.at(f).attr("name")->value);
    return r;
}

static void TestConfig()
{
    std::puts("[config.xml]");
    NetPathClassifier cls;
    const std::string cfg = Lines({
        "<?xml version=\"1.0\" encoding=\"UTF-8\" ?>",
        "<NotepadPlus>",
        "    <GUIConfigs>",
        "        <GUIConfig name=\"ToolBar\" visible=\"yes\">small</GUIConfig>",
        "    </GUIConfigs>",
        "    <FindHistory nbMaxFindHistoryPath=\"10\" matchWord=\"no\">",
        "        <Path name=\"\\\\fileserver\\src\" />",
        "        <Path name=\"D:\\&#xC5C5;&#xBB34;\" />",
        "        <Filter name=\"*.cs\" />",
        "        <Find name=\"\\\\not-a-path\" />",
        "    </FindHistory>",
        "    <History nbMaxFile=\"3\" inSubMenu=\"no\" customLength=\"-1\">",
        "        <File filename=\"C:\\old.txt\" />",
        "        <File filename=\"\\\\srv\\share\\n.txt\" />",
        "        <File filename=\"C:\\newest.txt\" />",
        "    </History>",
        "</NotepadPlus>",
    });

    // 1) no options and nothing to add -> unchanged
    ConfigCleanOptions o0;
    ConfigCleanResult r0 = CleanConfigXml(cfg, o0, cls);
    CHECK(r0.ok && r0.output == cfg);

    // 2) find folders only: only network Path entries go; a \\ string under Find stays
    ConfigCleanOptions o1;
    o1.cleanFindPaths = true;
    ConfigCleanResult r1 = CleanConfigXml(cfg, o1, cls);
    CHECK(r1.ok && r1.findRemoved == 1);
    CHECK(FindPathsOf(r1.output) == std::vector<std::wstring>{L"D:\\\uC5C5\uBB34"});
    CHECK(r1.output.find("<Find name=\"\\\\not-a-path\" />") != std::string::npos);
    CHECK(r1.output.find("D:\\&#xC5C5;&#xBB34;") != std::string::npos);

    // 3) clean recent files (and add nothing while doing so)
    ConfigCleanOptions o2;
    o2.cleanRecent = true;
    o2.addToRecent = {L"\\\\srv\\share\\ignored.txt"};
    ConfigCleanResult r2 = CleanConfigXml(cfg, o2, cls);
    CHECK(r2.ok && r2.recentRemoved == 1 && r2.recentAdded == 0);
    CHECK(HistoryOf(r2.output) == (std::vector<std::wstring>{L"C:\\old.txt", L"C:\\newest.txt"}));

    // 4) files removed from the session go on top (end of the list); max 3, so the oldest drop out
    ConfigCleanOptions o3;
    o3.addToRecent = {L"Z:\\\uD55C\uAE00 & <x>.txt", L"\\\\srv\\share\\N.TXT"};
    ConfigCleanResult r3 = CleanConfigXml(cfg, o3, cls);
    CHECK(r3.ok && r3.recentAdded == 2);
    CHECK(HistoryOf(r3.output) ==
          (std::vector<std::wstring>{L"C:\\newest.txt", L"Z:\\\uD55C\uAE00 & <x>.txt", L"\\\\srv\\share\\N.TXT"}));
    CHECK(r3.output.find("        <File filename=\"Z:\\&#xD55C;&#xAE00; &amp; &lt;x&gt;.txt\" />\r\n") != std::string::npos);

    // 5) empty <History ... />
    std::string cfgEmpty = Lines({"<NotepadPlus>", "    <History nbMaxFile=\"10\" />", "</NotepadPlus>"});
    ConfigCleanOptions o4;
    o4.addToRecent = {L"\\\\a\\b\\c.txt"};
    ConfigCleanResult r4 = CleanConfigXml(cfgEmpty, o4, cls);
    CHECK(r4.ok && HistoryOf(r4.output) == std::vector<std::wstring>{L"\\\\a\\b\\c.txt"});
    CHECK(r4.output == Lines({"<NotepadPlus>", "    <History nbMaxFile=\"10\" >", "        <File filename=\"\\\\a\\b\\c.txt\" />",
                              "    </History>", "</NotepadPlus>"}));

    // 6) nbMaxFile=0 -> nothing added
    std::string cfgZero = Lines({"<NotepadPlus>", "    <History nbMaxFile=\"0\" />", "</NotepadPlus>"});
    ConfigCleanResult r5 = CleanConfigXml(cfgZero, o4, cls);
    CHECK(r5.ok && r5.output == cfgZero);

    // 7) broken config -> failure
    ConfigCleanResult r6 = CleanConfigXml(cfg.substr(0, 100), o1, cls);
    CHECK(!r6.ok);

    // 8) escape style follows the option (pugixml: one code point for non-BMP)
    ConfigCleanOptions o5;
    o5.addToRecent = {L"\\\\a\\\U0001F600.txt"};
    o5.escapeStyle = EscapeStyle::Standard;
    ConfigCleanResult r7 = CleanConfigXml(cfgEmpty, o5, cls);
    CHECK(r7.ok && r7.output.find("&#x1F600;") != std::string::npos);
    o5.escapeStyle = EscapeStyle::TinyXml;
    ConfigCleanResult r8 = CleanConfigXml(cfgEmpty, o5, cls);
    CHECK(r8.ok && r8.output.find("&#xD83D;&#xDE00;") != std::string::npos);
}

// ------------------------------------------------------------------ file replacement

static void TestFiles()
{
    std::puts("[file replacement]");
    wchar_t tmpDir[MAX_PATH];
    ::GetTempPathW(MAX_PATH, tmpDir);
    std::wstring dir = std::wstring(tmpDir) + L"nrr_test_" + std::to_wstring(::GetCurrentProcessId());
    ::CreateDirectoryW(dir.c_str(), nullptr);
    std::wstring f = dir + L"\\session.xml";

    HANDLE h = ::CreateFileW(f.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    DWORD w;
    ::WriteFile(h, "old", 3, &w, nullptr);
    ::CloseHandle(h);

    std::wstring err;
    CHECK(BackupOnce(f, L".bak", err));
    CHECK(ReplaceFileAtomically(f, "new", "old", err));
    std::string s;
    bool exists;
    CHECK(ReadWholeFile(f, s, exists) && s == "new");
    CHECK(ReadWholeFile(f + L".bak", s, exists) && s == "old");
    // backup only the first time
    CHECK(BackupOnce(f, L".bak", err));
    CHECK(ReadWholeFile(f + L".bak", s, exists) && s == "old");
    // original changed meanwhile -> give up
    CHECK(!ReplaceFileAtomically(f, "newer", "old", err));
    CHECK(ReadWholeFile(f, s, exists) && s == "new");
    CHECK(::GetFileAttributesW((f + L".nrr-tmp").c_str()) == INVALID_FILE_ATTRIBUTES);
    // missing file
    CHECK(!ReadWholeFile(dir + L"\\none.xml", s, exists) && !exists);

    ::DeleteFileW(f.c_str());
    ::DeleteFileW((f + L".bak").c_str());
    ::RemoveDirectoryW(dir.c_str());
}

int main()
{
    ::SetConsoleOutputCP(CP_UTF8);
    std::printf("NrrTests (%s)\n", sizeof(void*) == 8 ? "x64" : "x86");
    TestParser();
    TestStrings();
    TestNetPath();
    TestSession();
    TestConfig();
    TestFiles();
    std::printf("\npassed %d, failed %d\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
