#requires -Version 5.1
<#
  Сборка прошивки одной лабораторной работы РФБС для К1921ВГ015.

  Требуются:
    * NIIET K1921VG015 SDK (папка с platform/Device/K1921VG015 и platform/retarget);
    * RISC-V GCC (xPack riscv-none-elf-gcc 14.2.0-3 или совместимый).

  Пример:
    .\build_mcu_lab.ps1 -Lab 2 `
      -SdkDir C:\SDK\k1921vg015_sdk `
      -Gcc C:\toolchains\xpack-riscv-none-elf-gcc\bin\riscv-none-elf-gcc.exe `
      -SrcDir ..\lab2\src -OutDir .\build\lab2
#>
param(
    [Parameter(Mandatory = $true)]
    [ValidateSet(2, 3, 5, 6, 7)]
    [int]$Lab,
    [Parameter(Mandatory = $true)]
    [string]$SdkDir,
    [Parameter(Mandatory = $true)]
    [string]$Gcc,
    [Parameter(Mandatory = $true)]
    [string]$SrcDir,
    [string]$OutDir = (Join-Path (Get-Location) "build\lab$Lab")
)

$ErrorActionPreference = 'Stop'

if (-not (Test-Path -LiteralPath $Gcc)) {
    throw "GCC not found: $Gcc"
}
if (-not (Test-Path -LiteralPath (Join-Path $SdkDir 'platform\Device\K1921VG015\include\K1921VG015.h'))) {
    throw "NIIET SDK not found in: $SdkDir"
}
if (-not (Test-Path -LiteralPath (Join-Path $SrcDir 'main.c'))) {
    throw "main.c not found in: $SrcDir"
}

$includeSdk = Join-Path $SdkDir 'platform\Device\K1921VG015\include'
$retargetDir = Join-Path $SdkDir 'platform\retarget\Template\K1921VG015'
$ldDir = Join-Path $SdkDir 'platform\Device\K1921VG015\ldscripts'
$ldScript = Join-Path $ldDir 'k1921vg015_flash.ld'
$sizeExe = Join-Path (Split-Path -Parent $Gcc) 'riscv-none-elf-size.exe'

New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$tmp = Join-Path $OutDir 'tmp'
New-Item -ItemType Directory -Force -Path $tmp | Out-Null

$oldTmp = $env:TMP
$oldTemp = $env:TEMP
$env:TMP = $tmp
$env:TEMP = $tmp

$flags = @(
    '-march=rv32imfc_zicsr_zifencei',
    '-mabi=ilp32f',
    '-O2', '-g',
    '-ffunction-sections', '-fdata-sections',
    '-Wall', '-Wextra',
    '-Wno-array-bounds',   # известное предупреждение внутреннего sys_init.c из SDK
    '-std=gnu99',
    '-DHSECLK_VAL=16000000', '-DSYSCLK_PLL', '-DCKO_PLL0',
    '-DRETARGET', '-DUSE_LIBC',
    "-I$includeSdk",
    "-I$retargetDir",
    "-I$SrcDir",
    '-nostartfiles',
    '-Wl,--gc-sections',
    '-specs=nano.specs',
    '-L', $ldDir,
    '-T', $ldScript
)

$sources = @(
    (Join-Path $SrcDir 'main.c'),
    (Join-Path $SdkDir 'platform\Device\K1921VG015\source\startup_k1921vg015.S'),
    (Join-Path $SdkDir 'platform\Device\K1921VG015\source\system_k1921vg015.c'),
    (Join-Path $SdkDir 'platform\Device\K1921VG015\source\sys_init.c'),
    (Join-Path $SdkDir 'platform\Device\K1921VG015\source\plic.c'),
    (Join-Path $SdkDir 'platform\Device\K1921VG015\source\mtimer.c'),
    (Join-Path $SdkDir 'platform\Device\K1921VG015\source\riscv-irq.c'),
    (Join-Path $SdkDir 'platform\retarget\Template\K1921VG015\retarget.c')
)

$elf = Join-Path $OutDir "lab$Lab.elf"
try {
    & $Gcc @flags @sources -o $elf
    if ($LASTEXITCODE -ne 0) { throw "Build failed with exit code $LASTEXITCODE" }
    if (Test-Path -LiteralPath $sizeExe) {
        & $sizeExe $elf
    } else {
        Write-Host "Built: $elf"
    }
} finally {
    $env:TMP = $oldTmp
    $env:TEMP = $oldTemp
}
