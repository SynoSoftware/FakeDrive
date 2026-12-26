# Copies between two fake drives, and expects fakedrive to call a whole copy
# right and a broken one wrong. Then it measures the speeds that it set. It
# writes nothing to a real drive.
#Requires -Version 7
param([string]$Source = 'S:', [string]$Target = 'T:')
$ErrorActionPreference = 'Stop'
foreach ($drive in $Source, $Target) {
    if (Test-Path "$drive\") { throw "$drive is in use. Give two free letters: -Source X: -Target Y:" }
}
$failed = $false

function Write-Result([bool]$Passed, [string]$Case, [string]$Details) {
    if ($Passed) {
        "ok      $Case"
    } else {
        "FAILED  $Case"
        $Details
        $script:failed = $true
    }
}

# Runs `Work` with the fake drives, and gives their exit code and report.
function Use-Drives([string[]]$Settings, [scriptblock]$Work) {
    $start = [Diagnostics.ProcessStartInfo]::new("$PSScriptRoot\build\fakedrive.exe")
    foreach ($setting in $Settings) { $start.ArgumentList.Add($setting) }
    $start.RedirectStandardInput = $true
    $start.RedirectStandardOutput = $true
    $fake = [Diagnostics.Process]::Start($start)
    try {
        do {
            $line = $fake.StandardOutput.ReadLine()
            if ($null -eq $line) { throw 'fakedrive did not start' }
        } until ($line -like 'Ready*')
        & $Work | Out-Null
        $fake.StandardInput.WriteLine('quit')
        $report = $fake.StandardOutput.ReadToEnd()
        if (-not $fake.WaitForExit(30000)) { throw 'fakedrive did not end' }
        @{ ExitCode = $fake.ExitCode; Report = $report }
    } finally {
        if (-not $fake.HasExited) { $fake.Kill() }
    }
}

function Copy-All {
    robocopy "$Source\" "$Target\" /e /mt:8 /r:0 /nfl /ndl /njh /njs /np | Out-Null
    if ($LASTEXITCODE -ge 8) { throw "robocopy failed with $LASTEXITCODE" }
}

function Test-Copy([string]$Case, [int]$Expected, [scriptblock]$Break) {
    $result = Use-Drives 'disk', $Source, 'files=2000', 'size=16-300K', 'folders=20', $Target {
        Copy-All
        & $Break
    }
    Write-Result ($result.ExitCode -eq $Expected) $Case "exit $($result.ExitCode)`n$($result.Report)"
}

# Expects the disk to work `Seconds` on what `Action` asks of it, from the first
# transfer to the last answer. An action that only creates folders transfers
# nothing, so its own time counts. The PC's time comes on top, and is more when
# other programs work.
function Test-Speed([string]$Case, [double]$Seconds, [string[]]$Settings, [scriptblock]$Action) {
    $watch = [Diagnostics.Stopwatch]::new()
    $result = Use-Drives $Settings {
        $watch.Start()
        & $Action
        $watch.Stop()
    }
    $took = [double]($result.Report -match 'worked for ([\d.]+) s' ? $Matches[1] : 0)
    if ($took -eq 0) { $took = $watch.Elapsed.TotalSeconds }
    $close = $took -gt $Seconds * 0.9 -and $took -lt $Seconds * 1.2 + 0.4
    Write-Result $close ('{0}: {1:n2} s, set to {2:n2} s' -f $Case, $took, $Seconds) ''
}

# Reads 4 KB at each of `Count` places, `Step` bytes apart.
function Read-Places([string]$Path, [int]$Count, [long]$Step) {
    $handle = [IO.File]::OpenHandle($Path)
    $buffer = [byte[]]::new(4096)
    for ($i = 0; $i -lt $Count; $i++) { [IO.RandomAccess]::Read($handle, $buffer, $i * $Step) | Out-Null }
    $handle.Dispose()
}

$file = "$Target\folder000003\file00000004.bin"
Test-Copy 'a whole copy is right' 0 { }
Test-Copy 'a missing file is seen' 1 { Remove-Item $file }
Test-Copy 'a file with other bytes is seen' 1 { Set-Content $file 'not a fake file, but these words' }
Test-Copy 'a file cut short is seen' 1 {
    $stream = [IO.File]::OpenWrite($file)
    $stream.SetLength($stream.Length - 1)
    $stream.Close()
}

$one = "$Source\file00000001.bin"
Test-Speed 'write 40 MB at 20 MB a second' 2 ('disk', 'write=20M', $Source, 'files=20', 'size=2M', $Target) { Copy-All }
Test-Speed 'two drives share the 20 MB a second of their disk' 2 (
    'disk', 'bandwidth=20M', $Source, 'files=10', 'size=2M', $Target) { Copy-All }
$many = 'disk', 'iops=800', 'at_once=8', $Source, 'files=4', 'size=13M', $Target, 'files=4', 'size=13M'
Test-Speed 'one reader gets one part in 8 of the iops' 2 $many { Read-Places $one 200 64KB }
Test-Speed 'two drives share the iops of their disk' 2 $many {
    $files = foreach ($i in 1..8) {
        [IO.File]::OpenHandle("$($i -le 4 ? $Source : $Target)\file0000000$i.bin", 'Open', 'Read', 'Read', 'Asynchronous')
    }
    # All 1600 requests at once, so the disk always has enough of them.
    $reads = foreach ($i in 0..199) {
        foreach ($file in $files) {
            [IO.RandomAccess]::ReadAsync($file, [Memory[byte]]::new([byte[]]::new(4096)), $i * 64KB).AsTask()
        }
    }
    [Threading.Tasks.Task]::WaitAll($reads)
    $files.Dispose()
}
$disk = 'disk', 'iops=100', 'at_once=1', 'seek=yes', $Source, 'files=1', 'size=2G'
Test-Speed 'a disk jumps 200 times' 2 $disk { Read-Places $one 200 8MB }
Test-Speed 'a disk reads 200 pieces in a row' 0 $disk { Read-Places $one 200 4KB }
Test-Speed 'a folder takes 100 ms to create' 2 ('disk', 'change=100ms', $Target) {
    foreach ($i in 1..20) { [IO.Directory]::CreateDirectory("$Target\$i") }
}
Test-Speed 'a server makes 20 folders a second' 2 ('disk', 'changes=20', $Target) {
    foreach ($i in 1..40) { [IO.Directory]::CreateDirectory("$Target\$i") }
}

# What a drive is like: its file system, its lock, and the files of another drive.
$stick = 'disk', $Source, 'files=20', 'disk', 'profile=usb-stick', $Target
$result = Use-Drives $stick {
    Copy-All
    $script:uneven = @(Get-ChildItem "$Target\" -File | Where-Object { $_.LastWriteTimeUtc.Ticks % 20000000 }).Count
    $script:format = [IO.DriveInfo]::new($Target).DriveFormat
}
Write-Result ($result.ExitCode -eq 0 -and $uneven -eq 0 -and $format -eq 'FAT32') `
    'a USB stick is FAT32 and keeps dates of even seconds' "exit $($result.ExitCode), $uneven uneven dates, $format"
$result = Use-Drives $stick {
    $stream = [IO.File]::Create("$Target\large")
    try { $stream.SetLength(4GB); $script:refused = $false } catch { $script:refused = $true }
    $stream.Close()
    Remove-Item "$Target\large"
}
Write-Result $refused 'FAT32 refuses a file of 4 GiB' ''
$result = Use-Drives 'disk', $Source, 'files=3', 'protected=yes' {
    $script:refused = 0
    try { Set-Content "$Source\new" 'x' -ErrorAction Stop } catch { $script:refused++ }
    try { Remove-Item "$Source\file00000001.bin" -ErrorAction Stop } catch { $script:refused++ }
}
Write-Result ($refused -eq 2) 'a write-protected drive refuses a new file and a delete' "$refused of 2 refused"
$stale = 'disk', $Source, 'files=200', 'folders=4', 'disk', $Target, "like=$Source", 'missing=10%', 'outdated=10%'
$result = Use-Drives $stale { }
Write-Result ($result.ExitCode -eq 1) 'a drive like another lacks files before a copy' "exit $($result.ExitCode)`n$($result.Report)"
$result = Use-Drives $stale { Copy-All }
$copied = [int]($result.Report -match "$Target received (\d+) files" ? $Matches[1] : -1)
Write-Result ($result.ExitCode -eq 0 -and $copied -gt 0 -and $copied -lt 100) `
    'a copy brings only the missing and outdated files' "exit $($result.ExitCode), $copied files`n$($result.Report)"
# robocopy ends while Windows still keeps the small files in memory.
$result = Use-Drives 'disk', $Source, 'files=200', 'size=1K-3K', 'disk', 'type=network', 'cache=yes', $Target { Copy-All }
Write-Result ($result.ExitCode -eq 0) 'a verdict at once counts what Windows still keeps in memory' `
    "exit $($result.ExitCode)`n$($result.Report)"

# What `away`, `hang` and `back` do while a program works with the drive.
$result = Use-Drives 'disk', $Source, 'files=1' {
    $send = { param($Command) $fake.StandardInput.WriteLine("$Command $Source"); Start-Sleep -Milliseconds 200 }
    $open = { [IO.File]::OpenHandle($one).Dispose() }
    & $send away
    try { & $open; $script:away = 'opens' } catch { $script:away = $_.Exception.InnerException.HResult -band 0xFFFF }
    & $send hang
    $reader = [PowerShell]::Create().AddScript("[IO.File]::OpenHandle('$one').Dispose()")
    $opening = $reader.BeginInvoke()
    $script:waits = -not $opening.AsyncWaitHandle.WaitOne(1000)
    & $send back
    $script:ends = $opening.AsyncWaitHandle.WaitOne(5000) -and -not $reader.HadErrors
    & $open
}
# 1167 is ERROR_DEVICE_NOT_CONNECTED.
Write-Result ($away -eq 1167 -and $waits -and $ends) 'a drive goes away, hangs and comes back' `
    "away: $away, a call waits: $waits, it ends well: $ends"
exit ($failed ? 1 : 0)
