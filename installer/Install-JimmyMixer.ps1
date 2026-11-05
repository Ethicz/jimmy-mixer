# Jimmy Mixer installer (per-user, no admin).
#  1. Checks every file against SHA256SUMS.txt from the build, refuses to continue on any mismatch
#  2. Copies the app to %LOCALAPPDATA%\Programs\JimmyMixer
#  3. Adds Start menu + desktop shortcuts and starts it with Windows (in the tray)
#  4. Copies VB-CABLE (VB-Audio's free virtual cable) next to the app; the setup guide installs it if you want it
#  5. Launches it
# Run with -Uninstall to remove it (your settings stay in %LOCALAPPDATA%\JimmyMixer unless you add -Purge).
param([switch]$Uninstall, [switch]$Purge, [switch]$NoAutostart)
$ErrorActionPreference = 'Stop'
$here    = Split-Path -Parent $MyInvocation.MyCommand.Path
$dest    = Join-Path $env:LOCALAPPDATA 'Programs\JimmyMixer'
$data    = Join-Path $env:LOCALAPPDATA 'JimmyMixer'
$runKey  = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
$startLnk = Join-Path ([Environment]::GetFolderPath('Programs')) 'Jimmy Mixer.lnk'
$deskLnk  = Join-Path ([Environment]::GetFolderPath('Desktop')) 'Jimmy Mixer.lnk'

function Step($n, $text) { Write-Host ""; Write-Host "[$n] $text" -ForegroundColor Cyan }
function Stop-Mixer {
    # Stop every running Jimmy Mixer, wherever it was started from. Only one can run at a time, so an old copy
    # left running (say, one opened straight from a Downloads folder) would otherwise just come back to the front
    # when the new one starts. Closing the window only hides it to the tray, so stop the process itself.
    for ($round = 1; $round -le 3; $round++) {
        $procs = @(Get-Process JimmyMixer -ErrorAction SilentlyContinue)
        if (-not $procs.Count) { return }
        foreach ($p in $procs) {
            try { Stop-Process -Id $p.Id -Force -ErrorAction Stop } catch { }
            try { $p.WaitForExit(5000) | Out-Null } catch { }
        }
    }
    if (@(Get-Process JimmyMixer -ErrorAction SilentlyContinue).Count) {
        throw "An older Jimmy Mixer is still running and wouldn't close. Right-click its tray icon > Quit (or end JimmyMixer.exe in Task Manager), then run INSTALL again."
    }
}
function Copy-WithRetry($from, $to) {
    for ($i = 1; $i -le 10; $i++) {
        try { Copy-Item $from $to -Force -ErrorAction Stop; return } catch { Start-Sleep -Milliseconds 500 }
    }
    throw "Couldn't replace $(Split-Path $from -Leaf). Quit Jimmy Mixer from its tray icon, then run INSTALL again."
}

if ($Uninstall) {
    Step 1 'Stopping Jimmy Mixer'; Stop-Mixer
    Step 2 'Removing files and shortcuts'
    Remove-ItemProperty -Path $runKey -Name JimmyMixer -ErrorAction SilentlyContinue
    Remove-Item $startLnk, $deskLnk -ErrorAction SilentlyContinue
    Remove-Item $dest -Recurse -Force -ErrorAction SilentlyContinue
    if ($Purge) { Remove-Item $data -Recurse -Force -ErrorAction SilentlyContinue; Write-Host '    Settings and presets removed too.' }
    Write-Host ''; Write-Host 'Jimmy Mixer is uninstalled.' -ForegroundColor Green
    exit 0
}

$sums = Join-Path $here 'SHA256SUMS.txt'
if (-not (Test-Path $sums)) { throw 'SHA256SUMS.txt is missing. Download the whole build folder again.' }
$label = 'dev build'
$buildFile = Join-Path $here 'BUILD.txt'
if (Test-Path $buildFile) { $label = ((Get-Content $buildFile -Raw) -replace '[^A-Za-z0-9 .-]', '').Trim() }
Write-Host ''
Write-Host "  ==============================================" -ForegroundColor Magenta
Write-Host "    Installing Jimmy Mixer  $label" -ForegroundColor Magenta
Write-Host "  ==============================================" -ForegroundColor Magenta

Step 1 'Checking the files are exactly what the build produced'
$files = @('JimmyMixer.exe')
if (Test-Path $buildFile) { $files += 'BUILD.txt' }
$expected = @{}
foreach ($line in Get-Content $sums) { if ($line -match '^([0-9A-Fa-f]{64})\s+(\S+)$') { $expected[$Matches[2]] = $Matches[1].ToUpper() } }
foreach ($f in $files) {
    $p = Join-Path $here $f
    if (-not (Test-Path $p)) { throw "$f is missing." }
    $actual = (Get-FileHash $p -Algorithm SHA256).Hash.ToUpper()
    if ($expected[$f] -ne $actual) { throw "$f does not match its checksum. Don't run it; download the build again." }
    Write-Host "    $f  OK"
}
# The bundled VB-CABLE files are checked the same way before anything of theirs runs.
$cableOk = $false
$cableDir = Join-Path $here 'VB-CABLE'
if (Test-Path $cableDir) {
    $cableOk = $true
    foreach ($k in @($expected.Keys | Where-Object { $_ -like 'VB-CABLE\*' })) {
        $p = Join-Path $here $k
        if (-not (Test-Path $p) -or (Get-FileHash $p -Algorithm SHA256).Hash.ToUpper() -ne $expected[$k]) { $cableOk = $false; Write-Host "    $k  MISMATCH" -ForegroundColor Yellow }
    }
    if ($cableOk) { Write-Host '    VB-CABLE files  OK' }
}

Step 2 "Copying to $dest"
Stop-Mixer
New-Item -ItemType Directory -Force -Path $dest | Out-Null
foreach ($f in $files) {
    Copy-WithRetry (Join-Path $here $f) $dest
    Unblock-File (Join-Path $dest $f)   # checksum verified above, so clear the "downloaded from the internet" flag
}
# Prove the copy worked: the installed app must be byte-for-byte the one checked above.
foreach ($f in $files) {
    if ((Get-FileHash (Join-Path $dest $f) -Algorithm SHA256).Hash.ToUpper() -ne $expected[$f]) {
        throw "The installed $f isn't the new one. Quit Jimmy Mixer from its tray icon, then run INSTALL again."
    }
}
Write-Host "    Installed files match $label"
Copy-Item $MyInvocation.MyCommand.Path (Join-Path $dest 'Install-JimmyMixer.ps1') -Force   # kept for -Uninstall
# Tools older builds shipped that nothing uses any more (Companion helper, the RODECaster probe).
foreach ($old in @('jmctl.exe', 'DuoProbe.exe')) { Remove-Item (Join-Path $dest $old) -Force -ErrorAction SilentlyContinue }
if (Test-Path (Join-Path $here 'THIRD-PARTY-NOTICES.txt')) { Copy-Item (Join-Path $here 'THIRD-PARTY-NOTICES.txt') $dest -Force }

Step 3 'Adding shortcuts'
$exe = Join-Path $dest 'JimmyMixer.exe'
$shell = New-Object -ComObject WScript.Shell
foreach ($lnk in @($startLnk, $deskLnk)) {
    $s = $shell.CreateShortcut($lnk); $s.TargetPath = $exe; $s.WorkingDirectory = $dest; $s.Description = 'Jimmy Mixer'; $s.Save()
}
if (-not $NoAutostart) {
    Set-ItemProperty -Path $runKey -Name JimmyMixer -Value "`"$exe`" --hidden"
    Write-Host '    Starts with Windows (in the tray). Turn this off in Settings any time.'
}

Step 4 'Including VB-CABLE (installed from the setup guide, only if you want it)'
$cableDest = Join-Path $dest 'VB-CABLE'
if ($cableOk) {
    Remove-Item $cableDest -Recurse -Force -ErrorAction SilentlyContinue
    Copy-Item $cableDir $cableDest -Recurse -Force
    Get-ChildItem $cableDest -Recurse -File | Unblock-File   # checksums verified above
    Write-Host '    Done. Nothing is installed yet: the mixer''s setup guide offers it, and checks VB-Audio''s signature first.'
} elseif (Test-Path $cableDir) {
    Write-Host '    VB-CABLE files failed their check, so they were left out. The Stream output can use any virtual device.' -ForegroundColor Yellow
} else {
    Write-Host '    Not included in this build.'
}

Step 5 'Including the OBS source (added to OBS from Settings > OBS, only if you want it)'
$obsFrom = Join-Path $here 'OBS\jimmy-mixer.dll'
$obsDest = Join-Path $dest 'OBS'
if ((Test-Path $obsFrom) -and $expected['OBS\jimmy-mixer.dll']) {
    $obsHash = (Get-FileHash $obsFrom -Algorithm SHA256).Hash.ToUpper()
    if ($obsHash -eq $expected['OBS\jimmy-mixer.dll']) {
        Remove-Item $obsDest -Recurse -Force -ErrorAction SilentlyContinue
        New-Item -ItemType Directory -Force -Path $obsDest | Out-Null
        Copy-Item $obsFrom $obsDest -Force
        Unblock-File (Join-Path $obsDest 'jimmy-mixer.dll')
        # The mixer checks the file against this before it copies it into OBS.
        Set-Content (Join-Path $obsDest 'jimmy-mixer.sha256') $obsHash -NoNewline
        Write-Host '    Done. Nothing is added to OBS until you ask.'
    } else {
        Write-Host '    The OBS source failed its check, so it was left out.' -ForegroundColor Yellow
    }
} else {
    Write-Host '    Not included in this build.'
}

Step 6 'Starting Jimmy Mixer'
Start-Process $exe -WorkingDirectory $dest
Write-Host ''
Write-Host "  ==============================================" -ForegroundColor Green
Write-Host "    Installed: Jimmy Mixer  $label" -ForegroundColor Green
Write-Host "    The mixer window's title bar says: Jimmy Mixer  -  $label" -ForegroundColor Green
Write-Host "  ==============================================" -ForegroundColor Green
Write-Host ''
Write-Host 'The setup guide opens in the mixer window (Settings > Run setup again any time).'
Write-Host 'Decks: open the Deck page in the mixer (the grid button on the left).'
