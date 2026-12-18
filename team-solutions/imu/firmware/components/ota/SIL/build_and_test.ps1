#!/usr/bin/env pwsh
$ErrorActionPreference = "Stop"
Set-Location -LiteralPath $PSScriptRoot
$CC = "gcc"
$CFLAGS = "-std=c11", "-Wall", "-Wextra", "-Werror", "-g", "-O0", "-DOTA_ASSERT_MODE=1"
$INCLUDES = "-I../../base", "-I..", "-I../../md5", "-I."
$SRCS = "test_main.c", "../ota.c", "../../md5/md5.c"
$TARGET = "test_ota.exe"
Write-Host "Building ota SIL..." -ForegroundColor Cyan
& $CC $CFLAGS $INCLUDES -include compat.h -o $TARGET $SRCS
if ($LASTEXITCODE -ne 0) { Write-Host "FAIL" -ForegroundColor Red; exit 1 }
Write-Host "Running..." -ForegroundColor Cyan
& ".\$TARGET"
exit $LASTEXITCODE
