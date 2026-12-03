# 원격 파일 다시 안 열기 (No Remote Reopen, NoRemoteReopen)

Notepad++ 플러그인. Notepad++ 를 끌 때 다른 PC(네트워크) 파일을 세션에서 빼서, 다음 실행 때
네트워크 접속(상대 PC가 꺼져 있으면 수십 초)을 기다리지 않게 한다.
Notepad++ x64·x86·ARM64. 8.7(x64), 8.9.6.2(x64·x86), GitHub Actions 러너의 8.9.9.1(x64·x86, `windows-11-arm` 의 ARM64)에서 시험함. 영어 설명은 [README.md](README.md).

예전 이름은 NppLocalSession(1.0.x, 비공개)이다. 설치 스크립트가 옛 `plugins\NppLocalSession` 폴더를 지우고
`NppLocalSession.ini`/`.log` 를 새 이름으로 옮긴다. 플러그인도 처음 켤 때 옮기고, 이미 있는 `*.nls-original.bak` 를
원본 백업으로 인정한다.

## 동작

- 끌 때 `session.xml` 에서 네트워크 파일의 `<File>` 만 뺀다. 뺀 파일은 최근 파일 목록 맨 위에 넣는다.
- 실행 중에도 Notepad++ 가 `session.xml` 을 쓸 때마다(스냅샷·백업 변화) 바로 뒤에 네트워크 항목을 뺀다.
  그래서 강제 종료나 충돌 뒤에 다시 켜도 원격 파일을 열지 않는다.
- 네트워크 파일이라도 저장 안 한 변경(스냅샷, `backupFilePath`)이 있으면 남긴다. 데이터를 잃지 않는 쪽을 골랐다.
- 로컬 파일, 저장 안 한 '새로운 n' 탭, 스냅샷 백업 파일은 건드리지 않는다.
- 선택: 최근 파일 목록, '파일에서 찾기' 폴더 기록의 네트워크 항목도 뺀다.
- 메뉴 "열린 네트워크 파일 지금 닫기": 수정 안 한 네트워크 탭을 닫고, 수정 중인 탭은 남기고 알려 준다.
- 화면 글자는 영어가 기본. Notepad++ 가 한국어(`korean.xml`)면 한국어로 나온다.

## 정리 시점 (Notepad++ 소스 근거)

`PowerEditor/src/NppBigSwitch.cpp` `case WM_CLOSE` 순서는 8.7 과 8.9.6.2 가 같다.
`NPPN_BEFORESHUTDOWN`(8.7: 2684 / 8.9.6.2: 2683) → 세션 목록 확정(2702 / 2701) → `NPPN_SHUTDOWN`(2748 / 2752)
→ config.xml 저장(2753~2758 / 2763~2769) → session.xml 저장(2778 / 2784) → `DestroyWindow`(2807 / 2813).

알림은 모두 파일을 쓰기 전에 오므로, 메인 창을 서브클래싱해 `NPPN_SHUTDOWN` 뒤의 `WM_DESTROY` 에서 두 파일을 고친다.

강제 종료·충돌(WM_CLOSE·WM_DESTROY 없음): 스냅샷·백업이 켜져 있으면 Notepad++ 는 실행 중에도 session.xml 을 쓴다.
`FileManager::backupCurrentBuffer`(`ScintillaComponent/Buffer.cpp`) → `saveCurrentSession` →
`SendMessage(NPPM_INTERNAL_SAVECURRENTSESSION)`(`resource.h` 의 `WM_USER + 39`, 8.7·8.9.9.1 같음) → `writeSession`.
서브클래스가 이 메시지 처리 바로 뒤에 session.xml 을 정리한다(수정 중인 네트워크 파일은 남기는 규칙 그대로).

시작할 때 정리는 그 실행에는 효과가 없다. `NppParameters::load()`(`winmain.cpp`, 메인 창을 만들기 전)가 session.xml 을
메모리로 읽고(8.9.9 의 "Network Path Warning" 도 여기서 묻는다), 플러그인은 그 뒤 `WM_CREATE` 에서 로드되며,
`loadLastSession()` 은 메모리의 목록을 연다. 그래도 플러그인 로드(`setInfo`) 때 디스크의 session.xml 을 정리해서,
그 실행에서 또 강제 종료돼도 다시 열리지 않게 한다. 최근 파일 목록도 메모리에 있고 항목을 빼는 플러그인 메시지가
없어서 다음 정상 종료 때 정리한다(강제 종료는 config.xml 을 쓰지 않고, 최근 파일은 시작할 때 열지 않는다).

버전 차이: 8.9.3 부터 config.xml 을 pugixml 로, 그 전에는 TinyXml 로 쓴다. 플러그인이 최근 파일 목록에
넣는 항목의 엔티티 형식(BMP 밖 문자)만 달라서 `NPPM_GETNPPVERSION` 으로 나눈다. 8.9.x 의 config.xml 에 있는
HMAC 은 shortcuts.xml 용이라 상관없다.

## 안전 장치

- XML 은 바이트 위치를 기억하는 파서로 읽고 지울 요소의 범위만 잘라낸다. 나머지 바이트(엔티티·들여쓰기)는 그대로.
- 결과를 다시 파싱해 확인한 뒤, 임시 파일 → 디스크 반영 → 다시 읽어 비교 → `MoveFileEx` 로 교체. 실패하면 원본 유지.
- 처음 정리할 때 `session.xml.nrr-original.bak`, `config.xml.nrr-original.bak` 를 한 번만 만든다.

## 메뉴 · 설정

| 항목 | 기본 | ini 키 |
|---|---|---|
| 끌 때 세션에서 네트워크 파일 빼기 | 켬 | `Session` |
| 최근 파일 목록도 정리 | 끔 | `RecentFiles` |
| 찾기 폴더 기록도 정리 | 끔 | `FindFolders` |
| 열린 네트워크 파일 지금 닫기 | — | |
| 정보 | — | |

설정 `%APPDATA%\Notepad++\plugins\Config\NoRemoteReopen.ini`, 기록 `NoRemoteReopen.log`(영어).

## 빌드 · 배포

```
powershell -ExecutionPolicy Bypass -File build.ps1      # x64·x86(·arm64) DLL + 단위 시험
powershell -ExecutionPolicy Bypass -File package.ps1    # build\release(또는 -OutDir 폴더)에 zip + SHA256
```

arm64 는 VS 의 "MSVC ARM64 빌드 도구" 가 있어야 만든다(x64 PC 에서 크로스 빌드). 없으면 경고만 내고 x64·x86 만 만든다.
DLL 마다 `dumpbin /headers` 로 머신 타입(`8664`/`14C`/`AA64`)을 확인한다. arm64 단위 시험은 ARM64 PC 에서만 돈다.

- `NoRemoteReopen_v1.2.0.zip`: 설치용. `x64\`·`x86\`(·`arm64\`) DLL, `설치.ps1`, `제거.ps1`, `설치_방법.txt`, `INSTALL.txt`, `LICENSE.txt`.
- `NoRemoteReopen_v1.2.0_x64.zip`, `_x86.zip`, `_arm64.zip`: 공식 플러그인 목록(Plugins Admin) 형식. DLL 이 zip 최상위.
- `build\package\nppPluginList-entries.json`: nppPluginList 에 넣을 항목(다운로드 주소는 GitHub Release `v<버전>`).

## 설치 · 제거

`dist\설치_방법.txt` 참고. `설치.ps1` / `제거.ps1` 은 관리자 권한으로 실행되고, 설치된 Notepad++ 마다
x64/x86/ARM64 를 판별해 맞는 DLL 을 복사한다. 레지스트리와 Program Files, Program Files (x86) 를 찾는다.
Notepad++ 는 강제로 끄지 않는다. 비대화형: `-NppDir`, `-CloseNpp`(정상 닫기 요청만), `-TimeoutSec`, `-NoPause`.

## 시험

- 단위 시험 `tests\TestMain.cpp` — `build.ps1` 이 두 아키텍처 모두 실행.
- 통합 시험 `tests\sandbox\Run-SandboxTests.ps1` — sandbox 의 포터블 Notepad++ 를 `-multiInst` 로 띄워 시험.
  사용자 화면에 창이 뜨지 않게 `tests\sandbox\Invoke-HiddenDesktop.ps1` 로 별도 데스크톱에서 돌린다.
- CI(`.github/workflows/build.yml`) — `windows-2022` 에서 x64·x86·arm64(크로스) 빌드와 zip 을 만들고,
  공식 포터블 Notepad++(`NPP_VERSION`)를 받아 `windows-11-arm`(ARM64) · `windows-2022`(x64·x86)에서 통합 시험을 돌린다.
  시나리오 F 는 실행 중 session.xml 이 쓰인 뒤 `taskkill /f` 로 끄고, 다시 켤 때 수정 안 한 원격 파일이 안 열리는지 본다
  (옵션을 끈 대조 실행 포함).
  시나리오 U 는 `session.xml`·최근 파일 목록에 `\\nonexistent-host\share\...` 와 접속되는 UNC 파일을 넣고 다음 실행 때 로컬 파일만 열리는지 본다.
  화면 캡처·`session.xml`·`config.xml`·기록 파일을 artifact 로 올린다.
  Notepad++ 8.9.9.1 은 세션에 네트워크 파일이 있으면 시작할 때 "Network Path Warning ... Load anyway?" 를 묻는다.

## 남은 위험

- 플러그인이 켜지기 전에 이미 session.xml 에 있던 네트워크 파일(예: 옛 버전이나 플러그인을 끈 상태에서 저장됨)은
  그 실행에서 한 번 열린다. 플러그인이 로드될 때 파일을 정리하므로 다음부터는 안 열린다.
- 스냅샷·백업을 끄면 Notepad++ 는 종료할 때만 session.xml 을 쓴다. 그때 강제 종료하면 지난 정상 종료 때(이미 정리된) 파일이 남는다.
- 실행 중 정리는 내부 메시지 번호(`WM_USER + 39`)에 기대므로, 앞으로 Notepad++ 가 이 번호를 바꾸면 종료 때 정리만 남는다
  (기록 파일에 `session (running)` 이 나오는지 확인).
- 강제 종료 뒤 최근 파일 목록은 마지막 정상 종료 때 쓴 그대로다.
- 수정 중인 네트워크 파일은 일부러 세션에 남긴다.
- 끊겨서 정의되지 않았고 `HKCU\Network` 에도 없는 드라이브는 로컬로 보고 남긴다(다음 실행 때 바로 실패하므로 느리지 않음).
- Notepad++ 가 종료 순서를 바꾸면 정리가 효과 없어진다(해는 없음). 업데이트 뒤 기록 파일로 확인.
- 폴더 작업 공간, 열기 대화상자의 마지막 폴더 같은 다른 네트워크 경로는 다루지 않는다.
- DLL 은 서명되지 않았다.

## 변경 기록

[CHANGELOG.md](CHANGELOG.md) 참고.

## 만든 사람

KangSinJung (mhkang25@gmail.com). 정보 창에는 언어와 상관없이 `developed by : KangSinJung(mhkang25@gmail.com)` 이 나온다.

## 라이선스

GPL-3.0-or-later ([LICENSE](LICENSE)). Notepad++ 플러그인 헤더(GPL-3.0)를 포함하므로 GPL-3.0 을 골랐다.
