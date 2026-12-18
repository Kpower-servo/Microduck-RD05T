# Build and execute the CANopen SIL and strict compile matrix.
param(
    [string]$HostCompiler = "",
    [string]$ArmCompiler = ""
)
$ErrorActionPreference = "Stop"

$root = (Resolve-Path (Join-Path $PSScriptRoot "..\..")).Path
$build = Join-Path $PSScriptRoot "build"
$hostGcc = $HostCompiler
$armGcc = $ArmCompiler
if (-not $hostGcc)
{
    $gccCommand = Get-Command gcc -ErrorAction SilentlyContinue
    if (-not $gccCommand) { throw "Host GCC was not found on PATH; pass -HostCompiler explicitly." }
    $hostGcc = $gccCommand.Source
}
if (-not $armGcc)
{
    $armCommand = Get-Command arm-none-eabi-gcc -ErrorAction SilentlyContinue
    if (-not $armCommand) { throw "Arm GCC was not found on PATH; pass -ArmCompiler explicitly." }
    $armGcc = $armCommand.Source
}

if (-not (Test-Path $hostGcc))
{
    throw "MinGW GCC was not found at $hostGcc"
}
if (-not (Test-Path $armGcc))
{
    throw "Arm GCC was not found at $armGcc"
}
$env:PATH = (Split-Path $hostGcc) + [IO.Path]::PathSeparator + $env:PATH
if ((Test-Path $build) -and -not ((Resolve-Path $build).Path.StartsWith($root)))
{
    throw "Refusing to clean a build directory outside the repository"
}
if (Test-Path $build)
{
    Remove-Item -LiteralPath $build -Recurse -Force
}
(New-Item -ItemType Directory -Path $build) | Out-Null

function Invoke-Checked
{
    param(
        [string]$Label,
        [string]$Tool,
        [string[]]$Arguments
    )

    Write-Host "[RUN] $Label"
    & $Tool @Arguments
    if ($LASTEXITCODE -ne 0)
    {
        throw "$Label failed with exit code $LASTEXITCODE"
    }
}

$common = @(
    "-std=c11", "-Wall", "-Wextra", "-Werror", "-Wpedantic",
    "-fstrict-aliasing", "-Wstrict-aliasing=2",
    "-I$root", "-I$(Join-Path $root 'base')", "-I$(Join-Path $root 'canopen')"
)
$sources = @(
    (Join-Path $root "canopen\canopen.c"),
    (Join-Path $root "canopen\canopen_slave.c"),
    (Join-Path $root "canopen\canopen_master.c"),
    (Join-Path $root "canopen\SIL\test_main.c"),
    (Join-Path $root "canopen\SIL\test_sync_timing.c"),
    (Join-Path $root "canopen\SIL\test_safety_timing.c"),
    (Join-Path $root "canopen\SIL\test_lss_timing.c"),
    (Join-Path $root "canopen\SIL\test_profile_integration.c")
)

$subProtocolSources = @(
    (Join-Path $root "canopen\canopen_slave_305.c"),
    (Join-Path $root "canopen\canopen_master_305.c"),
    (Join-Path $root "canopen\canopen_slave_402.c"),
    (Join-Path $root "canopen\canopen_slave_302.c"),
    (Join-Path $root "canopen\canopen_slave_401.c"),
    (Join-Path $root "canopen\canopen_slave_406.c"),
    (Join-Path $root "canopen\canopen_slave_304.c")
)

$subProtocolDefines = @(
    "-DCANOPEN_ENABLE_305=1",
    "-DCANOPEN_ENABLE_402=1",
    "-DCANOPEN_ENABLE_302=1",
    "-DCANOPEN_ENABLE_401=1",
    "-DCANOPEN_ENABLE_406=1",
    "-DCANOPEN_ENABLE_304=1"
)

foreach ($mode in @(
    @{ Name = "return"; Value = "1" },
    @{ Name = "none"; Value = "0" },
    @{ Name = "loop"; Value = "2" }
))
{
    $exe = Join-Path $build "canopen_sil_$($mode.Name).exe"
    Invoke-Checked "MinGW SIL compile ($($mode.Name))" $hostGcc (
        $common + @("-O2", "-DCANOPEN_ASSERT_MODE=$($mode.Value)") +
        $sources + @("-o", $exe)
    )
    Invoke-Checked "MinGW SIL run ($($mode.Name))" $exe @()
}

$extendedSdoExe = Join-Path $build "canopen_sil_sdo_channels.exe"
Invoke-Checked "MinGW expanded SDO channels compile" $hostGcc (
    $common + @("-O2", "-DCANOPEN_SLAVE_SDO_SERVER_MAX=2") +
    $sources + @("-o", $extendedSdoExe)
)
Invoke-Checked "MinGW expanded SDO channels run" $extendedSdoExe @()

$armCommon = $common + @("-mcpu=cortex-m4", "-mthumb", "-Os")
foreach ($source in ($sources + $subProtocolSources))
{
    $sourceName = [IO.Path]::GetFileNameWithoutExtension($source)
    $object = Join-Path $build ($sourceName + "_arm_all.o")
    Invoke-Checked "Arm all-enabled compile $sourceName" $armGcc (
        $armCommon + $subProtocolDefines +
        @("-fstack-usage", "-c", $source, "-o", $object)
    )
}

$zeroResources = @(
    "-DCANOPEN_MASTER_SDO_CLIENT_MAX=0",
    "-DCANOPEN_SLAVE_TPDO_MAX=0",
    "-DCANOPEN_SLAVE_RPDO_MAX=0",
    "-DCANOPEN_MASTER_TPDO_MAX=0",
    "-DCANOPEN_MASTER_RPDO_MAX=0",
    "-DCANOPEN_HEARTBEAT_CONSUMER_MAX=0",
    "-DCANOPEN_GUARDING_CONSUMER_MAX=0",
    "-DCANOPEN_EMCY_CONSUMER_MAX=0",
    "-DCANOPEN_EMCY_HISTORY_MAX=0"
)
Invoke-Checked "Arm zero optional resources" $armGcc (
    $armCommon + $zeroResources + @("-c", $sources[0], "-o",
                                    (Join-Path $build "canopen_zero.o"))
)

$maximumResources = @(
    "-DCANOPEN_SLAVE_SDO_SERVER_MAX=128",
    "-DCANOPEN_MASTER_SDO_CLIENT_MAX=128",
    "-DCANOPEN_SLAVE_TPDO_MAX=512",
    "-DCANOPEN_SLAVE_RPDO_MAX=512",
    "-DCANOPEN_MASTER_TPDO_MAX=512",
    "-DCANOPEN_MASTER_RPDO_MAX=512",
    "-DCANOPEN_PDO_MAPPING_MAX=64",
    "-DCANOPEN_HEARTBEAT_CONSUMER_MAX=127",
    "-DCANOPEN_GUARDING_CONSUMER_MAX=127",
    "-DCANOPEN_EMCY_CONSUMER_MAX=127",
    "-DCANOPEN_EMCY_HISTORY_MAX=254"
)
Invoke-Checked "Arm maximum resources" $armGcc (
    $armCommon + $maximumResources + @("-c", $sources[0], "-o",
                                       (Join-Path $build "canopen_max.o"))
)

Invoke-Checked "Arm big-endian macro branch" $armGcc (
    $armCommon + @("-U__BYTE_ORDER__", "-D__BYTE_ORDER__=__ORDER_BIG_ENDIAN__",
                   "-c", $sources[0], "-o",
                   (Join-Path $build "canopen_big_endian.o"))
)

# ---- Sub-protocol SIL (all enabled) ----
$subExe = Join-Path $build "canopen_sil_sub_all.exe"
Invoke-Checked "MinGW sub-protocol compile" $hostGcc (
    $common + @("-O2") + $subProtocolDefines +
    $sources + $subProtocolSources + @("-o", $subExe)
)
Invoke-Checked "MinGW sub-protocol run" $subExe @()

# ---- Sub-protocol zero (all disabled) ----
$subZeroExe = Join-Path $build "canopen_sil_sub_zero.exe"
Invoke-Checked "MinGW sub-protocol zero compile" $hostGcc (
    $common + @("-O2") + $sources +
    $subProtocolSources + @("-o", $subZeroExe)
)
Invoke-Checked "MinGW sub-protocol zero run" $subZeroExe @()

# These additional feature-isolation checks supplement the full stress runs above.
foreach ($profile in @("304", "305"))
{
    $profileExe = Join-Path $build "canopen_sil_${profile}_only.exe"
    Invoke-Checked "MinGW $profile-only compile" $hostGcc (
        $common + @("-O2", "-DCANOPEN_SKIP_STRESS=1", "-DCANOPEN_ENABLE_${profile}=1") +
        $sources + $subProtocolSources + @("-o", $profileExe)
    )
    Invoke-Checked "MinGW $profile-only quick run" $profileExe @()
}

foreach ($header in @(
    "canopen_config.h", "canopen_define.h", "canopen_slave.h",
    "canopen_master.h", "canopen.h", "canopen_slave_304.h",
    "canopen_slave_305.h", "canopen_master_305.h"
))
{
    $probe = Join-Path $build ("include_" + $header.Replace(".", "_") + ".c")
    Set-Content -LiteralPath $probe -Encoding Ascii -Value @(
        "#include `"$header`"",
        "int main(void) { return 0; }"
    )
    Invoke-Checked "Standalone include $header" $hostGcc (
        $common + $subProtocolDefines + @("-fsyntax-only", $probe)
    )
}

$sanitizerExe = Join-Path $build "canopen_sil_sanitized.exe"
Write-Host "[RUN] MinGW sanitizer availability"
& $hostGcc @($common + @("-O1", "-g", "-fsanitize=address,undefined",
                         "-fno-omit-frame-pointer") + $subProtocolDefines +
                         $sources + $subProtocolSources +
                         @("-o", $sanitizerExe))
if ($LASTEXITCODE -eq 0)
{
    Invoke-Checked "MinGW ASan/UBSan run" $sanitizerExe @()
}
else
{
    Write-Host "[INFO] ASan/UBSan link unavailable; checking UBSan without runtime libraries"
    $trapExe = Join-Path $build "canopen_sil_ubsan_trap.exe"
    Invoke-Checked "MinGW all-enabled UBSan trap compile" $hostGcc (
        $common + @("-O1", "-g", "-DCANOPEN_SKIP_STRESS=1",
                     "-fsanitize=undefined", "-fsanitize-undefined-trap-on-error") +
        $subProtocolDefines + $sources + $subProtocolSources + @("-o", $trapExe)
    )
    Invoke-Checked "MinGW all-enabled UBSan trap quick run" $trapExe @()
}

Write-Host "CANopen SIL and compile matrix completed"
