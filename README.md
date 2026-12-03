# No Remote Reopen (NoRemoteReopen)

A Notepad++ plugin. When Notepad++ exits, files on other computers (UNC paths and mapped
network drives) are removed from the saved session, so the next start does not wait for the
network. That wait can take tens of seconds when the other computer is off.

Notepad++ x64, x86 and ARM64. Tested with 8.7 (x64), 8.9.6.2 (x64, x86) and, on GitHub Actions
runners, 8.9.9.1 (x64, x86, ARM64 on `windows-11-arm`).
Korean description: [README.ko.md](README.ko.md).

Formerly a private build named NppLocalSession (1.0.x). The installer removes the old
`plugins\NppLocalSession` folder and moves `NppLocalSession.ini`/`.log` to the new names. The plugin
itself also moves them on first start and accepts an existing `*.nls-original.bak` as the original backup.

## What it does

- On exit, removes only the network `<File>` entries from `session.xml`. The removed files are
  added on top of the recent files list so they are easy to reopen.
- Also while Notepad++ runs: every time Notepad++ itself writes `session.xml` (snapshot/backup
  changes), the network entries are removed right after. So a killed or crashed Notepad++ does
  not reopen them either.
- A network file with unsaved changes (a snapshot, `backupFilePath`) stays in the session.
  Losing data is worse than one slow file at the next start. It is written to the log.
- Local files, unsaved "new n" tabs and snapshot backup files are never touched.
- Optional: also remove network entries from the recent files list (`config.xml` `<History>`)
  and the Find in Files folder history (`<FindHistory><Path>`).
- Menu command "Close network files now": closes unmodified network tabs, reports modified ones.
- UI in English; Korean when Notepad++ uses the Korean localization
  (`NPPM_GETNATIVELANGFILENAME` = `korean.xml`, or `nativeLang.xml` before `NPPN_READY`).

Network detection (`src/NetPath.cpp`)

- `\\server\share`, `//server/share`, `\\?\UNC\...` are network. `\\?\C:\...`, `\\?\Volume{...}` are local.
- Drive letters are classified once per drive (cached) with `QueryDosDevice`, which only reads
  kernel object names and never touches the network (`\Device\LanmanRedirector\...`,
  `\Device\Mup\...` = network; a subst drive is classified by its target drive).
  A drive that is not defined right now is network if `HKCU\Network\<letter>` exists (remembered
  network drive). Unknown device names fall back to `GetDriveType` on a separate thread with a
  300 ms limit (timeout = network).
- The files themselves are never opened (`CreateFile`, `GetFileAttributes`).

## Why WM_DESTROY (Notepad++ source)

`PowerEditor/src/NppBigSwitch.cpp`, `case WM_CLOSE`:

| step | v8.7 line | v8.9.6.2 line |
|---|---|---|
| `NPPN_BEFORESHUTDOWN` | 2684 | 2683 |
| `getCurrentOpenedFiles(currentSession, true)` (session content fixed) | 2702 | 2701 |
| `fileCloseAll(...)`; on cancel `NPPN_CANCELSHUTDOWN` and return | 2711 / 2724 | 2710 / 2723 |
| `NPPN_SHUTDOWN` | 2748 | 2752 |
| `saveFindHistory`, `saveLRFL`, `saveConfig_xml` (config.xml written) | 2753-2758 | 2763-2769 |
| `saveSession(currentSession)` (session.xml written) | 2778 | 2784 |
| `::DestroyWindow(hwnd)` | 2807 | 2813 |

All plugin notifications arrive before the files are written, and there is no API to drop a
single tab from the session list. Closing tabs in `NPPN_BEFORESHUTDOWN` would lose them when the
user cancels the exit. So the main window is subclassed (`SetWindowSubclass`) and the files are
fixed in the `WM_DESTROY` that follows `NPPN_SHUTDOWN`: right after both files were written, on
the same UI thread. Windows shutdown (`WM_ENDSESSION`) goes through the same code.

Kill or crash (no `WM_CLOSE`, no `WM_DESTROY`): with snapshot/backup on, Notepad++ also writes
`session.xml` while it runs: `FileManager::backupCurrentBuffer` (`ScintillaComponent/Buffer.cpp`)
-> `Notepad_plus::saveCurrentSession` -> `SendMessage(NPPM_INTERNAL_SAVECURRENTSESSION)`
(`WM_USER + 39` in `resource.h`, same in 8.7 and 8.9.9.1) -> `NppBigSwitch.cpp` `writeSession`.
The subclass cleans `session.xml` right after that message (same rules: modified network files
stay). The plugin cannot change the session of the current start: `NppParameters::load()`
(`winmain.cpp`, before the main window exists) reads `session.xml` into memory, and in 8.9.9 also
asks the "Network Path Warning" there; plugins are loaded later (`Notepad_plus::init` ->
`loadPlugins`, in `WM_CREATE`) and `loadLastSession()` opens the in-memory list. At load
(`setInfo`) the plugin still cleans the file on disk, so another kill in that run does not bring
the files back. The recent files list is in memory too and Notepad++ has no plugin message to
remove an entry; it is cleaned at the next normal exit (a kill does not write `config.xml`, and
recent entries are never opened at start).

Version differences: 8.9.3+ writes config.xml with pugixml, earlier versions with TinyXml.
Only the encoding of entries the plugin adds to the recent list depends on it: characters outside
the BMP are written as one `&#x1F600;` for pugixml and as surrogate halves for TinyXml (which only
decodes up to 4 hex digits). The version comes from `NPPM_GETNPPVERSION`. In 8.9.x config.xml
also stores an HMAC of `shortcuts.xml`; the plugin never touches `shortcuts.xml`.

File locations follow `NppParameters::load()` in `Parameters.cpp`: session.xml is in `_userPath`
(install folder for portable, otherwise `%APPDATA%\Notepad++`) or the `-settingsDir=` folder;
config.xml is in `-settingsDir` > cloud folder (`_userPath\cloud\choice`) > `_userPath`.
`_userPath` is two levels above `NPPM_GETPLUGINSCONFIGDIR` (`...\plugins\Config`).

## Safety

- XML is parsed properly (`src/MiniXml.cpp`, no regular expressions). Only the byte range of a
  removed element is cut out; everything else, including indentation and entities such as
  `&#xD55C;`, stays byte for byte. Parse errors or unknown structure (DTD, ...) mean no change.
- The result is re-parsed and checked (the expected entries, in order) before writing.
- Writing: temp file (`.nrr-tmp`) in the same folder -> `FlushFileBuffers` -> read back and
  compare -> check the original did not change since it was read ->
  `MoveFileEx(REPLACE_EXISTING | WRITE_THROUGH)`. On any failure the original stays.
- The first cleanup copies the originals once to `session.xml.nrr-original.bak` and
  `config.xml.nrr-original.bak` (a `*.nls-original.bak` left by NppLocalSession 1.0.x counts as that backup).
- No BOM is added (Notepad++ <= 8.9.2 cannot read config.xml with a BOM).
- User session files (saved with "Save Session") are never touched.

## Menu and settings

Plugins > No Remote Reopen

| item | default | ini key |
|---|---|---|
| Drop network files from session on exit | on | `Session` |
| Also clean recent files list | off | `RecentFiles` |
| Also clean Find in Files folder history | off | `FindFolders` |
| Close network files now | - | |
| About | - | |

Settings: `<plugin config folder>\NoRemoteReopen.ini` (`[Settings]`). Log: `NoRemoteReopen.log`
(English; trimmed to the newer half past 256 KB). Normally `%APPDATA%\Notepad++\plugins\Config\`.

## Build

Visual Studio 2022 or later ("Desktop development with C++"). ARM64 also needs the
"MSVC ARM64 build tools" component; without it `build.ps1` builds x64 and x86 only (with a warning).

```
powershell -ExecutionPolicy Bypass -File build.ps1      # x64 + x86 (+ arm64) DLLs and unit tests
powershell -ExecutionPolicy Bypass -File build.ps1 -Arch arm64   # arm64 only, cross-compiled on x64
powershell -ExecutionPolicy Bypass -File package.ps1    # + zips in build\release (or -OutDir <folder>)
```

Output `build\<arch>\NoRemoteReopen.dll` (static CRT, no VC++ redistributable needed). Each DLL is
checked with `dumpbin /headers` (machine `8664` / `14C` / `AA64`). The arm64 unit tests are built
but only run on an ARM64 machine. `src\npp\` holds copies of the Notepad++ v8.7 plugin headers (GPL).

`package.ps1` creates:

- `NoRemoteReopen_v<ver>.zip`: installer package with `x64\`, `x86\` (and `arm64\`) DLLs, `설치.ps1`
  (install), `제거.ps1` (uninstall), `설치_방법.txt` (Korean), `INSTALL.txt`, `LICENSE.txt`.
- `NoRemoteReopen_v<ver>_x64.zip`, `_x86.zip`, `_arm64.zip`: Plugins Admin format,
  the DLL at the zip root plus `LICENSE.txt` and `README.txt`.
- `.sha256` for each zip, and `build\package\nppPluginList-entries.json` (entries for
  nppPluginList, pointing at the GitHub release `v<ver>`).

## Install / uninstall

See `dist\INSTALL.txt`. In short: run `설치.ps1` (install) or `제거.ps1` (uninstall) with
PowerShell. They need admin rights, detect x64/x86/ARM64 per installation, look in the registry and in
Program Files / Program Files (x86), and never kill Notepad++. Unattended switches: `-NppDir`,
`-CloseNpp` (normal close request only), `-TimeoutSec`, `-NoPause`.

## Tests

- Unit tests `tests\TestMain.cpp` (parser, strings, path classification, session/config cleanup,
  file replacement), run by `build.ps1` for both architectures.
  `NRR_TEST_REMOTE_DRIVE=Y` also checks that Y: is classified as network.
- Integration tests `tests\sandbox\Run-SandboxTests.ps1` start a portable Notepad++ from
  `sandbox\<name>\` with `-multiInst` (never attaches to another Notepad++; not `-nosession`) and
  find windows by process ID only. Run them through `tests\sandbox\Invoke-HiddenDesktop.ps1` so
  no window shows up on the user's screen (separate desktop, see the script).

```
net use Y: \\localhost\C$\<repo>\sandbox\netshare /persistent:no
powershell -ExecutionPolicy Bypass -File tests\sandbox\Invoke-HiddenDesktop.ps1 -Npp npp896x86 -Drive Y
net use Y: /delete
```

- CI (`.github/workflows/build.yml`): the `build` job builds x64, x86 and arm64 (cross-compiled)
  on `windows-2022` and makes the release zips. The `npp-test` jobs download the official
  Notepad++ portable build (`NPP_VERSION`) and run the integration tests on `windows-11-arm`
  (ARM64, plus the arm64 unit tests) and `windows-2022` (x64, x86), with an SMB share of
  `sandbox\netshare` as the network location. Scenario F kills Notepad++ (`taskkill /f`) after
  it wrote `session.xml` while running and checks that the restart opens no unmodified network
  file (with a control run where the option is off). Scenario U seeds `session.xml` and the recent files
  list with `\\nonexistent-host\share\...` and a reachable UNC file and checks that only the local
  file comes back. Screenshots, `session.xml`, `config.xml` and the log are uploaded as artifacts.
  Notepad++ 8.9.9.1 asks "Network Path Warning ... Load anyway?" when the session has network
  files; scenario U answers it, and after the cleanup the next start has no such question.

## Known limits

- Network files that were already in `session.xml` before the plugin started (e.g. written by
  an older version or with the plugin disabled) are opened once more at that start; the file is
  cleaned when the plugin loads, so not again.
- With snapshot/backup off, Notepad++ writes `session.xml` only on exit; a kill then leaves the
  file of the previous exit (already cleaned).
- The run-time cleanup relies on the internal message number `WM_USER + 39`; if a future
  Notepad++ changes it, only the exit cleanup is left (check the log for `session (running)`).
- After a kill, the recent files list keeps what the last normal exit wrote.
- A modified network file deliberately stays in the session.
- A drive letter that is neither defined nor remembered (`HKCU\Network`) is treated as local
  and kept; the next start fails fast on the missing drive.
- If a future Notepad++ writes the session after `DestroyWindow`, the cleanup has no effect
  (no harm). Check the log after updating Notepad++.
- Other network paths (Folder as Workspace, last folder of the Open dialog, ...) are not handled.
- The DLL is not code-signed.

## Changes

See [CHANGELOG.md](CHANGELOG.md).

## Author

Developed by KangSinJung (mhkang25@gmail.com). The About dialog shows
`developed by : KangSinJung(mhkang25@gmail.com)` in every UI language.

## License

GPL-3.0-or-later, see [LICENSE](LICENSE). GPL-3.0 because the plugin includes the Notepad++
plugin headers, which are GPL-3.0.
