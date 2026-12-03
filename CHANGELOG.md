# Changelog

## 1.2.0

- ARM64 build (`NoRemoteReopen_v1.2.0_arm64.zip`), tested with Notepad++ 8.9.9.1 ARM64 on GitHub's
  `windows-11-arm` runner. x64 and x86 are tested there too (8.9.9.1).
- Session cleanup also while Notepad++ runs: every time Notepad++ writes `session.xml`
  (snapshot/backup), network entries are removed right after, and once when the plugin loads.
  A killed or crashed Notepad++ no longer reopens network files.
- About dialog: `developed by : KangSinJung(mhkang25@gmail.com)` (English and Korean UI).

## 1.1.0

- First public release as No Remote Reopen (formerly NppLocalSession 1.0.x, private). x64 and x86.
