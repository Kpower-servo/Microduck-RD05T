#!/usr/bin/env pwsh
$ErrorActionPreference = "Stop"
Set-Location -LiteralPath $PSScriptRoot
$Compiler = Get-Command gcc -ErrorAction SilentlyContinue
$CC = if ($null -ne $Compiler) { $Compiler.Source } else { $null }
if ([string]::IsNullOrEmpty($CC))
{
    throw "No MinGW GCC compiler was found."
}
$CompilerDirectory = Split-Path -Parent $CC
$env:PATH = "$CompilerDirectory;$env:PATH"
$CFLAGS = "-std=c11", "-Wall", "-Wextra", "-Werror", "-g", "-O0", "-DJ1939_ASSERT_MODE=1"
$INCLUDES = "-I../../base", "-I..", "-I."
$SRCS = "test_main.c", "../j1939.c"
$TARGET = "test_j1939.exe"
$OPTIMIZED_TARGET = "test_j1939_optimized.exe"
$POOL_ONE_SRCS = "test_tx_pool_one.c", "../j1939.c"
$POOL_ONE_TARGET = "test_tx_pool_one.exe"
$SMALL_BUFFER_TARGET = "test_small_buffer.exe"
$STRESS_SRCS = "test_stress.c", "../j1939.c"
$STRESS_TARGET = "test_j1939_stress.exe"
Write-Host "Building j1939 SIL..." -ForegroundColor Cyan
& $CC $CFLAGS $INCLUDES -include compat.h -o $TARGET $SRCS
if ($LASTEXITCODE -ne 0) { Write-Host "FAIL" -ForegroundColor Red; exit 1 }
Write-Host "Running..." -ForegroundColor Cyan
& ".\$TARGET"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

Write-Host "Building optimized strict j1939 SIL..." -ForegroundColor Cyan
$OptimizedFlags = "-std=c11", "-pedantic-errors", "-Wall", "-Wextra",
    "-Werror", "-Wstrict-aliasing=2", "-fstrict-aliasing", "-O2",
    "-DJ1939_ASSERT_MODE=1"
& $CC $OptimizedFlags $INCLUDES -include compat.h -o $OPTIMIZED_TARGET $SRCS
if ($LASTEXITCODE -ne 0) { Write-Host "FAIL" -ForegroundColor Red; exit 1 }
Write-Host "Running optimized strict SIL..." -ForegroundColor Cyan
& ".\$OPTIMIZED_TARGET"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

Write-Host "Running GCC static analyzer..." -ForegroundColor Cyan
& $CC "-std=c11" "-Wall" "-Wextra" "-Werror" "-fanalyzer" "-O0" `
    "-DJ1939_ASSERT_MODE=1" $INCLUDES -include compat.h `
    -c "../j1939.c" -o "j1939_analyzer.o"
if ($LASTEXITCODE -ne 0) { Write-Host "FAIL" -ForegroundColor Red; exit 1 }

Write-Host "Building every assertion mode..." -ForegroundColor Cyan
foreach ($AssertMode in 0, 1, 2)
{
    & $CC "-std=c11" "-Wall" "-Wextra" "-Werror" "-O2" `
        "-DJ1939_ASSERT_MODE=$AssertMode" $INCLUDES -include compat.h `
        -c "../j1939.c" -o "j1939_assert_$AssertMode.o"
    if ($LASTEXITCODE -ne 0) { Write-Host "FAIL" -ForegroundColor Red; exit 1 }
}

Write-Host "Building j1939 one-slot TX SIL..." -ForegroundColor Cyan
& $CC $CFLAGS "-DJ1939_BUFFER_POOL_SIZE=1" $INCLUDES -include compat.h -o $POOL_ONE_TARGET $POOL_ONE_SRCS
if ($LASTEXITCODE -ne 0) { Write-Host "FAIL" -ForegroundColor Red; exit 1 }
Write-Host "Running one-slot TX SIL..." -ForegroundColor Cyan
& ".\$POOL_ONE_TARGET"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

Write-Host "Building j1939 minimum-buffer SIL..." -ForegroundColor Cyan
& $CC $CFLAGS "-DJ1939_BUFFER_POOL_SIZE=1" `
    "-DJ1939_TP_BUFFER_SIZE=9" $INCLUDES -include compat.h `
    -o $SMALL_BUFFER_TARGET $POOL_ONE_SRCS
if ($LASTEXITCODE -ne 0) { Write-Host "FAIL" -ForegroundColor Red; exit 1 }
Write-Host "Running minimum-buffer SIL..." -ForegroundColor Cyan
& ".\$SMALL_BUFFER_TARGET"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

Write-Host "Building j1939 billion-iteration stress SIL..." -ForegroundColor Cyan
$StressFlags = "-std=c11", "-Wall", "-Wextra", "-Werror", "-O2",
    "-DJ1939_ASSERT_MODE=1", "-DJ1939_BUFFER_POOL_SIZE=1",
    "-DJ1939_TP_BUFFER_SIZE=9"
& $CC $StressFlags $INCLUDES -include compat.h -o $STRESS_TARGET $STRESS_SRCS
if ($LASTEXITCODE -ne 0) { Write-Host "FAIL" -ForegroundColor Red; exit 1 }
Write-Host "Running six billion-iteration stress campaigns..." -ForegroundColor Cyan
& ".\$STRESS_TARGET"
exit $LASTEXITCODE
