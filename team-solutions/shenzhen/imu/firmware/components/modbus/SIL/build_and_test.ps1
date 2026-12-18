#!/usr/bin/env pwsh
$ErrorActionPreference = "Stop"
Set-Location -LiteralPath $PSScriptRoot
$CC = "gcc"
$SANITIZER_CC = if ($env:MODBUS_SANITIZER_CC) {
    $env:MODBUS_SANITIZER_CC
} else {
    $CC
}
if (Test-Path -LiteralPath $SANITIZER_CC -PathType Leaf) {
    $env:Path = "$(Split-Path -Parent $SANITIZER_CC);$env:Path"
}
$STRICT_CFLAGS = "-std=c11", "-Wall", "-Wextra", "-Werror", "-Wstrict-aliasing=2", "-fstrict-aliasing"
$CFLAGS = $STRICT_CFLAGS + @("-g", "-O0", "-DMODBUS_ASSERT_MODE=1")
$STRESS_CFLAGS = $STRICT_CFLAGS + @("-O2", "-DMODBUS_ASSERT_MODE=1", "-DMODBUS_STRESS_ITERATIONS=1000000000ULL")
$INCLUDES = "-I../../base", "-I../base", "-I..", "-I."
$PRODUCTION_SRCS = "../modbus.c", "../modbus_rtu.c", "../modbus_rtu_slave.c", "../modbus_rtu_master.c", "../modbus_tcp.c", "../modbus_tcp_master.c", "../modbus_tcp_slave.c"
$PUBLIC_HEADERS = "modbus_config.h", "modbus_define.h", "modbus.h", "modbus_rtu.h", "modbus_rtu_master.h", "modbus_rtu_slave.h", "modbus_tcp.h", "modbus_tcp_master.h", "modbus_tcp_slave.h"

Write-Host "=== modbus SIL ===" -ForegroundColor Cyan

# RTU tests
Write-Host "Building RTU..." -ForegroundColor Cyan
$SRCS_RTU = "test_main.c", "../modbus.c", "../modbus_rtu.c", "../modbus_rtu_slave.c", "../modbus_rtu_master.c"
& $CC $CFLAGS $INCLUDES -include compat.h -o "test_modbus.exe" $SRCS_RTU
if ($LASTEXITCODE -ne 0) { Write-Host "FAIL RTU build" -ForegroundColor Red; exit 1 }
Write-Host "Running RTU..." -ForegroundColor Cyan
& ".\test_modbus.exe"
$rtu_exit = $LASTEXITCODE

# TCP tests
Write-Host "Building TCP..." -ForegroundColor Cyan
$SRCS_TCP = "test_modbus_tcp.c", "../modbus.c", "../modbus_tcp.c", "../modbus_tcp_master.c", "../modbus_tcp_slave.c", "../modbus_rtu.c"
& $CC $CFLAGS $INCLUDES -include compat.h -o "test_modbus_tcp_sil.exe" $SRCS_TCP
if ($LASTEXITCODE -ne 0) { Write-Host "FAIL TCP build" -ForegroundColor Red; exit 1 }
Write-Host "Running TCP..." -ForegroundColor Cyan
& ".\test_modbus_tcp_sil.exe"
$tcp_exit = $LASTEXITCODE

# Public lifecycle and buffer-view tests
Write-Host "Building lifecycle API suite..." -ForegroundColor Cyan
$SRCS_LIFECYCLE = "test_modbus_lifecycle.c", "../modbus.c", "../modbus_rtu.c", "../modbus_rtu_slave.c", "../modbus_rtu_master.c", "../modbus_tcp.c", "../modbus_tcp_master.c", "../modbus_tcp_slave.c"
& $CC $CFLAGS $INCLUDES -include compat.h -o "test_modbus_lifecycle.exe" $SRCS_LIFECYCLE
if ($LASTEXITCODE -ne 0) { Write-Host "FAIL lifecycle build" -ForegroundColor Red; exit 1 }
Write-Host "Running lifecycle API suite..." -ForegroundColor Cyan
& ".\test_modbus_lifecycle.exe"
$lifecycle_exit = $LASTEXITCODE

# Independent wire-vector tests
Write-Host "Building wire-vector suite..." -ForegroundColor Cyan
$SRCS_VECTORS = "test_modbus_vectors.c", "../modbus_rtu.c"
& $CC $CFLAGS $INCLUDES -include compat.h -o "test_modbus_vectors.exe" $SRCS_VECTORS
if ($LASTEXITCODE -ne 0) { Write-Host "FAIL wire-vector build" -ForegroundColor Red; exit 1 }
Write-Host "Running wire-vector suite..." -ForegroundColor Cyan
& ".\test_modbus_vectors.exe"
$vectors_exit = $LASTEXITCODE

# Independent function-code matrix (FC02/FC04/FC05 and exception codes)
Write-Host "Building function-matrix suite..." -ForegroundColor Cyan
$SRCS_FUNCTIONS = "test_modbus_function_matrix.c", "../modbus.c", "../modbus_rtu.c", "../modbus_rtu_slave.c", "../modbus_rtu_master.c", "../modbus_tcp.c", "../modbus_tcp_master.c", "../modbus_tcp_slave.c"
& $CC $CFLAGS $INCLUDES -include compat.h -o "test_modbus_function_matrix.exe" $SRCS_FUNCTIONS
if ($LASTEXITCODE -ne 0) { Write-Host "FAIL function-matrix build" -ForegroundColor Red; exit 1 }
Write-Host "Running function-matrix suite..." -ForegroundColor Cyan
& ".\test_modbus_function_matrix.exe"
$functions_exit = $LASTEXITCODE

# Exhaustive ranges, fragmentation, recovery, and isolation
Write-Host "Building exhaustive range suite..." -ForegroundColor Cyan
$SRCS_EXHAUSTIVE = "test_modbus_exhaustive.c", "../modbus.c", "../modbus_rtu.c", "../modbus_rtu_slave.c", "../modbus_rtu_master.c", "../modbus_tcp.c", "../modbus_tcp_master.c", "../modbus_tcp_slave.c"
& $CC $CFLAGS $INCLUDES -include compat.h -o "test_modbus_exhaustive.exe" $SRCS_EXHAUSTIVE
if ($LASTEXITCODE -ne 0) { Write-Host "FAIL exhaustive build" -ForegroundColor Red; exit 1 }
Write-Host "Running exhaustive range suite..." -ForegroundColor Cyan
& ".\test_modbus_exhaustive.exe"
$exhaustive_exit = $LASTEXITCODE

# Ownership, reinitialization, broadcast, and coil-padding regressions
Write-Host "Building regression suite..." -ForegroundColor Cyan
$SRCS_REGRESSIONS = "test_modbus_regressions.c", "../modbus.c", "../modbus_rtu.c", "../modbus_rtu_slave.c", "../modbus_rtu_master.c", "../modbus_tcp.c", "../modbus_tcp_master.c", "../modbus_tcp_slave.c"
& $CC $CFLAGS $INCLUDES -include compat.h -o "test_modbus_regressions.exe" $SRCS_REGRESSIONS
if ($LASTEXITCODE -ne 0) { Write-Host "FAIL regression build" -ForegroundColor Red; exit 1 }
Write-Host "Running regression suite..." -ForegroundColor Cyan
& ".\test_modbus_regressions.exe"
$regressions_exit = $LASTEXITCODE

# Minimum supported RTU and TCP buffer configurations
Write-Host "Building minimum-buffer suite..." -ForegroundColor Cyan
$SMALL_BUFFER_FLAGS = "-DMODBUS_RTU_BUFFER_SIZE=8", "-DMODBUS_TCP_BUFFER_SIZE=12"
$SRCS_SMALL_BUFFERS = "test_modbus_small_buffers.c", "../modbus.c", "../modbus_rtu.c", "../modbus_rtu_slave.c", "../modbus_rtu_master.c", "../modbus_tcp.c", "../modbus_tcp_master.c", "../modbus_tcp_slave.c"
& $CC $CFLAGS $SMALL_BUFFER_FLAGS $INCLUDES -include compat.h -o "test_modbus_small_buffers.exe" $SRCS_SMALL_BUFFERS
if ($LASTEXITCODE -ne 0) { Write-Host "FAIL minimum-buffer build" -ForegroundColor Red; exit 1 }
Write-Host "Running minimum-buffer suite..." -ForegroundColor Cyan
& ".\test_modbus_small_buffers.exe"
$small_buffers_exit = $LASTEXITCODE

# Compile-time TCP buffer upper-bound gate
Write-Host "Checking TCP buffer upper-bound rejection..." -ForegroundColor Cyan
$saved_error_action = $ErrorActionPreference
$ErrorActionPreference = "Continue"
& $CC $CFLAGS "-DMODBUS_TCP_BUFFER_SIZE=261" $INCLUDES -include compat.h -c "test_modbus_vectors.c" -o "invalid_tcp_buffer_check.o" 2>$null
$invalid_buffer_exit = $LASTEXITCODE
$ErrorActionPreference = $saved_error_action
if ($invalid_buffer_exit -eq 0) {
    Remove-Item -LiteralPath "invalid_tcp_buffer_check.o" -ErrorAction SilentlyContinue
    Write-Host "FAIL TCP buffer size 261 compiled" -ForegroundColor Red
    exit 1
}
Remove-Item -LiteralPath "invalid_tcp_buffer_check.o" -ErrorAction SilentlyContinue

# Every public header must compile by itself without the SIL compatibility include.
Write-Host "Checking standalone public headers..." -ForegroundColor Cyan
foreach ($header in $PUBLIC_HEADERS) {
    Set-Content -LiteralPath "public_header_check.c" -Encoding ascii -Value "#include `"$header`""
    & $CC $STRICT_CFLAGS -O2 $INCLUDES -fsyntax-only "public_header_check.c"
    if ($LASTEXITCODE -ne 0) {
        Remove-Item -LiteralPath "public_header_check.c" -ErrorAction SilentlyContinue
        Write-Host "FAIL standalone header $header" -ForegroundColor Red
        exit 1
    }
}
Remove-Item -LiteralPath "public_header_check.c" -ErrorAction SilentlyContinue

# Build every production translation unit and run one behavior vector in each assert mode.
Write-Host "Checking assert-mode matrix..." -ForegroundColor Cyan
foreach ($assert_mode in 0, 1, 2) {
    $assert_flag = "-DMODBUS_ASSERT_MODE=$assert_mode"
    foreach ($source in $PRODUCTION_SRCS) {
        & $CC $STRICT_CFLAGS -O2 $assert_flag $INCLUDES -fsyntax-only $source
        if ($LASTEXITCODE -ne 0) {
            Write-Host "FAIL assert mode $assert_mode source $source" -ForegroundColor Red
            exit 1
        }
    }
    $assert_target = "test_modbus_assert_mode_$assert_mode.exe"
    & $CC $STRICT_CFLAGS -O2 $assert_flag $INCLUDES -include compat.h -o $assert_target "test_modbus_vectors.c" "../modbus_rtu.c"
    if ($LASTEXITCODE -ne 0) { Write-Host "FAIL assert mode $assert_mode build" -ForegroundColor Red; exit 1 }
    & ".\$assert_target"
    if ($LASTEXITCODE -ne 0) { Write-Host "FAIL assert mode $assert_mode behavior" -ForegroundColor Red; exit 1 }
    Remove-Item -LiteralPath $assert_target -ErrorAction SilentlyContinue
}

# Compile every source and test translation unit with the target compiler.
Write-Host "Checking Arm C11 matrix..." -ForegroundColor Cyan
$target_command = Get-Command "arm-none-eabi-gcc" -ErrorAction SilentlyContinue
if ($null -eq $target_command) {
    Write-Host "FAIL arm-none-eabi-gcc is required" -ForegroundColor Red
    exit 1
}
$TARGET_CC = $target_command.Source
foreach ($assert_mode in 0, 1, 2) {
    $assert_flag = "-DMODBUS_ASSERT_MODE=$assert_mode"
    foreach ($source in $PRODUCTION_SRCS) {
        & $TARGET_CC $STRICT_CFLAGS -O2 $assert_flag $INCLUDES -fsyntax-only $source
        if ($LASTEXITCODE -ne 0) {
            Write-Host "FAIL Arm assert mode $assert_mode source $source" -ForegroundColor Red
            exit 1
        }
    }
}
foreach ($source in Get-ChildItem -LiteralPath . -Filter "*.c" | Select-Object -ExpandProperty Name) {
    & $TARGET_CC $CFLAGS $INCLUDES -include compat.h -fsyntax-only $source
    if ($LASTEXITCODE -ne 0) { Write-Host "FAIL Arm SIL source $source" -ForegroundColor Red; exit 1 }
}
foreach ($source in $PRODUCTION_SRCS) {
    & $TARGET_CC $STRICT_CFLAGS -O2 -DMODBUS_ASSERT_MODE=1 -DMODBUS_RTU_BUFFER_SIZE=8 -DMODBUS_TCP_BUFFER_SIZE=12 $INCLUDES -fsyntax-only $source
    if ($LASTEXITCODE -ne 0) { Write-Host "FAIL Arm minimum-buffer source $source" -ForegroundColor Red; exit 1 }
    & $TARGET_CC $STRICT_CFLAGS -O2 -DMODBUS_ASSERT_MODE=1 -U__BYTE_ORDER__ -D__BYTE_ORDER__=__ORDER_BIG_ENDIAN__ $INCLUDES -fsyntax-only $source
    if ($LASTEXITCODE -ne 0) { Write-Host "FAIL Arm big-endian branch source $source" -ForegroundColor Red; exit 1 }
}
foreach ($header in $PUBLIC_HEADERS) {
    Set-Content -LiteralPath "public_header_check.c" -Encoding ascii -Value "#include `"$header`""
    & $TARGET_CC $STRICT_CFLAGS -O2 $INCLUDES -fsyntax-only "public_header_check.c"
    if ($LASTEXITCODE -ne 0) {
        Remove-Item -LiteralPath "public_header_check.c" -ErrorAction SilentlyContinue
        Write-Host "FAIL Arm standalone header $header" -ForegroundColor Red
        exit 1
    }
}
Remove-Item -LiteralPath "public_header_check.c" -ErrorAction SilentlyContinue

# Run ASan/UBSan suites when the host toolchain and runtime support them.
Write-Host "Checking host sanitizer support..." -ForegroundColor Cyan
$SANITIZER_FLAGS = "-fsanitize=address,undefined", "-fno-omit-frame-pointer"
Set-Content -LiteralPath "sanitizer_probe.c" -Encoding ascii -Value @(
    "/// @file  sanitizer_probe.c",
    "/// @brief Host sanitizer availability probe.",
    "",
    "/// @brief Return successfully when the sanitizer runtime starts.",
    "/// @return 0 after process startup.",
    "int main(void) { return 0; }"
)
$saved_error_action = $ErrorActionPreference
$ErrorActionPreference = "Continue"
& $SANITIZER_CC $STRICT_CFLAGS $SANITIZER_FLAGS -o "sanitizer_probe.exe" "sanitizer_probe.c" 2>$null
$sanitizer_build_exit = $LASTEXITCODE
$sanitizer_run_exit = 1
if ($sanitizer_build_exit -eq 0) {
    & ".\sanitizer_probe.exe"
    $sanitizer_run_exit = $LASTEXITCODE
}
$ErrorActionPreference = $saved_error_action
Remove-Item -LiteralPath "sanitizer_probe.c", "sanitizer_probe.exe" -ErrorAction SilentlyContinue
if (($sanitizer_build_exit -eq 0) -and ($sanitizer_run_exit -eq 0)) {
    Write-Host "Running sanitizer RTU/TCP/lifecycle suites..." -ForegroundColor Cyan
    & $SANITIZER_CC $CFLAGS $SANITIZER_FLAGS $INCLUDES -include compat.h -o "test_modbus_sanitized.exe" $SRCS_RTU
    if ($LASTEXITCODE -ne 0) { Write-Host "FAIL sanitizer RTU build" -ForegroundColor Red; exit 1 }
    & ".\test_modbus_sanitized.exe"
    if ($LASTEXITCODE -ne 0) { Write-Host "FAIL sanitizer RTU run" -ForegroundColor Red; exit 1 }
    & $SANITIZER_CC $CFLAGS $SANITIZER_FLAGS $INCLUDES -include compat.h -o "test_modbus_tcp_sanitized.exe" $SRCS_TCP
    if ($LASTEXITCODE -ne 0) { Write-Host "FAIL sanitizer TCP build" -ForegroundColor Red; exit 1 }
    & ".\test_modbus_tcp_sanitized.exe"
    if ($LASTEXITCODE -ne 0) { Write-Host "FAIL sanitizer TCP run" -ForegroundColor Red; exit 1 }
    & $SANITIZER_CC $CFLAGS $SANITIZER_FLAGS $INCLUDES -include compat.h -o "test_modbus_lifecycle_sanitized.exe" $SRCS_LIFECYCLE
    if ($LASTEXITCODE -ne 0) { Write-Host "FAIL sanitizer lifecycle build" -ForegroundColor Red; exit 1 }
    & ".\test_modbus_lifecycle_sanitized.exe"
    if ($LASTEXITCODE -ne 0) { Write-Host "FAIL sanitizer lifecycle run" -ForegroundColor Red; exit 1 }
    Remove-Item -LiteralPath "test_modbus_sanitized.exe", "test_modbus_tcp_sanitized.exe", "test_modbus_lifecycle_sanitized.exe" -ErrorAction SilentlyContinue
} else {
    Write-Host "ASan/UBSan unavailable in the host toolchain; sanitizer run not supported." -ForegroundColor Yellow
}

# Stack-usage gate for the stream parser
Write-Host "Checking TCP receive stack usage..." -ForegroundColor Cyan
& $CC $CFLAGS $INCLUDES -include compat.h -fstack-usage -c "../modbus_tcp.c" -o "modbus_tcp_stack_check.o"
if ($LASTEXITCODE -ne 0) { Write-Host "FAIL TCP stack-usage build" -ForegroundColor Red; exit 1 }
$stack_line = Get-Content -LiteralPath "modbus_tcp_stack_check.su" | Where-Object { $_ -match "modbus_tcp_recv" }
if (($null -eq $stack_line) -or ($stack_line -notmatch "modbus_tcp_recv\s+([0-9]+)\s+static") -or ([uint32]$Matches[1] -gt 128)) {
    Remove-Item -LiteralPath "modbus_tcp_stack_check.o", "modbus_tcp_stack_check.su" -ErrorAction SilentlyContinue
    Write-Host "FAIL TCP receive stack usage" -ForegroundColor Red
    exit 1
}
Remove-Item -LiteralPath "modbus_tcp_stack_check.o", "modbus_tcp_stack_check.su" -ErrorAction SilentlyContinue

# Mandatory RTU and TCP billion-input byte-stream campaigns.
Write-Host "Building billion-input stress gates..." -ForegroundColor Cyan
$SRCS_STRESS = @("test_modbus_stress.c") + $PRODUCTION_SRCS
& $CC $STRESS_CFLAGS $INCLUDES -include compat.h -o "test_modbus_stress.exe" $SRCS_STRESS
if ($LASTEXITCODE -ne 0) { Write-Host "FAIL stress build" -ForegroundColor Red; exit 1 }
Write-Host "Running billion-input stress gates..." -ForegroundColor Cyan
& ".\test_modbus_stress.exe"
$stress_exit = $LASTEXITCODE

if ($rtu_exit -ne 0 -or $tcp_exit -ne 0 -or
    $lifecycle_exit -ne 0 -or $vectors_exit -ne 0 -or
    $functions_exit -ne 0 -or $exhaustive_exit -ne 0 -or
    $regressions_exit -ne 0 -or $small_buffers_exit -ne 0 -or
    $stress_exit -ne 0) {
    Write-Host "=== SOME TESTS FAILED ===" -ForegroundColor Red
    exit 1
}
Write-Host "=== ALL PASSED ===" -ForegroundColor Green
exit 0
