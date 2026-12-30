function Resolve-OpenOcd {
    param(
        [string]$Executable,
        [string]$Scripts,
        [switch]$IgnoreMissing
    )

    if ([string]::IsNullOrWhiteSpace($Executable) -and $env:OPENOCD) {
        $Executable = $env:OPENOCD
    }
    if ([string]::IsNullOrWhiteSpace($Scripts) -and $env:OPENOCD_SCRIPTS) {
        $Scripts = $env:OPENOCD_SCRIPTS
    }

    if ([string]::IsNullOrWhiteSpace($Executable)) {
        $command = Get-Command 'openocd.exe' -ErrorAction SilentlyContinue
        if (-not $command) {
            $command = Get-Command 'openocd' -ErrorAction SilentlyContinue
        }
        if ($command) {
            $Executable = $command.Source
        } else {
            $pioPackages = Join-Path $HOME '.platformio\packages'
            if (Test-Path -LiteralPath $pioPackages -PathType Container) {
                $candidate = Get-ChildItem -Path (Join-Path $pioPackages 'tool-openocd*\bin\openocd.exe') `
                    -File -ErrorAction SilentlyContinue | Select-Object -First 1
                if ($candidate) {
                    $Executable = $candidate.FullName
                    $packageRoot = Split-Path (Split-Path $candidate.FullName -Parent) -Parent
                    $candidateScripts = Join-Path $packageRoot 'openocd\scripts'
                    if (-not $Scripts -and
                        (Test-Path -LiteralPath $candidateScripts -PathType Container)) {
                        $Scripts = $candidateScripts
                    }
                }
            }
        }
    }

    if (-not [string]::IsNullOrWhiteSpace($Executable)) {
        if (Test-Path -LiteralPath $Executable -PathType Leaf) {
            $Executable = (Resolve-Path -LiteralPath $Executable).Path
        } else {
            $command = Get-Command $Executable -ErrorAction SilentlyContinue
            if ($command) {
                $Executable = $command.Source
            } elseif (-not $IgnoreMissing) {
                throw "OpenOCD executable was not found: $Executable"
            } else {
                $Executable = $null
            }
        }
    } elseif (-not $IgnoreMissing) {
        throw "OpenOCD was not found. Install it, add it to PATH, set OPENOCD, or pass -OpenOcdPath."
    }

    if ([string]::IsNullOrWhiteSpace($Scripts) -and $Executable) {
        $openOcdDirectory = Split-Path $Executable -Parent
        $scriptsCandidates = @(
            (Join-Path (Split-Path $openOcdDirectory -Parent) 'openocd\scripts'),
            (Join-Path $openOcdDirectory 'scripts'),
            (Join-Path (Split-Path $openOcdDirectory -Parent) 'share\openocd\scripts')
        )
        foreach ($candidateScripts in $scriptsCandidates) {
            if (Test-Path -LiteralPath $candidateScripts -PathType Container) {
                $Scripts = $candidateScripts
                break
            }
        }
    }

    if (-not [string]::IsNullOrWhiteSpace($Scripts) -and
        -not (Test-Path -LiteralPath $Scripts -PathType Container)) {
        if (-not $IgnoreMissing) {
            throw "OpenOCD scripts directory does not exist: $Scripts"
        }
        $Scripts = $null
    }

    if (-not $Executable) {
        return $null
    }
    return [PSCustomObject]@{
        Executable = $Executable
        Scripts    = $Scripts
    }
}

function ConvertTo-OpenOcdPath {
    param([Parameter(Mandatory = $true)][string]$Path)

    $normalized = $Path.Replace('\', '/')
    if ($normalized.Contains('{') -or $normalized.Contains('}')) {
        throw "Path cannot contain braces because it is passed to OpenOCD's Tcl command parser: $Path"
    }
    return "{$normalized}"
}

function Invoke-OpenOcd {
    param(
        [Parameter(Mandatory = $true)]$OpenOcd,
        [Parameter(Mandatory = $true)][string[]]$Commands,
        [switch]$UnderReset
    )

    $arguments = @()
    if ($OpenOcd.Scripts) {
        $arguments += @('-s', $OpenOcd.Scripts)
    }
    $arguments += @(
        '-f', 'interface/stlink-hla.cfg',
        '-c', 'transport select hla_swd',
        '-c', 'set CPUTAPID 0',
        '-c', 'set FLASH_SIZE 0x40000',
        '-f', 'target/stm32f1x.cfg',
        '-c', 'adapter speed 1000'
    )
    if ($UnderReset) {
        $arguments += @('-c', 'reset_config srst_only srst_nogate connect_assert_srst')
    }
    $arguments += @('-c', 'init')
    foreach ($command in $Commands) {
        $arguments += @('-c', $command)
    }
    $arguments += @('-c', 'shutdown')

    $output = (& $OpenOcd.Executable @arguments 2>&1 | Out-String)
    return [PSCustomObject]@{
        ExitCode = $LASTEXITCODE
        Output   = $output
    }
}
