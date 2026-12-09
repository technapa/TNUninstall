$ErrorActionPreference = "Stop"

# 1. Stop any running instance (new name and legacy name)
Get-Process -Name "TNUninstall","TNUninstaller" -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
Start-Sleep -Milliseconds 300

$projectDir = $PSScriptRoot
$buildDir   = "$projectDir\build"
$publishDir = "C:\App\TNUninstall"

New-Item -ItemType Directory -Force -Path $buildDir | Out-Null
New-Item -ItemType Directory -Force -Path $publishDir | Out-Null

# 2. Locate vcvars64.bat in Visual Studio 2026
$vcvars = "C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
if (-not (Test-Path $vcvars)) {
    $vcvars = "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"
}
if (-not (Test-Path $vcvars)) {
    throw "vcvars64.bat introuvable."
}

$cmdScript = @"
@echo off
call "$vcvars" >nul
if errorlevel 1 exit /b 1
cd /d "$projectDir\src"
rc.exe /nologo /fo "$buildDir\TNUninstaller.res" TNUninstaller.rc
if errorlevel 1 exit /b 1
cl.exe /nologo /std:c++20 /EHsc /utf-8 /O2 /MT /W3 /sdl /guard:cf /DUNICODE /D_UNICODE ^
    main.cpp ^
    Engine\UninstallerEngine.cpp ^
    Engine\UninstallProcess.cpp ^
    Engine\WizardScanner.cpp ^
    Engine\SystemCleaner.cpp ^
    UI\WizardDialog.cpp ^
    UI\MainWindow.cpp ^
    "$buildDir\TNUninstaller.res" ^
    /Fo"$buildDir\\" ^
    /Fe"$buildDir\TNUninstall.exe" ^
    /link /SUBSYSTEM:WINDOWS /MANIFEST:NO /OPT:REF /OPT:ICF /guard:cf /CETCOMPAT /DEPENDENTLOADFLAG:0x800
if errorlevel 1 exit /b 1
"@

$batFile = "$buildDir\compile.bat"
Set-Content -Path $batFile -Value $cmdScript -Encoding ASCII

Write-Host "Compilation C++20 native (MSVC x64 /MT) en cours..."
& cmd.exe /c $batFile
if ($LASTEXITCODE -ne 0) {
    throw "Echec de la compilation MSVC (Code $LASTEXITCODE)."
}

# 3. Publish immediately to C:\App\TNUninstall\TNUninstall.exe (Rule 6)
Copy-Item -Force "$buildDir\TNUninstall.exe" "$publishDir\TNUninstall.exe"
Copy-Item -Force "$projectDir\assets\icon.ico"  "$publishDir\icon.ico"

$exeInfo = Get-Item "$publishDir\TNUninstall.exe"
Write-Host "Build et publication reussis : $($exeInfo.FullName) ($([Math]::Round($exeInfo.Length / 1KB, 1)) Ko)"
