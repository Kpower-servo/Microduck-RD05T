#!/usr/bin/env pwsh
$ErrorActionPreference = "Stop"
Set-Location -LiteralPath $PSScriptRoot
$CC = "gcc"
$CFLAGS = "-std=c11", "-Wall", "-Wextra", "-Werror", "-g", "-O0", "-DUTSERVO_ASSERT_MODE=1"
$INCLUDES = "-I../../base", "-I..", "-I."
$SRCS = "test_main.c", "../utservo.c"
$TARGET = "test_utservo.exe"
Write-Host "Building utservo SIL..." -ForegroundColor Cyan
& $CC $CFLAGS $INCLUDES -include compat.h -o $TARGET $SRCS
if ($LASTEXITCODE -ne 0) { Write-Host "FAIL" -ForegroundColor Red; exit 1 }
Write-Host "Running..." -ForegroundColor Cyan
& ".\$TARGET"
exit $LASTEXITCODE
