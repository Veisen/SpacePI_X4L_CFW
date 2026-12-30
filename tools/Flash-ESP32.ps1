[CmdletBinding(SupportsShouldProcess = $true, ConfirmImpact = 'High')]
param(
    [Parameter(Mandatory = $true, Position = 0)]
    [string]$FirmwareDirectory,

    [Parameter(Mandatory = $true)]
    [ValidatePattern('^COM[1-9][0-9]*$')]
    [string]$Port,

    [ValidateRange(9600, 2000000)]
    [int]$BaudRate = 460800,

    [string]$PythonPath
)

$ErrorActionPreference = 'Stop'

$firmwareRoot = (Resolve-Path -LiteralPath $FirmwareDirectory -ErrorAction Stop).Path
if (-not (Test-Path -LiteralPath $firmwareRoot -PathType Container)) {
    throw "FirmwareDirectory must point to an extracted Actions artifact directory."
}

$images = @(
    [PSCustomObject]@{
        Name = 'esp32c3_bootloader.bin'
        Address = '0x0000'
        MaximumSize = 0x8000
        Path = $null
        File = $null
        Hash = $null
    },
    [PSCustomObject]@{
        Name = 'esp32c3_partitions.bin'
        Address = '0x8000'
        MaximumSize = 0x1000
        Path = $null
        File = $null
        Hash = $null
    },
    [PSCustomObject]@{
        Name = 'esp32c3_boot_app0.bin'
        Address = '0xe000'
        MaximumSize = 0x2000
        Path = $null
        File = $null
        Hash = $null
    },
    [PSCustomObject]@{
        Name = 'spacepi_x4l_esp32_ota.bin'
        Address = '0x10000'
        MaximumSize = 0x1E0000
        Path = $null
        File = $null
        Hash = $null
    }
)

foreach ($image in $images) {
    $image.Path = Join-Path $firmwareRoot $image.Name
    if (-not (Test-Path -LiteralPath $image.Path -PathType Leaf)) {
        throw "Required ESP32 image is missing: $($image.Path)"
    }
    $image.File = Get-Item -LiteralPath $image.Path
    if ($image.File.Length -le 0 -or $image.File.Length -gt $image.MaximumSize) {
        throw "Unexpected size for $($image.Name): $($image.File.Length) bytes."
    }
    $image.Hash = (Get-FileHash -LiteralPath $image.Path -Algorithm SHA256).Hash
    Write-Host "$($image.Address)  $($image.Name)  $($image.File.Length) bytes  SHA-256 $($image.Hash)"
}

if ([string]::IsNullOrWhiteSpace($PythonPath)) {
    $pythonCommand = Get-Command 'python.exe' -ErrorAction SilentlyContinue
    if (-not $pythonCommand) {
        $pythonCommand = Get-Command 'python' -ErrorAction SilentlyContinue
    }
    if ($pythonCommand) {
        $PythonPath = $pythonCommand.Source
    } elseif (-not $WhatIfPreference) {
        throw "Python was not found. Install Python and PlatformIO, or pass -PythonPath."
    }
}

if ($PythonPath -and -not (Test-Path -LiteralPath $PythonPath -PathType Leaf)) {
    if (-not $WhatIfPreference) {
        throw "Python executable was not found: $PythonPath"
    }
    $PythonPath = $null
}

$target = "ESP32-C3 on $Port"
$operation = "Flash and verify the bootloader, partitions, boot_app0, and application"
if ($PSCmdlet.ShouldProcess($target, $operation)) {
    $confirmation = Read-Host 'Ensure the ESP32 is not powered from the dryer 5 V rail while USB is connected; type USB-ONLY'
    if ($confirmation -cne 'USB-ONLY') {
        throw "Flash cancelled; the required power-safety confirmation was not provided."
    }

    $arguments = @(
        '-m', 'platformio', 'pkg', 'exec', '-p', 'tool-esptoolpy', '--', 'esptool.py',
        '--chip', 'esp32c3',
        '--port', $Port,
        '--baud', "$BaudRate",
        '--before', 'default_reset',
        '--after', 'hard_reset',
        'write_flash',
        '-z',
        '--verify',
        '--flash_mode', 'dio',
        '--flash_freq', '80m',
        '--flash_size', 'detect'
    )
    foreach ($image in $images) {
        $arguments += @($image.Address, $image.Path)
    }

    & $PythonPath @arguments
    if ($LASTEXITCODE -ne 0) {
        throw "esptool/PlatformIO failed with exit code $LASTEXITCODE."
    }
    Write-Host 'ESP32-C3 programming and verification completed successfully.'
}
