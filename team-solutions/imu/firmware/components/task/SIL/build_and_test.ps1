#!/usr/bin/env pwsh
$ErrorActionPreference = "Stop"
Set-Location -LiteralPath $PSScriptRoot
$CC = "gcc"
$COMMON_CFLAGS = "-std=c11", "-Wall", "-Wextra", "-Werror", "-g", "-O0", "-pthread"
$CFLAGS = $COMMON_CFLAGS + "-DTASK_ASSERT_MODE=1", "-DTASK_SIL_ALLOC_HOOK=1", "-Dmalloc=task_test_malloc"
$INCLUDES = "-I../../base", "-I..", "-I."
$SRCS = "test_main.c", "../task.c"
$TARGET = "test_task.exe"
Write-Host "Building task SIL..." -ForegroundColor Cyan
& $CC $CFLAGS $INCLUDES -include compat.h -o $TARGET $SRCS
if ($LASTEXITCODE -ne 0) { Write-Host "FAIL" -ForegroundColor Red; exit 1 }
Write-Host "Running..." -ForegroundColor Cyan
& ".\$TARGET"
$default_exit = $LASTEXITCODE

$TARGET_ONCE = "test_task_once.exe"
Write-Host "Building task SIL with once-task mode..." -ForegroundColor Cyan
& $CC $CFLAGS "-DONCE_TASK_MAX_NUM=2" $INCLUDES -include compat.h -o $TARGET_ONCE $SRCS
if ($LASTEXITCODE -ne 0) { Write-Host "FAIL" -ForegroundColor Red; exit 1 }
Write-Host "Running once-task mode..." -ForegroundColor Cyan
& ".\$TARGET_ONCE"
$once_exit = $LASTEXITCODE

$TARGET_ONCE_ONLY = "test_task_once_only.exe"
Write-Host "Building task SIL with once-only mode..." -ForegroundColor Cyan
& $CC $CFLAGS "-DONCE_TASK_MAX_NUM=2" "-DCYCLE_TASK_MAX_NUM=0" $INCLUDES -include compat.h -o $TARGET_ONCE_ONLY $SRCS
if ($LASTEXITCODE -ne 0) { Write-Host "FAIL" -ForegroundColor Red; exit 1 }
Write-Host "Running once-only mode..." -ForegroundColor Cyan
& ".\$TARGET_ONCE_ONLY"
$once_only_exit = $LASTEXITCODE

$TARGET_DISABLED = "test_task_disabled.exe"
Write-Host "Building task SIL with all task slots disabled..." -ForegroundColor Cyan
& $CC $CFLAGS "-DONCE_TASK_MAX_NUM=0" "-DCYCLE_TASK_MAX_NUM=0" $INCLUDES -include compat.h -o $TARGET_DISABLED $SRCS
if ($LASTEXITCODE -ne 0) { Write-Host "FAIL" -ForegroundColor Red; exit 1 }
Write-Host "Running all-disabled mode..." -ForegroundColor Cyan
& ".\$TARGET_DISABLED"
$disabled_exit = $LASTEXITCODE

$TARGET_MAX = "test_task_max_slots.exe"
Write-Host "Building task SIL with 256 once/cycle slots..." -ForegroundColor Cyan
& $CC $CFLAGS "-DONCE_TASK_MAX_NUM=256" "-DCYCLE_TASK_MAX_NUM=256" $INCLUDES -include compat.h -o $TARGET_MAX $SRCS
if ($LASTEXITCODE -ne 0) { Write-Host "FAIL" -ForegroundColor Red; exit 1 }
Write-Host "Running 256-slot mode..." -ForegroundColor Cyan
& ".\$TARGET_MAX"
$max_exit = $LASTEXITCODE

$OBJECT_DISABLED_NONE = Join-Path $env:TEMP "task_disabled_assert_none.o"
$OBJECT_ONCE_ONLY_NONE = Join-Path $env:TEMP "task_once_only_assert_none.o"
Write-Host "Strict-compiling disabled feature modes with assertions off..." -ForegroundColor Cyan
& $CC $COMMON_CFLAGS "-DTASK_ASSERT_MODE=0" "-DONCE_TASK_MAX_NUM=0" "-DCYCLE_TASK_MAX_NUM=0" $INCLUDES -c "../task.c" -o $OBJECT_DISABLED_NONE
$disabled_none_compile_exit = $LASTEXITCODE
Remove-Item -LiteralPath $OBJECT_DISABLED_NONE -ErrorAction SilentlyContinue
if ($disabled_none_compile_exit -ne 0) { Write-Host "FAIL" -ForegroundColor Red; exit 1 }
& $CC $COMMON_CFLAGS "-DTASK_ASSERT_MODE=0" "-DONCE_TASK_MAX_NUM=2" "-DCYCLE_TASK_MAX_NUM=0" $INCLUDES -c "../task.c" -o $OBJECT_ONCE_ONLY_NONE
$once_only_none_compile_exit = $LASTEXITCODE
Remove-Item -LiteralPath $OBJECT_ONCE_ONLY_NONE -ErrorAction SilentlyContinue
if ($once_only_none_compile_exit -ne 0) { Write-Host "FAIL" -ForegroundColor Red; exit 1 }

if ($default_exit -ne 0 -or $once_exit -ne 0 -or
    $once_only_exit -ne 0 -or $disabled_exit -ne 0 -or
    $max_exit -ne 0) {
    exit 1
}
exit 0
