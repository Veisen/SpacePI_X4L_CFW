[CmdletBinding(SupportsShouldProcess = $true, ConfirmImpact = 'High')]
param(
    [string]$OutputDirectory = (Join-Path $PSScriptRoot '..\backup'),

    [string]$OpenOcdPath,

    [string]$OpenOcdScripts
)

$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\OpenOCD-Common.ps1"

function Get-OpenOcdWord {
    param(
        [Parameter(Mandatory = $true)][string]$Output,
        [Parameter(Mandatory = $true)][uint32]$Address
    )

    $addressText = $Address.ToString('x8')
    $match = [regex]::Match(
        $Output,
        ('(?im)0x' + $addressText + ':\s+([0-9a-f]{8})')
    )
    if (-not $match.Success) {
        return $null
    }
    return [Convert]::ToUInt32($match.Groups[1].Value, 16)
}

$openOcd = Resolve-OpenOcd -Executable $OpenOcdPath -Scripts $OpenOcdScripts `
    -IgnoreMissing:$WhatIfPreference
$outputRoot = [System.IO.Path]::GetFullPath($OutputDirectory)

if ($PSCmdlet.ShouldProcess(
        'GD32F303 flash, read only over SWD',
        "Read flash twice and save a verified backup in $outputRoot")) {
    $confirmation = Read-Host 'Ensure the dryer is unplugged from mains, then type UNPLUGGED'
    if ($confirmation -cne 'UNPLUGGED') {
        throw "Backup cancelled; the required safety confirmation was not provided."
    }

    if (-not (Test-Path -LiteralPath $outputRoot -PathType Container)) {
        New-Item -ItemType Directory -Path $outputRoot | Out-Null
    }

    $infoCommands = @(
        'mdw 0xE0042000',
        'mdw 0x1FFFF7E0',
        'mdw 0x4002201C'
    )
    $underReset = $false
    $infoResult = Invoke-OpenOcd -OpenOcd $openOcd -Commands $infoCommands
    $idCode = Get-OpenOcdWord -Output $infoResult.Output -Address 0xE0042000
    if ($null -eq $idCode) {
        Write-Host 'SWD connection without reset failed; retrying with connect-under-reset.'
        $underReset = $true
        $infoResult = Invoke-OpenOcd -OpenOcd $openOcd -Commands $infoCommands -UnderReset
        $idCode = Get-OpenOcdWord -Output $infoResult.Output -Address 0xE0042000
    }
    if ($infoResult.ExitCode -ne 0 -or $null -eq $idCode) {
        Write-Host $infoResult.Output
        throw "Could not read the GD32 IDCODE. Check SWD wiring and power."
    }

    $flashSizeWord = Get-OpenOcdWord -Output $infoResult.Output -Address 0x1FFFF7E0
    $obStatus = Get-OpenOcdWord -Output $infoResult.Output -Address 0x4002201C
    if ($null -eq $flashSizeWord -or $null -eq $obStatus) {
        Write-Host $infoResult.Output
        throw "Could not read flash size or protection status; refusing to create an unverified backup."
    }

    $flashSizeKb = $flashSizeWord -band 0xFFFF
    if ($flashSizeKb -le 0 -or $flashSizeKb -gt 512) {
        throw "Unexpected flash size reported by the target: $flashSizeKb KB."
    }
    if (($obStatus -band 0x2) -ne 0) {
        throw "Read protection is active. No protection level changes were attempted."
    }

    $flashSizeBytes = [uint64]$flashSizeKb * 1024
    $tempDirectory = Join-Path $outputRoot ('.gd32-read-' + [guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Path $tempDirectory | Out-Null
    try {
        $readPaths = @(
            (Join-Path $tempDirectory 'read1.bin'),
            (Join-Path $tempDirectory 'read2.bin')
        )
        for ($readIndex = 0; $readIndex -lt $readPaths.Count; $readIndex++) {
            $readPath = [System.IO.Path]::GetFullPath($readPaths[$readIndex])
            $dumpCommand = 'dump_image ' + (ConvertTo-OpenOcdPath -Path $readPath) +
                " 0x08000000 $flashSizeBytes"
            $readResult = Invoke-OpenOcd -OpenOcd $openOcd `
                -Commands @($dumpCommand) -UnderReset:$underReset
            $readItem = Get-Item -LiteralPath $readPath -ErrorAction SilentlyContinue
            if ($readResult.ExitCode -ne 0 -or
                -not $readItem -or $readItem.Length -ne $flashSizeBytes) {
                Write-Host $readResult.Output
                throw "Flash read $($readIndex + 1) failed or returned an incomplete image."
            }

            $readHash = (Get-FileHash -LiteralPath $readPath -Algorithm SHA256).Hash
            Write-Host "Read $($readIndex + 1): $flashSizeBytes bytes, SHA-256 $readHash"
        }

        $hash1 = (Get-FileHash -LiteralPath $readPaths[0] -Algorithm SHA256).Hash
        $hash2 = (Get-FileHash -LiteralPath $readPaths[1] -Algorithm SHA256).Hash
        if ($hash1 -ne $hash2) {
            throw "The two flash reads differ. No backup was kept; check SWD wiring and retry."
        }

        $timestamp = Get-Date -Format 'yyyyMMdd-HHmmss-fff'
        $backupPath = Join-Path $outputRoot "gd32f303cb-flash-$($flashSizeKb)KB-$timestamp.bin"
        Move-Item -LiteralPath $readPaths[0] -Destination $backupPath
        [System.IO.File]::WriteAllText(
            "$backupPath.sha256",
            "$hash1  $(Split-Path $backupPath -Leaf)`r`n",
            [System.Text.Encoding]::ASCII
        )

        Write-Host "GD32 IDCODE: 0x$($idCode.ToString('x8'))"
        Write-Host "Saved verified backup: $backupPath"
        Write-Host "SHA-256: $hash1"
    } finally {
        if (Test-Path -LiteralPath $tempDirectory) {
            Remove-Item -LiteralPath $tempDirectory -Recurse
        }
    }
}
