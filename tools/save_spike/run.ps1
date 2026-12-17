# Run from a Release build with the engine and command line tools enabled.
[CmdletBinding()]
param(
    [string] $Build = 'out\win-msvc-save-spike',
    [string] $Output = ('out\save-378-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
)

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..\..')).Path
Push-Location -LiteralPath $root
try {
    $codec = (Resolve-Path -LiteralPath (Join-Path $Build 'tools\save_spike\Release\save_spike.exe')).Path
    $renderer = (Resolve-Path -LiteralPath (Join-Path $Build 'apps\spike\Release\patriarch_spike.exe')).Path
    $directory = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Output)
    if (Test-Path -LiteralPath $directory) { throw 'Choose a new output directory for this run.' }

    $computer = Get-CimInstance -ClassName Win32_ComputerSystem
    $cpu = Get-CimInstance -ClassName Win32_Processor | Select-Object -First 1
    $system = Get-CimInstance -ClassName Win32_OperatingSystem
    $environment = [ordered]@{
        os = $system.Caption
        version = $system.Version
        cpu = $cpu.Name
        physical_cores = $cpu.NumberOfCores
        logical_cores = $cpu.NumberOfLogicalProcessors
        ram_bytes = $computer.TotalPhysicalMemory
    }

    $metrics = & $codec $directory 2>&1
    $metrics | Write-Output
    if ($LASTEXITCODE -ne 0) { throw 'The save size and load stage failed.' }
    $metrics | Set-Content -LiteralPath (Join-Path $directory 'save.txt') -Encoding utf8
    $environment | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $directory 'host.json') -Encoding utf8
    $inputFile = Join-Path $directory 'level-3.psv'
    $outputFile = Join-Path $directory 'background.psv'
    $profileDir = Join-Path $directory 'profile'
    New-Item -ItemType Directory -Path $profileDir | Out-Null
    $frames = & $renderer --bench-save $inputFile $outputFile --offscreen 1920x1080 --gen 4096x2048 --provinces 400 --mode 0 --view '0.5,0.5,800,0.3' --quality medium --user-dir $profileDir 2>&1
    $rc = $LASTEXITCODE
    $frames | Set-Content -LiteralPath (Join-Path $directory 'frames.txt') -Encoding utf8
    $frames | Select-String -Pattern 'bench-save:|bench: process memory'
    if ($rc -ne 0 -or !($frames -match 'bench-save: save status done')) {
        $frames | Select-Object -Last 12
        throw 'The rendering and background save stage did not complete.'
    }
    Write-Output "Results in $directory"
}
finally {
    Pop-Location
}
