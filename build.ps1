<#
  Build NoRemoteReopen (Release).
    .\build.ps1                 x64, x86 and (if the ARM64 tools are installed) arm64 DLLs + unit tests
    .\build.ps1 -Arch arm64     one architecture only (arm64 is cross-compiled on an x64 PC)
    .\build.ps1 -NoTest         DLLs only
  Output: build\<arch>\NoRemoteReopen.dll (+ NrrTests.exe)
  Unit tests run only where this machine can run the architecture (arm64 tests need an ARM64 PC).
  Every DLL is checked with dumpbin /headers (machine 8664 / 14C / AA64).
  Needs Visual Studio 2022 or later with "Desktop development with C++" (MSVC x64/x86 + Windows SDK);
  arm64 also needs "MSVC ARM64 build tools" (Microsoft.VisualStudio.Component.VC.Tools.ARM64).
#>
param(
    [ValidateSet('x64', 'x86', 'arm64', 'all')][string]$Arch = 'all',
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
# ARM64 tools present = the default MSVC version has the ARM64 static C++ library (a partial install can
# have aarch64 sanitizer libraries only)
$vcVer = (Get-Content (Join-Path $vs 'VC\Auxiliary\Build\Microsoft.VCToolsVersion.default.txt') -ErrorAction SilentlyContinue | Select-Object -First 1)
$hasArm64 = [bool]$vcVer -and (Test-Path (Join-Path $vs "VC\Tools\MSVC\$($vcVer.Trim())\lib\arm64\libcpmt.lib"))
if ($Arch -eq 'all') {
    $archs = @('x64', 'x86')
    if ($hasArm64) { $archs += 'arm64' } else { Write-Warning 'MSVC ARM64 build tools not installed: arm64 skipped.' }
} else {
    if ($Arch -eq 'arm64' -and -not $hasArm64) { throw 'MSVC ARM64 build tools (Microsoft.VisualStudio.Component.VC.Tools.ARM64) are not installed.' }
    $archs = @($Arch)
}
# vcvarsall.bat argument per target, for the machine we run on (x64 or ARM64)
$hostArm64 = ($env:PROCESSOR_ARCHITECTURE -eq 'ARM64') -or ($env:PROCESSOR_ARCHITEW6432 -eq 'ARM64')
$vcArg = if ($hostArm64) { @{ x64 = 'arm64_x64'; x86 = 'arm64_x86'; arm64 = 'arm64' } } else { @{ x64 = 'x64'; x86 = 'x86'; arm64 = 'x64_arm64' } }
$machine = @{ x64 = '8664'; x86 = '14C'; arm64 = 'AA64' }

Push-Location $root
try {
    foreach ($a in $archs) {
        $out = Join-Path $root "build\$a"
        $obj = Join-Path $root "build\obj\$a"
        New-Item -ItemType Directory -Force $out, $obj | Out-Null
        $vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvarsall.bat'
        $vcenv = "set VSLANG=1033&& set `"PATH=$(Split-Path $vswhere);%PATH%`"&& call `"$vcvars`" $($vcArg[$a]) >nul"
        $runTests = (-not $NoTest) -and (($a -ne 'arm64') -or $hostArm64)

        $cmds = @(
            "rc /nologo /fo `"$obj\NoRemoteReopen.res`" src\NoRemoteReopen.rc",
            "cl $common /Fo`"$obj/`" /LD src\Plugin.cpp $libSrc `"$obj\NoRemoteReopen.res`" /Fe`"$out\NoRemoteReopen.dll`" /link /DYNAMICBASE /NXCOMPAT /guard:cf $libs"
        )
        if (-not $NoTest) {
            $cmds += "cl $common /Fo`"$obj/`" /Isrc tests\TestMain.cpp $libSrc /Fe`"$out\NrrTests.exe`" /link $libs"
        }
        Write-Host "== $a"
        foreach ($c in $cmds) {
            cmd /c "$vcenv && $c"
            if ($LASTEXITCODE -ne 0) { throw "build failed: $c" }
        }
        $hdr = cmd /c "$vcenv && dumpbin /nologo /headers `"$out\NoRemoteReopen.dll`"" | Select-String 'machine \('
        Write-Host "  dumpbin /headers: $(if ($hdr) { $hdr.Line.Trim() })"
        if (-not $hdr -or $hdr.Line -notmatch "\b$($machine[$a]) machine") { throw "wrong machine type for $a" }
        if ($runTests) {
            & "$out\NrrTests.exe"
            if ($LASTEXITCODE -ne 0) { throw "unit tests failed ($a)" }
        } elseif (-not $NoTest) {
            Write-Host "  unit tests built, not run: this machine cannot run $a"
        }
        Get-Item "$out\NoRemoteReopen.dll" | Select-Object FullName, Length, LastWriteTime | Format-List
    }
} finally { Pop-Location }
