# Uses the same validation and path configuration as the client settings panel.
[CmdletBinding(DefaultParameterSetName='Update')]
param(
    [Parameter(ParameterSetName='Source', Mandatory=$true)][string]$Source,
    [Parameter(ParameterSetName='Check')][switch]$Check,
    [Parameter(ParameterSetName='Settings')][switch]$Settings
)
$ErrorActionPreference = 'Stop'
$client = Join-Path $PSScriptRoot 'YGO-PRO-Training.exe'
if (!(Test-Path -LiteralPath $client -PathType Leaf)) {
    throw 'Run this script from the extracted YGO-PRO-Training application folder.'
}
if ($PSCmdlet.ParameterSetName -eq 'Source') {
    $sourceFolder = (Resolve-Path -LiteralPath $Source).ProviderPath
    # Appending \. avoids a trailing backslash escaping the closing command-line quote.
    $arguments = '--set-resource-path "' + $sourceFolder + '\."'
} elseif ($Settings) {
    $arguments = '--resource-settings'
} elseif ($Check) {
    $arguments = '--check-resources'
} elseif (!(Test-Path -LiteralPath (Join-Path $PSScriptRoot 'resources.conf'))) {
    $arguments = '--resource-settings'
} else {
    $arguments = '--check-resources'
}
$process = Start-Process -FilePath $client -ArgumentList $arguments -WorkingDirectory $PSScriptRoot -WindowStyle Hidden -Wait -PassThru
if ($arguments -ne '--resource-settings') {
    $report = Join-Path $PSScriptRoot 'resources-update.log'
    if (Test-Path -LiteralPath $report) { Get-Content -LiteralPath $report -Encoding UTF8 }
}
if ($process.ExitCode -ne 0) { throw "Resource operation failed (exit $($process.ExitCode)). See resources-update.log." }
