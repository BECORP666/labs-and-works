#requires -Version 5.1
<#
  Сборка курсовой работы (вариант 9) для К1921ВГ015.

  Требуются NIIET K1921VG015 SDK и RISC-V GCC (xPack riscv-none-elf-gcc).
  Пример:
    .\course_project\build.ps1 `
      -SdkDir C:\SDK\k1921vg015_sdk `
      -Gcc C:\toolchains\xpack-riscv-none-elf-gcc\bin\riscv-none-elf-gcc.exe
#>
param(
    [Parameter(Mandatory = $true)]
    [string]$SdkDir,
    [Parameter(Mandatory = $true)]
    [string]$Gcc,
    [string]$OutDir = (Join-Path (Get-Location) 'build\course_project')
)

$ErrorActionPreference = 'Stop'
$Here = Split-Path -Parent $MyInvocation.MyCommand.Path

if (-not (Test-Path -LiteralPath $Gcc)) {
    throw "GCC not found: $Gcc"
}
if (-not (Test-Path -LiteralPath (Join-Path $SdkDir 'platform\Device\K1921VG015\include\K1921VG015.h'))) {
    throw "NIIET SDK not found in: $SdkDir"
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
    '-Wno-array-bounds',
    '-std=gnu99',
    '-DHSECLK_VAL=16000000', '-DSYSCLK_PLL', '-DCKO_PLL0',
    '-DRETARGET', '-DUSE_LIBC',
    "-I$includeSdk",
    "-I$retargetDir",
    "-I$(Join-Path $Here 'src')",
    '-nostartfiles',
    '-Wl,--gc-sections',
    '-specs=nano.specs',
    '-L', $ldDir,
    '-T', $ldScript
)

$sources = @(
    (Join-Path $Here 'src\main.c'),
    (Join-Path $SdkDir 'platform\Device\K1921VG015\source\startup_k1921vg015.S'),
    (Join-Path $SdkDir 'platform\Device\K1921VG015\source\system_k1921vg015.c'),
    (Join-Path $SdkDir 'platform\Device\K1921VG015\source\sys_init.c'),
    (Join-Path $SdkDir 'platform\Device\K1921VG015\source\plic.c'),
    (Join-Path $SdkDir 'platform\Device\K1921VG015\source\mtimer.c'),
    (Join-Path $SdkDir 'platform\Device\K1921VG015\source\riscv-irq.c'),
    (Join-Path $SdkDir 'platform\retarget\Template\K1921VG015\retarget.c')
)

$elf = Join-Path $OutDir 'course_project.elf'
try {
    & $Gcc @flags @sources -lm -o $elf
    if ($LASTEXITCODE -ne 0) { throw "Build failed with exit code $LASTEXITCODE" }
    if (Test-Path -LiteralPath $sizeExe) { & $sizeExe $elf } else { Write-Host "Built: $elf" }
} finally {
    $env:TMP = $oldTmp
    $env:TEMP = $oldTemp
}
