param([Parameter(Mandatory)][string]$Engine, [Parameter(Mandatory)][string]$Simulator, [Parameter(Mandatory)][string]$OutputDir)
$ErrorActionPreference = 'Stop'
if ($env:GITHUB_ACTIONS -ne 'true' -or $env:RUNNER_ENVIRONMENT -ne 'github-hosted') {
    throw 'This service fixture requires a disposable GitHub-hosted Windows VM.'
}
if (Get-Service TPFanControl -ErrorAction SilentlyContinue) { throw 'Service name already in use' }
$start = Get-Date
$runtime = New-Item -ItemType Directory -Path (Join-Path $env:RUNNER_TEMP 'tp-service-runtime')
$out = New-Item -ItemType Directory -Force -Path $OutputDir
$app = Join-Path $runtime 'TPFanControl.exe'
Copy-Item $Engine $app
Copy-Item $Simulator (Join-Path $runtime 'TVicPort.dll')
$data = Join-Path $env:ProgramData TPFanControl
$statusFile = Join-Path $data status.txt
$marker = Join-Path $data active-control.lock
$guard = Join-Path $data guard-hold.txt
$case = 'setup'
$lastTs = ''
$tray = $null
$solo = $null
$startedService = $false
"time,case,pid,cpu_seconds,working_set,status" | Set-Content "$out/samples.csv"
"tick,address,requested,observed,sim_cpu_c" | Set-Content "$runtime/register-writes.csv" -Encoding ascii
Get-FileHash $app,$Simulator | Format-List | Out-File "$out/hashes.txt"

function Scenario([int]$Cpu, [int]$Stall=0, [int]$RejectFixed=0, [int]$RejectBios=0, [int]$OtherSensor=0, [int]$Busy=0, [int]$Hang=0, [int]$RejectSecond=0) {
    $path = Join-Path $runtime 'scenario.txt'
    [IO.File]::WriteAllText("$path.next","$Cpu $Stall $RejectFixed $RejectBios $OtherSensor $Busy $Hang $RejectSecond")
    [IO.File]::Move("$path.next",$path,$true)
}
function Start-Mode([int]$Mode, [int]$Cpu, [int]$RequirePackage=0, [string]$ManFanSpeed='3', [switch]$NoStart, [int]$SingleFan=1) {
    Scenario $Cpu
    @("RequireIntelPackage=$RequirePackage","PortBackend=tvicport","SingleFan=$SingleFan","Active=$Mode","Cycle=1","Log2File=1","Log2csv=1",
      "StartMinimized=1","NoWaitMessage=1","ManFanSpeed=$ManFanSpeed","ManModeExit=78","GorillaTarget=50",
      "GorillaFloor=2","CompileTarget=70","Level=0 4 0 0","Level=70 7 0 0",
      "FanLevelRpm=0 1765 2183 2588 2788 2986 3182 3488 4518") |
        Set-Content "$runtime/TPFanControl.ini" -Encoding ascii
    if (Test-Path $statusFile) { $script:lastTs = ((Get-Content $statusFile -Raw) -split ';')[0].Substring(3) }
    if (-not $NoStart) { Start-Service TPFanControl }
}
function Expect([string]$Label,[scriptblock]$Condition,[int]$Timeout=35) {
    $script:case = $Label
    $until = [datetime]::UtcNow.AddSeconds($Timeout)
    do {
        $service = Get-CimInstance Win32_Service -Filter "Name='TPFanControl'"
        if ($service.State -ne 'Running') { throw "$Label service state $($service.State)" }
        $line = Get-Content $statusFile -Raw -ErrorAction SilentlyContinue
        if ($line) {
            $line = $line.Trim()
            $s = ConvertFrom-StringData ($line.Replace(';',"`n"))
            if ($s.ts -ne $script:lastTs) {
                $script:lastTs = $s.ts
                $p = Get-Process -Id $service.ProcessId
                ('{0:o},{1},{2},{3:F2},{4},"{5}"' -f [datetime]::UtcNow,$Label,$p.Id,$p.CPU,$p.WorkingSet64,$line) |
                    Add-Content "$out/samples.csv"
                if (& $Condition $s) {
                    "OK $Label $line" | Tee-Object -FilePath "$out/checks.txt" -Append
                    return
                }
            }
        }
        Start-Sleep -Milliseconds 300
    } while ([datetime]::UtcNow -lt $until)
    throw "Timeout in $Label. Last sample $line"
}
function Expect-Solo([string]$Label,[scriptblock]$Condition,[int]$Timeout=60) {
    $until = [datetime]::UtcNow.AddSeconds($Timeout)
    do {
        if ($solo.HasExited) { throw "$Label engine exited $($solo.ExitCode)" }
        $line = Get-Content $statusFile -Raw -ErrorAction SilentlyContinue
        if ($line) {
            $line = $line.Trim()
            $s = ConvertFrom-StringData ($line.Replace(';',"`n"))
            if ($s.ts -ne $script:lastTs) {
                $script:lastTs = $s.ts
                if (& $Condition $s) { "OK $Label $line" | Tee-Object -FilePath "$out/checks.txt" -Append; return }
            }
        }
        Start-Sleep -Milliseconds 300
    } while ([datetime]::UtcNow -lt $until)
    throw "Timeout in $Label. Last sample $line"
}
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class PowerPost {
    delegate bool EnumProc(IntPtr window, IntPtr data);
    [DllImport("user32.dll")] static extern bool EnumWindows(EnumProc proc, IntPtr data);
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr window, out uint pid);
    [DllImport("user32.dll")] static extern bool PostMessage(IntPtr window, uint message, IntPtr w, IntPtr l);
    public static int Send(uint target, int power) {
        int sent = 0;
        EnumWindows((window, data) => {
            uint pid; GetWindowThreadProcessId(window, out pid);
            if (pid == target && PostMessage(window, 0x218, (IntPtr)power, IntPtr.Zero)) sent++;
            return true;
        }, IntPtr.Zero);
        return sent;
    }
}
'@
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class ModePost {
    delegate bool EnumProc(IntPtr window, IntPtr data);
    [DllImport("user32.dll")] static extern bool EnumWindows(EnumProc proc, IntPtr data);
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr window, out uint pid);
    [DllImport("user32.dll")] static extern IntPtr GetDlgItem(IntPtr window, int id);
    [DllImport("user32.dll")] static extern IntPtr SendMessage(IntPtr window, uint message, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] static extern bool PostMessage(IntPtr window, uint message, IntPtr w, IntPtr l);
    // Mode radios are 8300 (BIOS) to 8304 (Compile): check one, then notify the dialog.
    public static bool Select(uint target, int mode) {
        bool sent = false;
        EnumWindows((window, data) => {
            uint pid; GetWindowThreadProcessId(window, out pid);
            if (pid != target || GetDlgItem(window, 8300) == IntPtr.Zero) return true;
            for (int id = 8300; id <= 8304; id++)
                SendMessage(GetDlgItem(window, id), 0xF1, (IntPtr)(id == 8299 + mode ? 1 : 0), IntPtr.Zero);
            sent = PostMessage(window, 0x111, (IntPtr)(8299 + mode), GetDlgItem(window, 8299 + mode));
            return false;
        }, IntPtr.Zero);
        return sent;
    }
}
'@
function Set-Mode([int]$Mode, [string]$Label) {
    if (-not [ModePost]::Select($solo.Id, $Mode)) { throw "$Label no mode dialog" }
    $fans = @{1=@('0x80'); 2=@('0x04'); 3=@('0x03'); 4=@('0x02'); 5=@('0x04','0x05','0x07')}[$Mode]
    Expect-Solo $Label {param($s) $s.mode -eq "$Mode" -and $s.fault -eq '0' -and $s.fan -in $fans}
}
function Send-Power([int]$Id,[int]$Power) {
    if ([PowerPost]::Send($Id,$Power) -eq 0) { throw "No window to receive power event $Power" }
}
function Stop-Engine {
    Stop-Service TPFanControl
    if (Test-Path $marker) { throw 'Service stopped with active-control marker present' }
}

try {
    New-Service -Name TPFanControl -BinaryPathName ('"{0}" -s' -f $app) -StartupType Manual | Out-Null
    $startedService = $true
    Start-Mode 1 40
    Expect 'BIOS startup' {param($s) $s.mode -eq '1' -and $s.fan -eq '0x80'}
    Scenario 85
    Expect 'hot in BIOS goes to Gorilla' {param($s) $s.mode -eq '4' -and $s.fault -eq '0' -and $s.fan -eq '0x40'}
    Scenario 75
    Expect 'Gorilla kept until cool' {param($s) $s.cpu -eq '75' -and $s.mode -eq '4'}
    Scenario 65
    Expect 'cool again returns to the chosen BIOS' {param($s) $s.mode -eq '1' -and $s.fan -eq '0x80'}
    if (-not (Select-String -LiteralPath "$runtime/TPFanControl.ini" -Pattern '^Active=1' -Quiet)) { throw 'Takeover overwrote the chosen mode' }
    Scenario 79
    Expect 'warm in BIOS stays in BIOS' {param($s) $s.cpu -eq '79' -and $s.mode -eq '1' -and $s.fan -eq '0x80'}
    Scenario 40
    $tray = Start-Process -FilePath $app -WorkingDirectory $runtime -WindowStyle Hidden -PassThru
    Expect 'tray attached while service owns fan' {param($s) !$tray.HasExited -and
        (Select-String -LiteralPath "$runtime/TPFanControl.log" -SimpleMatch -Pattern 'running as a client' -Quiet)}
    Stop-Process -Id $tray.Id
    Stop-Engine

    Start-Mode 2 60
    Expect 'Smart startup' {param($s) $s.mode -eq '2' -and $s.fan -eq '0x04' -and $s.rpm -eq '2788'}
    Scenario 72
    Expect 'Smart rises' {param($s) $s.fan -eq '0x07' -and $s.rpm -eq '3488'}
    Scenario 69
    Expect 'Smart drops below 70' {param($s) $s.fan -eq '0x04' -and $s.rpm -eq '2788'}
    Scenario 70
    Expect 'Smart rises at exactly 70' {param($s) $s.cpu -eq '70' -and $s.fan -eq '0x07'}
    Scenario 69
    Expect 'Smart returns at 69' {param($s) $s.cpu -eq '69' -and $s.fan -eq '0x04'}
    Stop-Engine

    Start-Mode 3 40
    Expect 'Manual startup' {param($s) $s.mode -eq '3' -and $s.fan -eq '0x03' -and $s.rpm -eq '2588'}
    Scenario 82
    Expect 'Manual exits when hot' {param($s) $s.mode -eq '2' -and $s.fan -eq '0x07'}
    Stop-Engine

    Start-Mode 3 40 0 'abc'
    Expect 'invalid Manual text keeps firmware control' {param($s) $s.cpu -eq '40' -and
        $s.sample_ok -eq '1' -and $s.fan -eq '0x80'}
    Stop-Engine

    Start-Mode 4 40
    Expect 'Gorilla floor' {param($s) $s.mode -eq '4' -and $s.fan -eq '0x02' -and $s.rpm -eq '2183'}
    Scenario 45
    Expect 'Gorilla near target' {param($s) $s.fan -eq '0x07' -and $s.rpm -eq '3488'}
    Scenario 50
    Expect 'Gorilla full' {param($s) $s.fan -eq '0x40' -and $s.rpm -eq '4518'}
    Scenario 49
    Expect 'Gorilla holds full' {param($s) $s.cpu -eq '49' -and $s.fan -eq '0x40'}
    Scenario 42
    Expect 'Gorilla steps down' {param($s) $s.fan -eq '0x02' -and $s.rpm -eq '2183'}
    Scenario 0
    Expect 'bad sample runs full speed without a latch' {param($s) $s.mode -eq '4' -and $s.fault -eq '0' -and $s.fan -eq '0x40'}
    Scenario 42
    Expect 'Gorilla resumes after a bad sample' {param($s) $s.fault -eq '0' -and $s.sample_ok -eq '1' -and $s.fan -eq '0x02'} 150
    Scenario 51 0 1 1
    Expect 'readback mismatch and refused BIOS' {param($s) $s.fault -eq '1' -and $s.bios_verified -eq '0' -and $s.owner -eq 'unknown'}
    Scenario 40
    Expect 'writes work again and Gorilla resumes' {param($s) $s.fault -eq '0' -and $s.mode -eq '4' -and $s.fan -ne '0x80'} 90
    Stop-Engine

    [IO.File]::WriteAllText($guard,'CI simulated workload')
    Start-Mode 5 48
    Expect 'guard present at Compile startup' {param($s) $s.mode -eq '5' -and $s.fan -eq '0x40' -and $s.why -eq 'guard'} 60
    Remove-Item -LiteralPath $guard
    Expect 'Compile leaves full after the guard goes' {param($s) $s.mode -eq '5' -and $s.fault -eq '0' -and
        $s.fan -in '0x04','0x05','0x07'} 90
    Scenario 48 0 0 0 85
    Expect 'hot non-CPU sensor takes Compile to full' {param($s) $s.cpu -eq '48' -and $s.fan -eq '0x40'}
    Scenario 48
    Expect 'Compile falls back once the sensor cools' {param($s) $s.fault -eq '0' -and
        $s.fan -in '0x04','0x05','0x07'} 90
    Stop-Engine

    Start-Mode 5 48
    Expect 'Compile startup' {param($s) $s.mode -eq '5' -and $s.fault -eq '0' -and $s.fan -in '0x04','0x05','0x07'}
    $client = Start-Process $app -ArgumentList '--target compile 50' -PassThru -Wait
    if ($client.ExitCode -ne 0) { throw "Target command failed: $($client.ExitCode)" }
    Expect 'live Compile target' {param($s) $s.target_c -eq '50' -and $s.mode -eq '5'}
    $client = Start-Process $app -ArgumentList '--target compile 71' -PassThru -Wait
    if ($client.ExitCode -ne 2) { throw 'Out-of-range target accepted' }
    [IO.File]::WriteAllText($guard,'CI simulated workload')
    Expect 'Compile guard full' {param($s) $s.fan -eq '0x40' -and $s.rpm -eq '4518' -and $s.why -eq 'guard'}
    Remove-Item -LiteralPath $guard
    Scenario 48 1
    Expect 'stalled motor is driven at full speed' {param($s) $s.fault -eq '0' -and $s.fan -eq '0x40'} 45
    Stop-Engine

    Start-Mode 4 40
    Expect 'engine owns manual level before process loss' {param($s) $s.fan -eq '0x02' -and (Test-Path $marker)}
    $ownPid = (Get-CimInstance Win32_Service -Filter "Name='TPFanControl'").ProcessId
    if ((Get-Process -Id $ownPid).Path -ne $app) { throw 'Unexpected service executable' }
    Stop-Process -Id $ownPid -Force
    # no manual start: the service's own failure action must bring it back
    $until = [datetime]::UtcNow.AddSeconds(40)
    do {
        Start-Sleep -Milliseconds 500
        $again = Get-CimInstance Win32_Service -Filter "Name='TPFanControl'"
    } while (($again.State -ne 'Running' -or $again.ProcessId -eq $ownPid) -and [datetime]::UtcNow -lt $until)
    if ($again.State -ne 'Running' -or $again.ProcessId -eq $ownPid) { throw 'Windows did not restart the engine' }
    Expect 'restart after process loss restores Gorilla' {param($s) $s.fault -eq '0' -and $s.mode -eq '4' -and $s.fan -eq '0x02'}
    Stop-Engine
    # Suspend while the EC is busy. A test cannot raise a real power event, so
    # run the same engine without the service and post the window message.
    Start-Mode 4 40 -NoStart
    # a stopped service would be started by the plain engine; keep it out of the way
    Set-Service TPFanControl -StartupType Disabled
    $solo = Start-Process $app -ArgumentList '-d' -WorkingDirectory $runtime -PassThru
    Expect-Solo 'solo engine owns manual level' {param($s) $s.fan -eq '0x02' -and (Test-Path $marker)}
    Scenario 40 -Busy 1
    Send-Power $solo.Id 4
    Start-Sleep -Seconds 8
    $writes = @(Get-Content "$runtime/register-writes.csv").Count
    if (-not (Test-Path $marker)) { throw 'Marker cleared although the EC never took the handback' }
    Start-Sleep -Seconds 5
    if (@(Get-Content "$runtime/register-writes.csv").Count -ne $writes) { throw 'EC written while busy and suspended' }
    Scenario 40
    Send-Power $solo.Id 18
    Expect-Solo 'resume after busy suspend hands back' {param($s) $s.fault -eq '1' -and
        $s.bios_verified -eq '1' -and $s.mode -eq '1' -and $s.fan -eq '0x80'}
    $after = @(Get-Content "$runtime/register-writes.csv") | Select-Object -Skip $writes
    if ($after | Where-Object { ($_ -split ',')[1] -eq '0x2f' -and ($_ -split ',')[2] -ne '0x80' }) {
        throw 'Fixed level written after a failed suspend handback'
    }
    if (Test-Path $marker) { throw 'Marker present after verified handback' }
    Stop-Process -Id $solo.Id
    $solo.WaitForExit(20000) | Out-Null
    # the guardian: a second process hands the fan back when the engine cannot
    function Wait-Guardian([string]$Label, [int]$Skip, [int]$Timeout) {
        $until = [datetime]::UtcNow.AddSeconds($Timeout)
        do {
            Start-Sleep -Milliseconds 500
            $log = @(Get-Content "$data/watchdog.log" -ErrorAction SilentlyContinue | Select-Object -Skip $Skip)
        } while (-not ($log -match 'guardian: fan handed back') -and [datetime]::UtcNow -lt $until)
        if (-not ($log -match 'guardian: fan handed back')) { throw "$Label no guardian handback: $log" }
        if (-not (Test-Path $marker)) { throw "$Label marker removed" }
        $last = @(Get-Content "$runtime/register-writes.csv") -match ',0x2f,' | Select-Object -Last 1
        if ($last -notmatch ',0x2f,0x80,0x80,') { throw "$Label last fan write: $last" }
        "OK $Label" | Tee-Object -FilePath "$out/checks.txt" -Append | Out-Null
        $log
    }
    Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class Freeze {
    [DllImport("ntdll.dll")] public static extern int NtSuspendProcess(IntPtr process);
}
'@
    foreach ($case in 'killed', 'suspended') {
        Start-Mode 4 40 -NoStart
        Remove-Item $marker -ErrorAction SilentlyContinue
        $skip = @(Get-Content "$data/watchdog.log" -ErrorAction SilentlyContinue).Count
        $solo = Start-Process $app -ArgumentList '-d' -WorkingDirectory $runtime -PassThru
        Expect-Solo "engine owns manual level before it is $case" {param($s) $s.fan -eq '0x02' -and (Test-Path $marker)}
        if ($case -eq 'killed') {
            Stop-Process -Id $solo.Id
            Wait-Guardian 'guardian hands back after engine death' $skip 40 | Out-Null
        } else {
            [Freeze]::NtSuspendProcess($solo.Handle) | Out-Null
            $log = Wait-Guardian 'guardian ends a suspended engine and hands back' $skip 180
            if (-not ($log -match 'guardian: no heartbeat')) { throw 'Suspended engine: no heartbeat timeout recorded' }
        }
        if (-not $solo.WaitForExit(20000)) { throw "Engine still running: $case" }
    }
    Remove-Item $marker -ErrorAction SilentlyContinue

    # every ordered pair of the five modes
    Start-Mode 2 40 -NoStart
    $solo = Start-Process $app -ArgumentList '-d' -WorkingDirectory $runtime -PassThru
    Expect-Solo 'solo engine for mode transitions' {param($s) $s.mode -eq '2' -and $s.fan -eq '0x04'}
    foreach ($from in 1..5) {
        foreach ($to in 1..5) {
            if ($from -eq $to) { continue }
            Set-Mode $from "enter mode $from"
            Set-Mode $to "transition $from to $to"
        }
    }
    Set-Mode 1 'transitions end in firmware control'
    Stop-Process -Id $solo.Id
    $solo.WaitForExit(20000) | Out-Null
    Set-Service TPFanControl -StartupType Manual

    Start-Mode 4 40 1
    Expect 'missing package runs full speed' {param($s) $s.package_c -eq '-1' -and
        $s.sample_ok -eq '0' -and $s.fault -eq '0' -and $s.mode -eq '4' -and $s.fan -eq '0x40'}
    Stop-Engine
    Start-Mode 4 0
    Expect 'invalid CPU startup runs full speed' {param($s) $s.cpu -eq '-1' -and $s.fault -eq '0' -and $s.fan -eq '0x40'}
    Stop-Engine
    if (Select-String -LiteralPath "$runtime/register-writes.csv" -SimpleMatch -Pattern ',0x31,' -Quiet) {throw 'Unexpected single-fan bank write'}
    'OK no single-fan bank writes' | Tee-Object -FilePath "$out/checks.txt" -Append

    Start-Mode 2 60 -SingleFan 0
    Expect 'dual fan Smart startup' {param($s) $s.mode -eq '2' -and $s.fault -eq '0' -and $s.fan -eq '0x04'}
    if (-not (Select-String -LiteralPath "$runtime/register-writes.csv" -SimpleMatch -Pattern ',0x31,' -Quiet)) {
        throw 'Second fan bank never selected'
    }
    Scenario 72 -RejectSecond 1
    Expect 'second fan failure hands both back' {param($s) $s.fault -eq '1' -and
        $s.bios_verified -eq '1' -and $s.mode -eq '1' -and $s.fan -eq '0x80'} 60
    Stop-Engine

    # worker failure: the port read never returns, the engine's own watchdog ends the process
    Start-Mode 4 40
    Expect 'engine owns manual level before worker hang' {param($s) $s.fan -eq '0x02' -and (Test-Path $marker)}
    $ownPid = (Get-CimInstance Win32_Service -Filter "Name='TPFanControl'").ProcessId
    Scenario 40 -Hang 1
    Start-Sleep -Seconds 5
    Scenario 40
    $until = [datetime]::UtcNow.AddSeconds(150)
    do {
        Start-Sleep -Milliseconds 500
        $again = Get-CimInstance Win32_Service -Filter "Name='TPFanControl'"
    } while (($again.State -ne 'Running' -or $again.ProcessId -eq $ownPid) -and [datetime]::UtcNow -lt $until)
    if ($again.State -ne 'Running' -or $again.ProcessId -eq $ownPid) { throw 'Hung engine was not replaced' }
    if (-not (Select-String -LiteralPath "$data/watchdog.log" -SimpleMatch -Pattern 'engine hung' -Quiet)) {
        throw 'No watchdog record of the hang'
    }
    Expect 'restart after worker hang restores Gorilla' {param($s) $s.fault -eq '0' -and $s.mode -eq '4' -and $s.fan -eq '0x02'}
    Stop-Engine
} finally {
    if ($tray -and !$tray.HasExited) { Stop-Process -Id $tray.Id -ErrorAction SilentlyContinue }
    if ($solo -and !$solo.HasExited) { Stop-Process -Id $solo.Id -ErrorAction SilentlyContinue }
    if ($startedService) { Stop-Service TPFanControl -ErrorAction Continue }
    foreach ($name in 'TPFanControl.log','TPFanControl_csv.txt','TPFanControl.ini','register-writes.csv') {
        if (Test-Path "$runtime/$name") { Copy-Item "$runtime/$name" $out }
    }
    if (Test-Path $statusFile) { Copy-Item $statusFile $out }
    foreach ($log in 'System','Application') {
        Get-WinEvent -FilterHashtable @{LogName=$log;StartTime=$start} -ErrorAction SilentlyContinue |
            Where-Object {$_.Message -match 'TPFanControl' -or $_.ProviderName -in 'ACPI','Microsoft-Windows-Kernel-Power'} |
            Select-Object TimeCreated,Id,ProviderName,Message | Export-Csv "$out/$log.csv" -NoTypeInformation
    }
}
