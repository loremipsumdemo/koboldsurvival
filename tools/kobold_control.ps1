# Drives a running Kobold Survival through its control channel (src/app_control.cpp, docs/debug-room.md).
#
#   . .\tools\kobold_control.ps1
#   Start-KoboldGame                       # launches the Release build with KOBOLD_CONTROL=1 and waits for "ready"
#   Send-Kobold 'room combat squads'       # each command returns the game's answer
#   Send-Kobold 'speed 8'
#   Send-Kobold 'run 120'                  # waits until the run pauses, then returns the report
#   Send-Kobold 'quit'
#
# Every command waits for its answer (a line "> command", the answer, then "."), up to -TimeoutSeconds.

$script:KoboldExeDir = Join-Path $PSScriptRoot '..\out\build\x64-Release'
$script:KoboldControlDir = $null
$script:KoboldProcess = $null

function Start-KoboldGame {
    param([string]$ExeDir = $script:KoboldExeDir, [int]$TimeoutSeconds = 60)
    $dir = (Resolve-Path $ExeDir).Path
    $script:KoboldControlDir = Join-Path $dir 'control'
    New-Item -ItemType Directory -Force $script:KoboldControlDir | Out-Null
    $out = Join-Path $script:KoboldControlDir 'out.txt'
    if (Test-Path $out) { Remove-Item $out -Force }
    $psi = New-Object Diagnostics.ProcessStartInfo (Join-Path $dir 'koboldsurvival.exe')
    $psi.WorkingDirectory = $dir
    $psi.UseShellExecute = $false
    $psi.EnvironmentVariables['KOBOLD_CONTROL'] = '1'
    $script:KoboldProcess = [Diagnostics.Process]::Start($psi)
    $until = (Get-Date).AddSeconds($TimeoutSeconds)
    while ((Get-Date) -lt $until) {
        if ((Test-Path $out) -and ((Get-Content $out -Raw) -match "ready")) { return "ready (pid $($script:KoboldProcess.Id))" }
        if ($script:KoboldProcess.HasExited) { throw "the game closed before it was ready (exit $($script:KoboldProcess.ExitCode))" }
        Start-Sleep -Milliseconds 200
    }
    throw "the game did not say ready within $TimeoutSeconds s"
}

# The War AI test: every faction's 64 units (or -Units) on the game's own AI (assist off), run -Seconds game seconds at
# x8 (or until decided). It fails if any fighter stood idle 10 s or more while a foe was left (see the idle recorder in
# docs/debug-room.md). Prints the fight report and the idle report; every idle case is in control/idle.txt.
function Test-KoboldWar {
    param([int]$Seconds = 300, [int]$Samples = 6)
    Send-Kobold 'room combat war' -TimeoutSeconds 120 | Out-Null
    Send-Kobold 'assist off' | Out-Null
    Send-Kobold 'speed 8' | Out-Null
    $report = Send-Kobold "run $Seconds" -TimeoutSeconds ([Math]::Max(300, $Seconds))
    $report
    Send-Kobold "idle $Samples"
}

function Send-Kobold {
    param([Parameter(Mandatory)][string]$Command, [int]$TimeoutSeconds = 300)
    if (-not $script:KoboldControlDir) { throw 'Start-KoboldGame first' }
    $in = Join-Path $script:KoboldControlDir 'in.txt'
    $out = Join-Path $script:KoboldControlDir 'out.txt'
    $before = if (Test-Path $out) { (Get-Content $out -Raw).Length } else { 0 }
    [IO.File]::AppendAllText($in, "$Command`n")
    $until = (Get-Date).AddSeconds($TimeoutSeconds)
    while ((Get-Date) -lt $until) {
        $text = Get-Content $out -Raw
        if ($text.Length -gt $before) {
            $fresh = $text.Substring($before)
            $m = [regex]::Match($fresh, "(?ms)^> " + [regex]::Escape($Command) + "\r?\n(.*?)\r?\n\.\r?\n")
            if ($m.Success) { return $m.Groups[1].Value }
        }
        if ($script:KoboldProcess -and $script:KoboldProcess.HasExited) {
            if ($Command -eq 'quit') { return 'closed' }
            throw "the game closed (exit $($script:KoboldProcess.ExitCode))"
        }
        Start-Sleep -Milliseconds 100
    }
    throw "no answer to '$Command' within $TimeoutSeconds s"
}
