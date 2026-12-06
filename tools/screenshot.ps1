# Grab screenshots of the clock faces from the board over USB serial.
# Usage: powershell -File tools\screenshot.ps1 [-Port COM3] [-OutDir screenshots]
# Close the Arduino IDE Serial Monitor first: only one program can use the port.
param(
    [string]$Port = 'COM3',
    [string]$OutDir = (Join-Path $PSScriptRoot '..\screenshots')
)
$ErrorActionPreference = 'Stop'
New-Item -ItemType Directory -Force $OutDir | Out-Null

$sp = New-Object System.IO.Ports.SerialPort $Port, 115200
$sp.DtrEnable = $false   # don't reset the board
$sp.RtsEnable = $false
$sp.ReadTimeout = 5000
$sp.Open()

function Get-Shot([string]$cmd, [string]$name) {
    $sp.DiscardInBuffer()
    $sp.Write($cmd)
    # Wait for the "SHOT w h" header line
    $deadline = (Get-Date).AddSeconds(10)
    do {
        $line = $sp.ReadLine().Trim()
        if ((Get-Date) -gt $deadline) { throw "No reply from board for '$cmd'" }
    } until ($line -match '^SHOT (\d+) (\d+)$')
    $w = [int]$Matches[1]; $h = [int]$Matches[2]
    $buf = New-Object byte[] ($w * $h * 2)
    $got = 0
    while ($got -lt $buf.Length) { $got += $sp.Read($buf, $got, $buf.Length - $got) }
    $bin = Join-Path $OutDir "$name.bin"
    [System.IO.File]::WriteAllBytes($bin, $buf)
    node (Join-Path $PSScriptRoot 'rgb565topng.js') $bin $w $h (Join-Path $OutDir "$name.png")
    Remove-Item $bin
}

try {
    Get-Shot 'a' 'analog'
    Get-Shot 'd' 'digital'
} finally {
    $sp.Close()
}
