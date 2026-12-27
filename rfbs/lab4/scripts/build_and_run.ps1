#requires -Version 5.1
<#
  Lab 4 (RFBS), variant 9 - median filter (window 3), sine, 100 samples.

  Full rebuild:
    1) compile gen_sine.c and filter.c with host-GCC from tools\w64devkit;
    2) run the generator and the median filter (real execution);
    3) check filter.exe modes: -o file, stdout and stdin produce equal CSVs;
    4) build data/sine.csv, sine_filtered.xlsx, plot.png, data/verification.json.

  Usage:
    powershell -ExecutionPolicy Bypass -File .\scripts\build_and_run.ps1
  Optional:
    set LAB4_PYTHON to the python.exe that has numpy, Pillow, openpyxl.
  Console text is ASCII only (safe for Windows PowerShell 5.1 and pwsh 7).
#>
$ErrorActionPreference = 'Stop'

$Lab = Split-Path -Parent $PSScriptRoot
$Root = Split-Path -Parent $Lab
$Gcc = if ($env:LAB4_GCC) {
    $env:LAB4_GCC
} else {
    $cmd = Get-Command gcc -ErrorAction SilentlyContinue
    if ($cmd) { $cmd.Source } else { '' }
}
$Py = if ($env:LAB4_PYTHON) {
    $env:LAB4_PYTHON
} else {
    $cmd = Get-Command python -ErrorAction SilentlyContinue
    if ($cmd) { $cmd.Source } else { '' }
}
$logPath = Join-Path $Lab 'build.log'
$transcriptStarted = $false

if (-not $Gcc -or -not (Test-Path -LiteralPath $Gcc)) {
    throw "GCC not found. Add gcc to PATH or set LAB4_GCC to gcc.exe."
}
if (-not $Py -or -not (Test-Path -LiteralPath $Py)) {
    throw "Python not found. Add python to PATH or set LAB4_PYTHON to python.exe."
}

try {
    try {
        Start-Transcript -Path $logPath -Force -ErrorAction Stop | Out-Null
        $transcriptStarted = $true
    } catch {
        Write-Warning "build.log transcript was not started: $($_.Exception.Message)"
    }

    $oldTmp = $env:TMP
    $oldTemp = $env:TEMP
    $Tmp = Join-Path $Lab '.tmp'
    New-Item -ItemType Directory -Force -Path $Tmp | Out-Null
    # The host-GCC needs a writable TMP/TEMP; keep it inside lab4.
    $env:TMP = $Tmp
    $env:TEMP = $Tmp

    Push-Location $Lab
    try {
        Write-Host '[1/5] Compile C programs with w64devkit host-GCC'
        & $Gcc -O2 -Wall -Wextra -Wpedantic -std=c11 -o gen_sine.exe gen_sine.c -lm
        if ($LASTEXITCODE -ne 0) { throw 'gen_sine.c compilation failed' }
        & $Gcc -O2 -Wall -Wextra -Wpedantic -std=c11 -o filter.exe filter.c -lm
        if ($LASTEXITCODE -ne 0) { throw 'filter.c compilation failed' }

        Write-Host '[2/5] Generate ideal/corrupted sine (N=100, A=100, offset=100, noise=+-10)'
        & .\gen_sine.exe | Set-Content -Path 'data\input.csv' -Encoding ascii
        if ($LASTEXITCODE -ne 0) { throw 'gen_sine.exe failed' }

        Write-Host '[3/5] Run median filter (window 3, edges replicated)'
        & .\filter.exe 'data\input.csv' -o 'data\filtered.csv'
        if ($LASTEXITCODE -ne 0) { throw 'filter.exe failed' }

        # Self-test: stdout mode and stdin mode must match the -o file output.
        $stdoutLines = @(& .\filter.exe 'data\input.csv')
        if ($LASTEXITCODE -ne 0) { throw 'filter.exe stdout mode failed' }
        $stdinLines = @(Get-Content 'data\input.csv' | & .\filter.exe -)
        if ($LASTEXITCODE -ne 0) { throw 'filter.exe stdin mode failed' }
        $fileLines = @(Get-Content 'data\filtered.csv')
        if (Compare-Object -ReferenceObject $fileLines -DifferenceObject $stdoutLines) {
            throw 'filter stdout differs from -o file'
        }
        if (Compare-Object -ReferenceObject $fileLines -DifferenceObject $stdinLines) {
            throw 'filter stdin differs from -o file'
        }
        Write-Host '[ok] filter modes (-o file, stdout, stdin) produce identical results'

        Write-Host '[4/5] Build data/sine.csv, sine_filtered.xlsx, plot.png, data/verification.json'
        & $Py (Join-Path $PSScriptRoot 'make_artifacts.py')
        if ($LASTEXITCODE -ne 0) { throw 'make_artifacts.py failed' }

        # Key numbers are taken from the machine-readable verification report.
        $v = Get-Content -Raw -Encoding UTF8 'data\verification.json' | ConvertFrom-Json
        $m = $v.metrics
        Write-Host ('[ok] C vs numpy median: max |diff| = {0}' -f $m.reference_median_max_abs_diff)
        Write-Host ('[ok] max |corrupted-ideal| = {0:F6}; max |filtered-ideal| = {1:F6} at i = {2}' -f `
            $m.max_abs_error_corrupted, $m.max_abs_error_filtered, ($m.max_abs_error_filtered_indices -join ','))
        Write-Host ('[ok] mean abs error: {0:F6} -> {1:F6}; RMSE: {2:F6} -> {3:F6}' -f `
            $m.mean_abs_error_corrupted, $m.mean_abs_error_filtered, $m.rmse_corrupted, $m.rmse_filtered)
        Write-Host ('[ok] odd error reduced: {0}/50; unchanged: {1}; filtered==ideal: {2}; filtered==corrupted: {3}' -f `
            $m.odd_error_reduced_count, ($m.odd_error_unchanged_indices -join ','), `
            $m.filtered_equals_ideal_count, $m.filtered_equals_corrupted_count)

        Write-Host "[5/5] Done. Artifacts are in $Lab"
    } finally {
        Pop-Location
        $env:TMP = $oldTmp
        $env:TEMP = $oldTemp
        Remove-Item -Recurse -Force -LiteralPath $Tmp -ErrorAction SilentlyContinue
    }
} finally {
    if ($transcriptStarted) {
        try { Stop-Transcript | Out-Null } catch { }
    }
}
