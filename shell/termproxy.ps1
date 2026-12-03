# Dot-source this file in PowerShell (Windows PowerShell 5.1 or PowerShell 7).
$global:TermProxyProjectRoot = Split-Path -Parent $PSScriptRoot

function global:proxy {
    $PSNativeCommandUseErrorActionPreference = $false
    $tpWindows = [Environment]::OSVersion.Platform -eq [PlatformID]::Win32NT
    $tpName = if ($tpWindows) { 'termproxy.exe' } else { 'termproxy' }
    $tpBin = $env:TERMPROXY_BIN
    if (-not $tpBin) {
        $tpBin = Join-Path (Join-Path $global:TermProxyProjectRoot 'build') $tpName
        if (-not (Test-Path -LiteralPath $tpBin -PathType Leaf)) {
            $tpCommand = Get-Command $tpName -CommandType Application -ErrorAction SilentlyContinue |
                Select-Object -First 1
            $tpBin = $tpCommand.Path
        }
    }
    if (-not $tpBin -or -not (Test-Path -LiteralPath $tpBin -PathType Leaf)) {
        Write-Error 'Build termproxy first or set TERMPROXY_BIN to its executable path.'
        return
    }
    if ($args.Count -gt 0 -and $args[0] -in @('list', 'help', '--help')) {
        & $tpBin @args
        return
    }
    $tpRows = @(& $tpBin env @args)
    if ($LASTEXITCODE -eq 2) {
        return
    }
    if ($LASTEXITCODE -ne 0) {
        return
    }

    $tpNames = @('http_proxy', 'https_proxy', 'all_proxy', 'no_proxy')
    if ($tpRows.Count -ne $tpNames.Count) {
        Write-Error 'Invalid response from termproxy.'
        return
    }
    for ($i = 0; $i -lt $tpNames.Count; $i++) {
        if (-not $tpRows[$i].StartsWith($tpNames[$i] + '=', [StringComparison]::Ordinal)) {
            Write-Error 'Invalid response from termproxy.'
            return
        }
    }
    $tpActive = $false
    for ($i = 0; $i -lt $tpNames.Count; $i++) {
        $tpKey = $tpNames[$i]
        $tpValue = $tpRows[$i].Substring($tpKey.Length + 1)
        # Remove through the Env provider so PowerShell 7.5+ also clears empty values.
        if ($tpValue.Length -eq 0) {
            Remove-Item -LiteralPath "Env:$tpKey" -ErrorAction SilentlyContinue
            if (-not $tpWindows) {
                $tpUpper = $tpKey.ToUpperInvariant()
                Remove-Item -LiteralPath "Env:$tpUpper" -ErrorAction SilentlyContinue
            }
        } else {
            [Environment]::SetEnvironmentVariable($tpKey, $tpValue, 'Process')
            if (-not $tpWindows) {
                [Environment]::SetEnvironmentVariable($tpKey.ToUpperInvariant(), $tpValue, 'Process')
            }
            if ($i -lt 3) {
                $tpActive = $true
            }
        }
    }
    if ($tpActive) {
        Write-Host 'Terminal proxy applied.'
    } else {
        Write-Host 'Terminal proxy disabled.'
    }
}
