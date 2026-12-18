#!/usr/bin/env pwsh
$ErrorActionPreference = "Stop"
Set-Location -LiteralPath $PSScriptRoot

$CC = "gcc"
if (-not (Get-Command "gcc" -ErrorAction SilentlyContinue))
{
    $mw_gcc = Resolve-Path "$env:ProgramFiles\..\..\Programs\MWORKS\Sysplorer 2026b\Simulator\mingw\15.2.0\mingw64\bin\gcc.exe" -ErrorAction SilentlyContinue
    if ($mw_gcc) { $CC = $mw_gcc.Path }
}
$CFLAGS = "-std=c11", "-Wall", "-Wextra", "-Werror", "-g", "-O0", "-pthread", "-DRINGBUFFER_ASSERT_MODE=1"
$INCLUDES = "-I..", "-I."
$SRCS = "test_main.c", "../ringbuffer.c"
$TARGET = "test_ringbuffer.exe"
Write-Host "Building ringbuffer SIL (CC=$CC)..." -ForegroundColor Cyan
& $CC $CFLAGS $INCLUDES -include compat.h -o $TARGET $SRCS
if ($LASTEXITCODE -ne 0) { Write-Host "FAIL" -ForegroundColor Red; exit 1 }
Write-Host "Running..." -ForegroundColor Cyan
& ".\$TARGET"
exit $LASTEXITCODE
