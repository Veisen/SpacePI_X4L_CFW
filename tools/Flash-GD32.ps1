[CmdletBinding(SupportsShouldProcess = $true, ConfirmImpact = 'High')]
param(
    [Parameter(Mandatory = $true, Position = 0)]
    [string]$FirmwarePath,

    [string]$OpenOcdPath,

    [string]$OpenOcdScripts
)

$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\OpenOCD-Common.ps1"

$firmwareItem = Get-Item -LiteralPath $FirmwarePath -ErrorAction Stop
if ($firmwareItem.PSIsContainer) {
    throw "FirmwarePath must point to a file."
}
if ($firmwareItem.Name -ine 'gd32_full_flash.bin') {
    throw "Expected the combined gd32_full_flash.bin image, got '$($firmwareItem.Name)'."
}
if ($firmwareItem.Length -le 8192 -or $firmwareItem.Length -gt 131072) {
    throw "Unexpected firmware size: $($firmwareItem.Length) bytes. Expected between 8193 and 131072 bytes."
}

$openOcd = Resolve-OpenOcd -Executable $OpenOcdPath -Scripts $OpenOcdScripts `
    -IgnoreMissing:$WhatIfPreference

$firmwareHash = (Get-FileHash -LiteralPath $firmwareItem.FullName -Algorithm SHA256).Hash
Write-Host "Firmware: $($firmwareItem.FullName)"
Write-Host "Size:     $($firmwareItem.Length) bytes"
Write-Host "SHA-256:  $firmwareHash"

$firmwareOpenOcdPath = ConvertTo-OpenOcdPath -Path $firmwareItem.FullName

$target = 'GD32F303 at 0x08000000 over SWD'
$operation = "Program and verify $($firmwareItem.Name) using OpenOCD"
if ($PSCmdlet.ShouldProcess($target, $operation)) {
    $confirmation = Read-Host 'Ensure the dryer is unplugged from mains, then type UNPLUGGED'
    if ($confirmation -cne 'UNPLUGGED') {
        throw "Flash cancelled; the required safety confirmation was not provided."
    }

    $result = Invoke-OpenOcd -OpenOcd $openOcd `
        -Commands @("program $firmwareOpenOcdPath 0x08000000 verify reset")
    Write-Host $result.Output
    if ($result.ExitCode -ne 0 -or $result.Output -notmatch 'Verified OK') {
        throw "OpenOCD programming or verification failed (exit code $($result.ExitCode))."
    }
    Write-Host 'Programming and verification completed successfully.'
}
