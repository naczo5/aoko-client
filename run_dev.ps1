<#
.SYNOPSIS
    Runs the latest Aoko build directly from the repo without staging dist/.
.DESCRIPTION
    Incrementally builds both native bridge DLLs (unless -NoBridges is passed),
    starts the Vite dev server on http://localhost:5173 (or reuses an existing
    one), and runs `cargo run -p aoko-tauri`. Pass -Embedded to bundle ui/dist
    into the executable via --features custom-protocol without a dev server.
#>
[CmdletBinding()]
param(
    [switch]$NoBridges,
    [switch]$Embedded,
    [switch]$Release
)

$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path -Parent $MyInvocation.MyCommand.Path
Set-Location $repoRoot

function Test-ViteListening {
    try {
        $client = [System.Net.Sockets.TcpClient]::new()
        $async = $client.BeginConnect('127.0.0.1', 5173, $null, $null)
        $connected = $async.AsyncWaitHandle.WaitOne(250)
        if ($connected) {
            $client.EndConnect($async)
            $client.Close()
            return $true
        }
        $client.Close()
    } catch {
    }
    return $false
}

if (-not $NoBridges) {
    Write-Host '[run_dev] Building native bridges (incremental)...'
    & node scripts/build-release.mjs --bridges-only
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}

$cargoArgs = @('run', '-p', 'aoko-tauri')
if ($Release) { $cargoArgs += '--release' }

if ($Embedded) {
    Write-Host '[run_dev] Building UI for embedded custom-protocol host...'
    & npm --prefix ui run build
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    $cargoArgs += @('--features', 'custom-protocol')
    Write-Host "[run_dev] Launching: cargo $($cargoArgs -join ' ')"
    & cargo @cargoArgs
    exit $LASTEXITCODE
}

$viteProc = $null
try {
    if (-not (Test-ViteListening)) {
        Write-Host '[run_dev] Starting UI dev server on http://localhost:5173...'
        $viteProc = Start-Process -FilePath 'cmd.exe' `
            -ArgumentList '/c', 'npm', '--prefix', 'ui', 'run', 'dev' `
            -WorkingDirectory $repoRoot `
            -NoNewWindow `
            -PassThru

        $deadline = [DateTime]::UtcNow.AddSeconds(20)
        while (-not (Test-ViteListening)) {
            if ($viteProc.HasExited) {
                throw "UI dev server exited early with code $($viteProc.ExitCode)."
            }
            if ([DateTime]::UtcNow -ge $deadline) {
                throw 'Timed out waiting for Vite dev server on http://localhost:5173.'
            }
            Start-Sleep -Milliseconds 200
        }
    } else {
        Write-Host '[run_dev] Reusing existing dev server on http://localhost:5173.'
    }

    Write-Host "[run_dev] Launching: cargo $($cargoArgs -join ' ')"
    & cargo @cargoArgs
    exit $LASTEXITCODE
} finally {
    if ($viteProc -and -not $viteProc.HasExited) {
        Write-Host '[run_dev] Stopping UI dev server...'
        & taskkill /PID $viteProc.Id /T /F *> $null
    }
}
