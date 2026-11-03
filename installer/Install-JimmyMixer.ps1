# Jimmy Mixer installer (per-user, no admin).
#  1. Checks every file against SHA256SUMS.txt from the build, refuses to continue on any mismatch
#  2. Copies the app to %LOCALAPPDATA%\Programs\JimmyMixer
#  3. Adds Start menu + desktop shortcuts and starts it with Windows (in the tray)
#  4. Offers to install VB-CABLE (VB-Audio's free virtual cable) for the Stream output, if it isn't there yet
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
    # Closing the window only hides it to the tray, so stop the process and wait until Windows releases the file.
    $procs = Get-Process JimmyMixer -ErrorAction SilentlyContinue | Where-Object { $_.Path -and $_.Path -like "$dest*" }
    foreach ($p in $procs) {
        try { Stop-Process -Id $p.Id -Force -ErrorAction Stop } catch { }
        try { $p.WaitForExit(5000) | Out-Null } catch { }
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

Step 1 'Checking the files are exactly what the build produced'
$sums = Join-Path $here 'SHA256SUMS.txt'
if (-not (Test-Path $sums)) { throw 'SHA256SUMS.txt is missing. Download the whole build folder again.' }
$files = @('JimmyMixer.exe', 'jmctl.exe')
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
Copy-Item $MyInvocation.MyCommand.Path (Join-Path $dest 'Install-JimmyMixer.ps1') -Force   # kept for -Uninstall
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

Step 4 'Stream cable (VB-CABLE)'
$haveCable = @(Get-PnpDevice -Class MEDIA -ErrorAction SilentlyContinue | Where-Object { $_.FriendlyName -like '*VB-Audio Virtual Cable*' }).Count -gt 0
if ($haveCable) {
    Write-Host '    VB-CABLE is already installed.'
} elseif (-not $cableOk) {
    Write-Host '    VB-CABLE isn''t included (or failed its check), skipping. The Stream output can use any virtual device.' -ForegroundColor Yellow
} else {
    Write-Host '    Jimmy Mixer sends its Stream mix to OBS, Discord or Zoom through VB-CABLE,'
    Write-Host '    a free virtual cable by VB-Audio (donationware, https://vb-cable.com).'
    $answer = Read-Host '    Install VB-CABLE now? It needs one admin approval and a restart afterwards. [Y/n]'
    if ($answer -eq '' -or $answer -match '^[Yy]') {
        $setup = Get-ChildItem $cableDir -Recurse -Filter 'VBCABLE_Setup_x64.exe' | Select-Object -First 1
        $sig = Get-AuthenticodeSignature $setup.FullName
        if ($sig.Status -ne 'Valid' -or $sig.SignerCertificate.Subject -notmatch 'Burel|VB-Audio') {
            Write-Host '    VB-CABLE setup isn''t validly signed by VB-Audio, so it was not run.' -ForegroundColor Red
        } else {
            Get-ChildItem $cableDir -Recurse -File | Unblock-File
            Write-Host '    Windows will ask for admin approval, then whether to trust VB-Audio''s driver: click Install.'
            try {
                $p = Start-Process -FilePath $setup.FullName -ArgumentList '-i', '-h' -WorkingDirectory $setup.DirectoryName -Verb RunAs -Wait -PassThru
                Write-Host '    VB-CABLE installed. Restart your PC when convenient, then pick CABLE Input as the Stream output.' -ForegroundColor Green
                Write-Host '    If VB-CABLE helps you, consider supporting VB-Audio: https://shop.vb-audio.com'
            } catch {
                Write-Host '    VB-CABLE wasn''t installed (approval declined). You can run INSTALL again any time.' -ForegroundColor Yellow
            }
        }
    } else {
        Write-Host '    Skipped. Run INSTALL again any time to add it.'
    }
}

Step 5 'Starting Jimmy Mixer'
Start-Process $exe -WorkingDirectory $dest
Write-Host ''
Write-Host 'Done. The setup guide opens in the mixer window.' -ForegroundColor Green
Write-Host "Stream Deck / Companion helper: $(Join-Path $dest 'jmctl.exe')"
