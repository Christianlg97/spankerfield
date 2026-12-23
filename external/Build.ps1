# Build.ps1 — Build reproducible de Spankerfield external (Release x64).
#
# Uso:
#   .\Build.ps1                 # configura + compila Release x64
#   .\Build.ps1 -Clean          # limpia build/ antes de compilar
#   .\Build.ps1 -Configuration Debug
#
# Requisitos: Visual Studio 2022 (BuildTools ok), CMake >= 3.24, vcpkg con
# manifiesto (vcpkg.json) en esta carpeta. La salida queda en out\Release\.

[CmdletBinding()]
param(
    [ValidateSet("Release", "Debug", "RelWithDebInfo")]
    [string]$Configuration = "Release",
    [switch]$Clean,
    [string]$VcpkgRoot = $env:VCPKG_ROOT
)

$ErrorActionPreference = "Stop"
$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
Set-Location $ScriptDir

# --- Localizar vcpkg ---------------------------------------------------------
if (-not $VcpkgRoot) {
    $candidates = @("C:\Users\$env:USERNAME\vcpkg", "C:\vcpkg", "C:\tools\vcpkg")
    foreach ($c in $candidates) { if (Test-Path $c) { $VcpkgRoot = $c; break } }
}
if (-not $VcpkgRoot -or -not (Test-Path $VcpkgRoot)) {
    Write-Error "No se encontró vcpkg. Define VCPKG_ROOT o passes -VcpkgRoot."
    exit 1
}
$Toolchain = Join-Path $VcpkgRoot "scripts\buildsystems\vcpkg.cmake"
if (-not (Test-Path $Toolchain)) {
    Write-Error "Toolchain de vcpkg no encontrada: $Toolchain"
    exit 1
}
Write-Host "vcpkg:  $VcpkgRoot"

# --- Localizar CMake ---------------------------------------------------------
$CMake = "cmake"
if (-not (Get-Command cmake -ErrorAction SilentlyContinue)) {
    $cmakeCandidates = @(
        "C:\Program Files\CMake\bin\cmake.exe",
        "C:\Program Files\Microsoft Visual Studio\2022\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe",
        "C:\Program Files\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
    )
    foreach ($c in $cmakeCandidates) { if (Test-Path $c) { $CMake = $c; break } }
}
Write-Host "CMake:  $CMake"

# --- Localizar Visual Studio (generator) ------------------------------------
$VSRoot = "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools"
if (-not (Test-Path $VSRoot)) { $VSRoot = "C:\Program Files (x86)\Microsoft Visual Studio\2022\Community" }
if (-not (Test-Path $VSRoot)) { $VSRoot = "C:\Program Files\Microsoft Visual Studio\2022\BuildTools" }
$Generator = "Visual Studio 17 2022"
$Platform = "x64"
Write-Host "VS:     $VSRoot"

# --- Limpiar (opcional) ------------------------------------------------------
$BuildDir = Join-Path $ScriptDir "build"
if ($Clean -and (Test-Path $BuildDir)) {
    Write-Host "Limpiando $BuildDir ..."
    Remove-Item -Recurse -Force $BuildDir
}
$OutDir = Join-Path $ScriptDir "out\$Configuration"
if ($Clean -and (Test-Path $OutDir)) {
    Remove-Item -Recurse -Force $OutDir
}

# --- Configurar --------------------------------------------------------------
Write-Host "`n=== Configurando ($Configuration, $Platform) ==="
Write-Host "Toolchain: $Toolchain"
$configureArgs = @(
    "-S", $ScriptDir,
    "-B", $BuildDir,
    "-G", $Generator,
    "-A", $Platform,
    "-DCMAKE_BUILD_TYPE=$Configuration",
    "-DCMAKE_TOOLCHAIN_FILE=$Toolchain",
    "-DVCPKG_TARGET_TRIPLET=x64-windows"
)
& $CMake @configureArgs
if ($LASTEXITCODE -ne 0) { Write-Error "CMake configure failed."; exit $LASTEXITCODE }

# --- Compilar ----------------------------------------------------------------
Write-Host "`n=== Compilando ==="
& $CMake --build $BuildDir --config $Configuration --parallel
if ($LASTEXITCODE -ne 0) { Write-Error "Build failed."; exit $LASTEXITCODE }

# --- Resumen -----------------------------------------------------------------
Write-Host "`n=== Artefactos en $OutDir ==="
Get-ChildItem $OutDir -ErrorAction SilentlyContinue | ForEach-Object {
    Write-Host ("  {0,-28} {1,10:N0} bytes" -f $_.Name, $_.Length)
}
Write-Host "`nBuild completado."