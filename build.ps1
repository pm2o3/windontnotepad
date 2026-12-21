param(
    [switch]$RegenIcon,
    [switch]$SkipTests
)

$ErrorActionPreference = "Stop"

$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$BuildDir = Join-Path $Root "build"
$DistDir = Join-Path $Root "dist"
$ObjEditor = Join-Path $BuildDir "obj_editor"
$ObjSetup  = Join-Path $BuildDir "obj_setup"
$ObjTests  = Join-Path $BuildDir "obj_tests"
New-Item -ItemType Directory -Force -Path $BuildDir, $DistDir, $ObjEditor, $ObjSetup, $ObjTests | Out-Null

# 1. Ensure icon exists
$IconPath = Join-Path $Root "assets\notepad_classic.ico"
if ($RegenIcon -or -not (Test-Path $IconPath)) {
    Write-Host "==> Generating classic Notepad icon..."
    & python (Join-Path $Root "assets\generate_icon.py")
    if ($LASTEXITCODE -ne 0) { throw "Icon generation failed." }
}

# 2. Locate MSVC x64 build tools via vswhere
$VsWhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
if (-not (Test-Path $VsWhere)) {
    throw "Visual Studio Installer (vswhere.exe) not found."
}
$VsPath = & $VsWhere -latest -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $VsPath) {
    throw "MSVC C++ x64 build tools not found."
}
$VcVars = Join-Path $VsPath "VC\Auxiliary\Build\vcvars64.bat"
if (-not (Test-Path $VcVars)) {
    throw "vcvars64.bat not found at $VcVars"
}

Write-Host "==> Loading MSVC x64 environment from $VsPath..."
$EnvLines = cmd /c "`"$VcVars`" >nul && set"
foreach ($line in $EnvLines) {
    if ($line -match "^([^=]+)=(.*)$") {
        [System.Environment]::SetEnvironmentVariable($matches[1], $matches[2], "Process")
    }
}

$CommonFlags = @(
    "/nologo", "/std:c++20", "/EHsc", "/O2", "/MT", "/W4", "/WX-",
    "/DUNICODE", "/D_UNICODE", "/DNDEBUG", "/DWIN32_LEAN_AND_MEAN", "/DNOMINMAX",
    "/utf-8"
)

# 3. Compile Editor Resources & Binary (dist\NotepadClassic.exe)
Write-Host "==> Building NotepadClassic.exe..."
$EditorRes = Join-Path $BuildDir "notepad.res"
& rc.exe /nologo /fo $EditorRes (Join-Path $Root "src\editor\notepad.rc")
if ($LASTEXITCODE -ne 0) { throw "rc.exe failed for notepad.rc" }

$EditorSources = @(
    "src\common\cmdline.cpp",
    "src\editor\encoding.cpp",
    "src\editor\settings.cpp",
    "src\editor\edit_ops.cpp",
    "src\editor\file_io.cpp",
    "src\editor\find_replace.cpp",
    "src\editor\print.cpp",
    "src\editor\main.cpp"
) | ForEach-Object { Join-Path $Root $_ }

$EditorExe = Join-Path $DistDir "NotepadClassic.exe"
& cl.exe @CommonFlags "/Fo$ObjEditor\" "/Fe$EditorExe" @EditorSources $EditorRes `
    /link /SUBSYSTEM:WINDOWS /OPT:REF /OPT:ICF `
    user32.lib gdi32.lib comdlg32.lib comctl32.lib shell32.lib ole32.lib advapi32.lib winspool.lib uuid.lib
if ($LASTEXITCODE -ne 0) { throw "Failed to compile NotepadClassic.exe" }

# 4. Compile Setup Resources (embeds dist\NotepadClassic.exe!) & Binary (dist\NotepadClassicSetup.exe)
Write-Host "==> Building NotepadClassicSetup.exe (with embedded NotepadClassic.exe)..."
$SetupRes = Join-Path $BuildDir "setup.res"
& rc.exe /nologo /fo $SetupRes (Join-Path $Root "src\setup\setup.rc")
if ($LASTEXITCODE -ne 0) { throw "rc.exe failed for setup.rc" }

$SetupSources = @(
    "src\setup\hooks.cpp",
    "src\setup\setup_main.cpp"
) | ForEach-Object { Join-Path $Root $_ }

$SetupExe = Join-Path $DistDir "NotepadClassicSetup.exe"
& cl.exe @CommonFlags "/Fo$ObjSetup\" "/Fe$SetupExe" @SetupSources $SetupRes `
    /link /SUBSYSTEM:WINDOWS /OPT:REF /OPT:ICF `
    user32.lib gdi32.lib comctl32.lib shell32.lib ole32.lib advapi32.lib uuid.lib
if ($LASTEXITCODE -ne 0) { throw "Failed to compile NotepadClassicSetup.exe" }

# 5. Compile Unit & Integration Tests (build\unit_tests.exe)
if (-not $SkipTests) {
    Write-Host "==> Building unit_tests.exe..."
    $TestSources = @(
        "tests\unit_tests.cpp",
        "src\common\cmdline.cpp",
        "src\editor\encoding.cpp",
        "src\editor\settings.cpp",
        "src\editor\edit_ops.cpp",
        "src\editor\file_io.cpp",
        "src\editor\find_replace.cpp",
        "src\editor\print.cpp"
    ) | ForEach-Object { Join-Path $Root $_ }

    $TestExe = Join-Path $BuildDir "unit_tests.exe"
    & cl.exe @CommonFlags "/Fo$ObjTests\" "/Fe$TestExe" @TestSources `
        /link /SUBSYSTEM:CONSOLE /OPT:REF /OPT:ICF `
        user32.lib gdi32.lib comdlg32.lib comctl32.lib shell32.lib ole32.lib advapi32.lib winspool.lib uuid.lib
    if ($LASTEXITCODE -ne 0) { throw "Failed to compile unit_tests.exe" }
}

Write-Host ""
Write-Host "Build succeeded!"
Get-Item $EditorExe, $SetupExe | Select-Object Name, Length, FullName | Format-Table -AutoSize
