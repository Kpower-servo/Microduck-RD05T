#!/usr/bin/env pwsh
$ErrorActionPreference = "Stop"
$originalLocation = Get-Location
$originalPath = $env:PATH
$originalPython = Get-Command "python" -ErrorAction SilentlyContinue

try {
    Set-Location -LiteralPath $PSScriptRoot
    $compiler = Get-Command "gcc" -ErrorAction SilentlyContinue
    if ($compiler) {
        $compilerPath = $compiler.Source
    }
    else {
        $clang = Get-Command "clang" -ErrorAction SilentlyContinue
        $compilerPath = if ($clang) { $clang.Source } else { $null }
    }
    if (-not $compilerPath) {
        throw "No GCC or Clang compiler is available."
    }

    # MSYS2 subprocesses must resolve their matching runtime and compiler helpers.
    $env:PATH = (Split-Path -Parent $compilerPath) + ";" + $env:PATH
    $commonFlags = @("-std=c11", "-Wall", "-Wextra", "-Werror", "-g", "-O2")
    $includes = @("-I../../base", "-I..", "-I.")
    $target = "test_dynamixel.exe"

    Write-Host "Building complete dynamixel SIL (CC=$compilerPath)..." -ForegroundColor Cyan
    & $compilerPath $commonFlags $includes -DDYNAMIXEL_ASSERT_MODE=1 -include compat.h `
        -o $target test_main.c test_fast.c ../dynamixel.c
    if ($LASTEXITCODE -ne 0) {
        throw "Main SIL compilation failed with exit code $LASTEXITCODE."
    }

    foreach ($mode in @(0, 1, 2)) {
        $fastTarget = "test_fast_${mode}.exe"
        Write-Host "Building Fast response chains: assert=$mode (UBSan)..." -ForegroundColor Cyan
        & $compilerPath $commonFlags $includes "-DDYNAMIXEL_ASSERT_MODE=$mode" `
            -DDYNAMIXEL_FAST_STANDALONE -include compat.h `
            -fsanitize=undefined -fsanitize-undefined-trap-on-error `
            -o $fastTarget test_fast.c ../dynamixel.c
        if ($LASTEXITCODE -ne 0) {
            throw "Fast chain compilation failed: assert=$mode."
        }
        & ".\$fastTarget"
        if ($LASTEXITCODE -ne 0) {
            throw "Fast chain UBSan regression failed: assert=$mode exit=$LASTEXITCODE."
        }

        foreach ($capacity in @(11, 256, 65542)) {
            $defines = @("-DDYNAMIXEL_ASSERT_MODE=$mode", "-DDYNAMIXEL_BUFFER_SIZE=$capacity")
            foreach ($header in @("dynamixel_config.h", "dynamixel_define.h", "dynamixel.h")) {
                "#include `"$header`"" | & $compilerPath $commonFlags $includes $defines -x c -fsyntax-only -
                if ($LASTEXITCODE -ne 0) {
                    throw "Standalone header $header failed: assert=$mode buffer=$capacity."
                }
            }

            $protocolTarget = "test_protocol_${mode}_${capacity}.exe"
            Write-Host "Building protocol boundaries: assert=$mode buffer=$capacity (UBSan)..." -ForegroundColor Cyan
            & $compilerPath $commonFlags $includes $defines -include compat.h `
                -fsanitize=undefined -fsanitize-undefined-trap-on-error `
                -o $protocolTarget test_protocol.c ../dynamixel.c
            if ($LASTEXITCODE -ne 0) {
                throw "Protocol matrix compilation failed: assert=$mode buffer=$capacity."
            }
            & ".\$protocolTarget"
            if ($LASTEXITCODE -ne 0) {
                throw "Protocol matrix failed: assert=$mode buffer=$capacity exit=$LASTEXITCODE."
            }
        }
    }

    $pythonCandidates = @()
    if ($originalPython) {
        $pythonCandidates += $originalPython.Source
    }
    $pythonCandidates += (Get-Command "python3" -ErrorAction SilentlyContinue).Source
    $pythonPath = $null
    foreach ($candidate in ($pythonCandidates | Select-Object -Unique)) {
        if (-not (Test-Path -LiteralPath $candidate)) {
            continue
        }
        & $candidate -c "import serial" 2>$null
        if ($LASTEXITCODE -eq 0) {
            $pythonPath = $candidate
            break
        }
    }
    if (-not $pythonPath) {
        throw "Python 3 with pyserial is required for the official SDK interoperability checks."
    }
    Write-Host "Running the pinned official ROBOTIS Python and C++ SDK interoperability checks..." -ForegroundColor Cyan
    & $pythonPath test_sdk.py --cc $compilerPath
    if ($LASTEXITCODE -ne 0) {
        throw "Official SDK interoperability failed with exit code $LASTEXITCODE."
    }

    Write-Host "Running complete SIL, including 2,000,000,000 deterministic stress inputs..." -ForegroundColor Cyan
    & ".\$target"
    if ($LASTEXITCODE -ne 0) {
        throw "Complete SIL failed with exit code $LASTEXITCODE."
    }
    Write-Host "All dynamixel SIL and configuration checks passed." -ForegroundColor Green
}
catch {
    Write-Host "FAIL: $_" -ForegroundColor Red
    exit 1
}
finally {
    $env:PATH = $originalPath
    Set-Location -LiteralPath $originalLocation
}
exit 0
