[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$BuildDirectory,
    [ValidateNotNullOrEmpty()][string]$TestName
)

# Preserve native exit status even when the caller enables native error handling.
$PSNativeCommandUseErrorActionPreference = $false

Write-Host "Working directory: $((Get-Location).Path)"
foreach ($name in @('TEMP', 'TMP')) {
    $value = [Environment]::GetEnvironmentVariable($name)
    if (-not $value) { $value = '<unset>' }
    Write-Host "${name}: $value"
}

$cache = Join-Path $BuildDirectory 'CMakeCache.txt'
if (Test-Path -LiteralPath $cache -PathType Leaf) {
    try {
        $entry = Select-String -LiteralPath $cache -Pattern '^POWERSHELL_EXECUTABLE:[^=]+=(.*)$' -ErrorAction Stop |
            Select-Object -First 1
        if ($entry) {
            $shell = $entry.Matches[0].Groups[1].Value
            Write-Host "CTest PowerShell: $shell"
            if ($shell -and (Test-Path -LiteralPath $shell -PathType Leaf)) {
                & $shell -NoProfile -NonInteractive -Command 'Write-Output ("PowerShell version: " + $PSVersionTable.PSVersion); Write-Output ("Get-FileHash available: " + [bool](Get-Command Get-FileHash -ErrorAction SilentlyContinue))'
                if ($LASTEXITCODE -ne 0) { Write-Warning "PowerShell diagnostic exited with $LASTEXITCODE." }
            } else { Write-Warning 'Configured PowerShell executable is unavailable.' }
        } else { Write-Warning 'POWERSHELL_EXECUTABLE is absent from CMakeCache.txt.' }
    } catch { Write-Warning "PowerShell diagnostic failed. $($_.Exception.Message)" }
} else { Write-Warning "CMake cache not found at $cache." }

$ctest = Get-Command ctest -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
if (-not $ctest) {
    Write-Error 'ctest is unavailable on PATH.'
    exit 127
}
$ctestArgs = @('--test-dir', $BuildDirectory, '--output-on-failure')
if ($PSBoundParameters.ContainsKey('TestName')) {
    $ctestArgs += @('-R', ('^' + [regex]::Escape($TestName) + '$'), '--no-tests=error')
}
& $ctest.Source @ctestArgs
exit $LASTEXITCODE
