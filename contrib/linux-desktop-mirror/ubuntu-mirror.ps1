param(
    [Parameter(Mandatory=$true)][string]$Serial,
    [ValidateSet('auto','mpp','v4l2','omx','x264')][string]$Encoder = 'auto',
    [string]$LogDirectory = $env:TEMP
)

# Low-latency Ubuntu/Linux desktop mirror using the same architecture as scrcpy:
# hardware H.264 encode on the board, native full-screen decode/paint on Windows,
# and a separate low-latency input return path. The board-side encoder is started
# only for this viewer session and is terminated when the viewer/input link closes.
$ErrorActionPreference = 'Stop'

$adb = Join-Path $PSScriptRoot 'adb.exe'
if (-not (Test-Path -LiteralPath $adb)) { $adb = 'adb.exe' }
$clientScript = Join-Path $PSScriptRoot 'ubuntu-stream-client.py'
$agentScript = Join-Path $PSScriptRoot 'ubuntu-stream-agent.py'
foreach ($required in $clientScript, $agentScript) {
    if (-not (Test-Path -LiteralPath $required)) {
        Write-Error ("Ubuntu stream file missing: " + $required)
        exit 1
    }
}

# The Windows client uses the Python + PyAV + PySide6 already available on this host.
# Resolve real interpreters, not just the WindowsApps execution alias (which does
# not behave like python.exe when the helper is launched by a background GUI).
$python = $null
$pythonCandidates = New-Object System.Collections.ArrayList
foreach ($pattern in @(
    (Join-Path $env:LOCALAPPDATA 'Python\pythoncore-*\python.exe'),
    (Join-Path $env:LOCALAPPDATA 'Programs\Python\Python*\python.exe'),
    (Join-Path $env:ProgramFiles 'Python*\python.exe')
)) {
    Get-ChildItem -Path $pattern -ErrorAction SilentlyContinue | Sort-Object LastWriteTime -Descending | ForEach-Object { [void]$pythonCandidates.Add($_.FullName) }
}
Get-Command python.exe -All -ErrorAction SilentlyContinue | ForEach-Object { [void]$pythonCandidates.Add($_.Source) }
foreach ($candidate in ($pythonCandidates | Select-Object -Unique)) {
    if (-not (Test-Path -LiteralPath $candidate)) { continue }
    & $candidate -c 'import av, numpy, PySide6' 2>$null
    if ($LASTEXITCODE -eq 0) { $python = $candidate; break }
}
if (-not $python) {
    Write-Error 'Python 3 with packages av, numpy and PySide6 was not found. These are required by the hardware stream client.'
    exit 1
}

function Invoke-Adb {
    param([string[]]$AdbArgs, [switch]$AllowFailure)
    $lines = & $adb -s $Serial @AdbArgs 2>&1
    $code = $LASTEXITCODE
    $textLines = @($lines | ForEach-Object { "$_" })
    $text = ($textLines -join "`n").Trim()
    if ($code -ne 0 -and -not $AllowFailure) {
        throw ("adb " + ($AdbArgs -join ' ') + " failed (exit $code): $text")
    }
    return [pscustomobject]@{ Text = $text; Lines = $textLines; Code = $code }
}

$forwardPorts = New-Object System.Collections.ArrayList
$agentProc = $null
$exitCode = 1
$agentPidFile = '/tmp/scrcpy-ubuntu-stream-agent.pid'
$remoteAgent = '/tmp/scrcpy-ubuntu-stream-agent.py'
$guiUser = $null
$guiUid = $null
$guiHome = $null
$guiAuth = $null
$Gui = $null
$savedGovernors = @{}

function Get-FreeTcpPort {
    $listener = New-Object System.Net.Sockets.TcpListener([System.Net.IPAddress]::Loopback, 0)
    $listener.Start()
    $port = $listener.LocalEndpoint.Port
    $listener.Stop()
    return $port
}

function Get-ConnectedOutput {
    param([string]$ScreenText)
    foreach ($line in ($ScreenText -split "`n")) {
        if ($line.Trim() -match '^(\S+)\s+connected(\s|$)') { return $Matches[1] }
    }
    return $null
}

try {
    $state = Invoke-Adb -AdbArgs @('get-state') -AllowFailure
    if ($state.Code -ne 0 -or $state.Text -ne 'device') {
        throw "Linux desktop device $Serial is no longer online."
    }
    $os = Invoke-Adb -AdbArgs @('shell', 'cat', '/etc/os-release') -AllowFailure
    if ($os.Code -ne 0 -or $os.Text -notmatch '(?m)^ID=(ubuntu|debian|raspbian|armbian)') {
        throw "Device $Serial is not a supported ADB-connected Ubuntu/Debian/Raspberry Pi Linux desktop."
    }

    # Discover the desktop session generically: prefer the known Firefly user,
    # otherwise the first regular desktop user (uid 1000).
    $userCheck = Invoke-Adb -AdbArgs @('shell', 'id', '-u', 'firefly') -AllowFailure
    if ($userCheck.Code -eq 0 -and $userCheck.Text.Trim() -match '^\d+$') {
        $guiUser = 'firefly'
        $guiUid = $userCheck.Text.Trim()
        $row = Invoke-Adb -AdbArgs @('shell', 'getent', 'passwd', $guiUid)
        $fields = $row.Text.Trim() -split ':'
        $guiHome = $fields[5]
    } else {
        $row = Invoke-Adb -AdbArgs @('shell', 'getent', 'passwd', '1000')
        $fields = $row.Text.Trim() -split ':'
        if ($fields.Count -lt 7) { throw 'No regular desktop user found (uid 1000).' }
        $guiUser = $fields[0]
        $guiUid = $fields[2]
        $guiHome = $fields[5]
    }
    if (-not $guiHome) { $guiHome = "/home/$guiUser" }
    $runtimeDir = "/run/user/$guiUid"
    $authCandidates = @(
        "$runtimeDir/gdm/Xauthority",
        "$guiHome/.Xauthority",
        "$runtimeDir/lightdm/Xauthority"
    )
    foreach ($candidateAuth in $authCandidates) {
        $hasAuth = Invoke-Adb -AdbArgs @('shell', 'test', '-r', $candidateAuth) -AllowFailure
        if ($hasAuth.Code -eq 0) { $guiAuth = $candidateAuth; break }
    }
    if (-not $guiAuth) { throw "No readable X11 authority file found for $guiUser." }
    $Gui = @(
        'shell', 'runuser', '-u', $guiUser, '--', 'env',
        "HOME=$guiHome",
        'DISPLAY=:0',
        "XAUTHORITY=$guiAuth",
        "XDG_RUNTIME_DIR=$runtimeDir",
        "DBUS_SESSION_BUS_ADDRESS=unix:path=$runtimeDir/bus"
    )

    Write-Host "Linux desktop mirror: session user=$guiUser display=:0; preparing real 1440x900 display output..."
    $screen = Invoke-Adb -AdbArgs ($Gui + @('xrandr', '--query'))
    $targetOutput = Get-ConnectedOutput $screen.Text
    if (-not $targetOutput) {
        # The Firefly board can be headless. Force its actual HDMI connector online
        # in DRM (real KMS output, not xrandr --fb), then let Xorg probe it.
        $forcePath = '/sys/kernel/debug/dri/0/HDMI-A-1/force'
        $hasForce = Invoke-Adb -AdbArgs @('shell', 'test', '-e', $forcePath) -AllowFailure
        if ($hasForce.Code -ne 0) { throw 'No active X11 output, and this board has no supported runtime HDMI force control.' }
        $uid = Invoke-Adb -AdbArgs @('shell', 'id', '-u') -AllowFailure
        if ($uid.Code -ne 0 -or $uid.Text.Trim() -ne '0') { throw 'Headless Firefly needs adb root to enable its internal HDMI output.' }
        [void](Invoke-Adb -AdbArgs @('shell', "echo on > $forcePath"))
        Start-Sleep -Milliseconds 350
        $targetOutput = 'HDMI-1'
        for ($i = 0; $i -lt 15; $i++) {
            [void](Invoke-Adb -AdbArgs ($Gui + @('xrandr', '--output', $targetOutput, '--auto')) -AllowFailure)
            Start-Sleep -Milliseconds 350
            $screen = Invoke-Adb -AdbArgs ($Gui + @('xrandr', '--query'))
            $detected = Get-ConnectedOutput $screen.Text
            if ($detected) { $targetOutput = $detected; break }
        }
        if (-not (Get-ConnectedOutput $screen.Text)) { throw 'Could not enable a real HDMI/X11 output; hardware capture would be unusable.' }
    }

    $targetMode = 'scrcpy-1440x900'
    $currentIsTarget = $screen.Text -match 'Screen 0:[^\n]*current 1440 x 900'
    if (-not $currentIsTarget) {
        if ($screen.Text -notmatch '(?m)^\s*scrcpy-1440x900\s') {
            $new = Invoke-Adb -AdbArgs ($Gui + @('xrandr', '--newmode', $targetMode, '106.50',
                '1440', '1528', '1672', '1904', '900', '903', '909', '934', '-hsync', '+vsync')) -AllowFailure
            if ($new.Code -ne 0) { throw "Could not define the 1440x900 hardware mode: $($new.Text)" }
            $add = Invoke-Adb -AdbArgs ($Gui + @('xrandr', '--addmode', $targetOutput, $targetMode)) -AllowFailure
            if ($add.Code -ne 0) { throw "Could not add the 1440x900 mode to ${targetOutput}: $($add.Text)" }
        }
        $setMode = Invoke-Adb -AdbArgs ($Gui + @('xrandr', '--output', $targetOutput, '--mode', $targetMode)) -AllowFailure
        if ($setMode.Code -ne 0) { throw "Could not switch ${targetOutput} to 1440x900: $($setMode.Text)" }
        Start-Sleep -Milliseconds 800
        $screen = Invoke-Adb -AdbArgs ($Gui + @('xrandr', '--query'))
        if ($screen.Text -notmatch 'Screen 0:[^\n]*current 1440 x 900') { throw 'The Linux board did not switch to its 1440x900 display mode.' }
    }

    if (-not (Test-Path -LiteralPath $LogDirectory)) { New-Item -ItemType Directory -Force -Path $LogDirectory | Out-Null }
    $agentOut = Join-Path $LogDirectory "scrcpy-ubuntu-stream-$Serial.out.log"
    $agentErr = Join-Path $LogDirectory "scrcpy-ubuntu-stream-$Serial.err.log"
    foreach ($f in $agentOut, $agentErr) { if (Test-Path -LiteralPath $f) { Remove-Item -LiteralPath $f -Force } }

    # If a previous Windows-side crash left a supervisor or encoder behind, reap
    # only the PIDs recorded by our own agent. Normal exit removes this file.
    $stale = Invoke-Adb -AdbArgs @('shell', 'cat', $agentPidFile) -AllowFailure
    if ($stale.Code -eq 0 -and $stale.Text -match '^(\d+)\s+(\d+)') {
        foreach ($stalePid in $Matches[1], $Matches[2]) {
            & $adb -s $Serial shell kill -TERM $stalePid 2>$null | Out-Null
        }
        Start-Sleep -Milliseconds 500
    }
    [void](Invoke-Adb -AdbArgs @('shell', 'rm', '-f', $agentPidFile))
    # adb push reports progress on stderr. Windows PowerShell 5 treats that as
    # a terminating native error when $ErrorActionPreference is Stop, so relax it
    # only around this known-successful progress output and check the exit code.
    $pushPreference = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    $pushOutput = & $adb -s $Serial push $agentScript $remoteAgent 2>&1
    $pushCode = $LASTEXITCODE
    $ErrorActionPreference = $pushPreference
    if ($pushCode -ne 0) { throw ("Could not push the board stream agent: " + (($pushOutput | Out-String).Trim())) }

    $videoPort = Get-FreeTcpPort
    $inputPort = Get-FreeTcpPort
    [void](Invoke-Adb -AdbArgs @('forward', "tcp:$videoPort", 'tcp:5000'))
    [void]$forwardPorts.Add($videoPort)
    [void](Invoke-Adb -AdbArgs @('forward', "tcp:$inputPort", 'tcp:5001'))
    [void]$forwardPorts.Add($inputPort)

    $remoteArgs = @('-s', $Serial) + @($Gui + @('python3', '-u', $remoteAgent,
        '--video-port', '5000', '--input-port', '5001',
        '--width', '1440', '--height', '900', '--fps', '60',
        '--bitrate', '8000000', '--encoder', $Encoder, '--idle-timeout', '20'))
    $agentProc = Start-Process -FilePath $adb -ArgumentList $remoteArgs -RedirectStandardOutput $agentOut -RedirectStandardError $agentErr -PassThru -WindowStyle Hidden
    $ready = $false
    $deadline = (Get-Date).AddSeconds(18)
    $agentText = ''
    while ((Get-Date) -lt $deadline) {
        Start-Sleep -Milliseconds 250
        if (Test-Path -LiteralPath $agentOut) {
            # The adb process is still writing this redirected stdout file; read
            # with shared access (Get-Content does) instead of File.ReadAllText.
            try { $agentText = (Get-Content -LiteralPath $agentOut -Raw -ErrorAction Stop) } catch { $agentText = '' }
            if ($agentText -match '(?m)^READY\s*$') { $ready = $true; break }
        }
        if ($agentProc.HasExited) { break }
    }
    if (-not $ready) {
        $detail = ''
        if (Test-Path -LiteralPath $agentErr) { $detail = (Get-Content -LiteralPath $agentErr -ErrorAction SilentlyContinue | Select-Object -Last 12) -join ' | ' }
        throw "Board hardware H.264 encoder did not become ready. $detail Logs: $agentOut ; $agentErr"
    }
    $selectedLine = (($agentText -split "`n") | Where-Object { $_ -match '^ENCODER_SELECTED=' } | Select-Object -First 1)
    # ximagesrc and NV12 conversion still need CPU frequency even though H.264
    # encoding itself is on the VPU. Request performance only for big-core
    # policies during this active viewer; restore exact prior values in finally.
    foreach ($core in 4, 6) {
        $govPath = "/sys/devices/system/cpu/cpu$core/cpufreq/scaling_governor"
        $oldGov = Invoke-Adb -AdbArgs @('shell', 'cat', $govPath) -AllowFailure
        if ($oldGov.Code -eq 0 -and $oldGov.Text) {
            $savedGovernors[$core] = $oldGov.Text.Trim()
            if ($oldGov.Text.Trim() -ne 'performance') {
                [void](Invoke-Adb -AdbArgs @('shell', "echo performance > $govPath"))
            }
        }
    }
    Write-Host "Linux hardware stream ready: $selectedLine . Launching 60fps decode and input window..."

    $statsFile = Join-Path $LogDirectory "scrcpy-ubuntu-stream-$Serial.stats.json"
    if (Test-Path -LiteralPath $statsFile) { Remove-Item -LiteralPath $statsFile -Force }
    $clientArgs = @($clientScript, '--video-port', "$videoPort", '--input-port', "$inputPort", '--stats-file', $statsFile)
    $viewerProc = Start-Process -FilePath $python -ArgumentList $clientArgs -PassThru
    $viewerProc.WaitForExit()
    $exitCode = $viewerProc.ExitCode
    if ($null -eq $exitCode) { $exitCode = 0 }
    if (Test-Path -LiteralPath $statsFile) {
        Write-Host ("Decode/render session: " + (Get-Content -LiteralPath $statsFile -Raw))
    }
}
catch {
    Write-Error ("Linux hardware mirror failed: " + $_.Exception.Message)
    $exitCode = 1
}
finally {
    # The Python client closes its input link, which makes the board agent stop
    # its own encoder subprocess. Wait briefly, then force-reap only our recorded
    # PIDs as a fallback for crashes or a hung client.
    if ($agentProc -ne $null) {
        Start-Sleep -Milliseconds 500
        $left = Invoke-Adb -AdbArgs @('shell', 'cat', $agentPidFile) -AllowFailure
        if ($left.Code -eq 0 -and $left.Text -match '^(\d+)\s+(\d+)') {
            foreach ($leftPid in $Matches[1], $Matches[2]) {
                & $adb -s $Serial shell kill -TERM $leftPid 2>$null | Out-Null
            }
        }
        & $adb -s $Serial shell rm -f $agentPidFile 2>$null | Out-Null
        if (-not $agentProc.HasExited) { Stop-Process -Id $agentProc.Id -Force -ErrorAction SilentlyContinue }
    }
    foreach ($forwardPort in $forwardPorts) {
        & $adb -s $Serial forward --remove "tcp:$forwardPort" 2>$null | Out-Null
    }
    foreach ($core in $savedGovernors.Keys) {
        $govPath = "/sys/devices/system/cpu/cpu$core/cpufreq/scaling_governor"
        & $adb -s $Serial shell "echo $($savedGovernors[$core]) > $govPath" 2>$null | Out-Null
    }
}
exit $exitCode
