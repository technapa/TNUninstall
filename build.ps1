$ErrorActionPreference = "Stop"

# 1. Stop any running instance of TNUninstaller
Get-Process -Name "TNUninstaller" -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
Start-Sleep -Milliseconds 300

$projectDir = "C:\Antigravity\TNUninstall"
$buildDir   = "$projectDir\build"
$publishDir = "C:\App\TNUninstaller"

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
cl.exe /nologo /std:c++20 /EHsc /utf-8 /O2 /MT /W3 /DUNICODE /D_UNICODE ^
    main.cpp ^
    Engine\UninstallerEngine.cpp ^
    Engine\UninstallProcess.cpp ^
    Engine\WizardScanner.cpp ^
    Engine\SystemCleaner.cpp ^
    UI\WizardDialog.cpp ^
    UI\MainWindow.cpp ^
    "$buildDir\TNUninstaller.res" ^
    /Fo"$buildDir\\" ^
    /Fe"$buildDir\TNUninstaller.exe" ^
    /link /SUBSYSTEM:WINDOWS /MANIFEST:NO /OPT:REF /OPT:ICF
if errorlevel 1 exit /b 1
"@

$batFile = "$buildDir\compile.bat"
Set-Content -Path $batFile -Value $cmdScript -Encoding ASCII

Write-Host "Compilation C++20 native (MSVC x64 /MT) en cours..."
& cmd.exe /c $batFile
if ($LASTEXITCODE -ne 0) {
    throw "Echec de la compilation MSVC (Code $LASTEXITCODE)."
}

# 3. Publish immediately to C:\App\TNUninstaller\TNUninstaller.exe (Rule 6)
Copy-Item -Force "$buildDir\TNUninstaller.exe" "$publishDir\TNUninstaller.exe"
Copy-Item -Force "$projectDir\assets\icon.ico"  "$publishDir\icon.ico"

$exeInfo = Get-Item "$publishDir\TNUninstaller.exe"
Write-Host "Build et publication reussis : $($exeInfo.FullName) ($([Math]::Round($exeInfo.Length / 1KB, 1)) Ko)"
