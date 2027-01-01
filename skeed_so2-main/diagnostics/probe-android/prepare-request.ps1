param(
    [Parameter(Mandatory)][string]$Serial,
    [Parameter(Mandatory)][string]$OutFile,
    [string]$Adb = 'adb',
    [ValidateRange(0, 2147483647)][int]$Vcpu = 0,
    [ValidateSet('0', '1', '2', '3', 'auto')][string]$Mode = '0'
)

$ErrorActionPreference = 'Stop'
$packageName = 'dev.skeed.vmmprobe'
$uiOutput = & $Adb -s $Serial exec-out uiautomator dump /dev/tty
if ($LASTEXITCODE -ne 0) {
    throw "uiautomator failed with exit code $LASTEXITCODE"
}

$hierarchy = [regex]::Match(($uiOutput -join "`n"), '<hierarchy\b.*?</hierarchy>',
    [Text.RegularExpressions.RegexOptions]::Singleline)
if (!$hierarchy.Success) {
    throw 'ADB returned no UI hierarchy. Keep ProbeActivity in the foreground.'
}
$tree = [xml]$hierarchy.Value
$node = $tree.SelectSingleNode("//node[@package='$packageName' and starts-with(@text, 'PROBE 1')]")
if (!$node) {
    throw 'ProbeActivity is not displaying a report. Open the VMM Probe app and wait for END.'
}

$report = $node.GetAttribute('text').TrimEnd("`r", "`n") -split '\r?\n'
if ($report.Count -lt 9 -or $report[0] -cne 'PROBE 1' -or
    $report[-1] -cne 'END' -or $report[1] -cnotmatch '^pid [1-9][0-9]*$') {
    throw 'The displayed report is incomplete.'
}

$appPids = & $Adb -s $Serial shell pidof $packageName
if ($LASTEXITCODE -ne 0 -or (($appPids -join ' ') -split '\s+') -notcontains $report[1].Substring(4)) {
    throw 'The report PID does not match the running app. Relaunch the app and try again.'
}

$path = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutFile)
[IO.File]::WriteAllLines($path, @("$Vcpu $($Mode.ToLowerInvariant())") + $report, [Text.UTF8Encoding]::new($false))
Write-Output $path
