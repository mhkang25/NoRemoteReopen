<#
  Build NoRemoteReopen (Release).
    .\build.ps1                 x64 and x86 DLLs + unit tests (tests are run)
    .\build.ps1 -Arch x86       one architecture only
    .\build.ps1 -NoTest         DLLs only
  Output: build\x64\NoRemoteReopen.dll, build\x86\NoRemoteReopen.dll (+ NrrTests.exe)
  Needs Visual Studio 2022 or later with "Desktop development with C++" (MSVC x64/x86 + Windows SDK).
#>
param(
    [ValidateSet('x64', 'x86', 'all')][string]$Arch = 'all',
    [switch]$NoTest
)
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (-not (Test-Path $vswhere)) { throw 'vswhere.exe not found. Install Visual Studio.' }
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw 'No Visual Studio with the MSVC x86/x64 tools was found.' }

$common = '/nologo /std:c++17 /utf-8 /W4 /WX /EHsc /O2 /MT /GS /guard:cf /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /DNOMINMAX'
$libSrc = 'src\MiniXml.cpp src\NetPath.cpp src\Cleaner.cpp src\Strings.cpp'
$libs = 'user32.lib kernel32.lib shell32.lib comctl32.lib advapi32.lib'
$archs = if ($Arch -eq 'all') { @('x64', 'x86') } else { @($Arch) }

Push-Location $root
try {
    foreach ($a in $archs) {
        $out = Join-Path $root "build\$a"
        $obj = Join-Path $root "build\obj\$a"
        New-Item -ItemType Directory -Force $out, $obj | Out-Null
        $vcvars = Join-Path $vs ("VC\Auxiliary\Build\" + $(if ($a -eq 'x64') { 'vcvars64.bat' } else { 'vcvars32.bat' }))

        $cmds = @(
            "rc /nologo /fo `"$obj\NoRemoteReopen.res`" src\NoRemoteReopen.rc",
            "cl $common /Fo`"$obj/`" /LD src\Plugin.cpp $libSrc `"$obj\NoRemoteReopen.res`" /Fe`"$out\NoRemoteReopen.dll`" /link /DYNAMICBASE /NXCOMPAT /guard:cf $libs"
        )
        if (-not $NoTest) {
            $cmds += "cl $common /Fo`"$obj/`" /Isrc tests\TestMain.cpp $libSrc /Fe`"$out\NrrTests.exe`" /link $libs"
        }
        Write-Host "== $a"
        foreach ($c in $cmds) {
            cmd /c "set VSLANG=1033&& set `"PATH=$(Split-Path $vswhere);%PATH%`"&& call `"$vcvars`" >nul && $c"
            if ($LASTEXITCODE -ne 0) { throw "build failed: $c" }
        }
        if (-not $NoTest) {
            & "$out\NrrTests.exe"
            if ($LASTEXITCODE -ne 0) { throw "unit tests failed ($a)" }
        }
        Get-Item "$out\NoRemoteReopen.dll" | Select-Object FullName, Length, LastWriteTime | Format-List
    }
} finally { Pop-Location }
