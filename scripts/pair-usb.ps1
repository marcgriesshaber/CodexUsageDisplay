param(
    [Parameter(Mandatory)]
    [ValidatePattern('^COM[1-9][0-9]*$')]
    [string]$Port
)

$ErrorActionPreference = 'Stop'
$identity = [Console]::In.ReadToEnd() | ConvertFrom-Json
if ($identity.v -ne 2 -or $identity.auth -cne 'hmac-sha256' -or
    $identity.hostId -isnot [string] -or $identity.pairingToken -isnot [string] -or
    $identity.hostId -cnotmatch '^[A-Za-z0-9_-]{8,64}$' -or
    $identity.pairingToken -cnotmatch '^[A-Za-z0-9_-]{32,64}$') {
    throw 'The local companion returned an invalid pairing identity.'
}

$serial = [IO.Ports.SerialPort]::new($Port, 115200)
try {
    $serial.WriteTimeout = 1000
    $deadline = [Diagnostics.Stopwatch]::StartNew()
    $nextSend = 0
    $line = ''
    $recognized = $false
    while ($deadline.Elapsed.TotalSeconds -lt 120) {
        try {
            if (-not $serial.IsOpen) { $serial.Open() }
            if ($deadline.ElapsedMilliseconds -ge $nextSend) {
                # Start on a fresh line even if the device has buffered earlier input.
                if ($recognized) {
                    $serial.Write("`nMETER_SETUP $($identity.hostId) $($identity.pairingToken)`n")
                } else {
                    $serial.Write("`nMETER_SETUP?`n")
                }
                $nextSend = $deadline.ElapsedMilliseconds + 1000
            }
            $line += $serial.ReadExisting()
            $lines = $line.Split("`n")
            for ($i = 0; $i -lt $lines.Count - 1; $i++) {
                if ($lines[$i].TrimEnd("`r") -ceq 'METER_SETUP_V1') { $recognized = $true }
                if ($recognized -and $lines[$i].TrimEnd("`r") -ceq 'METER_SETUP_OK') { exit 0 }
            }
            $line = $lines[-1]
            if ($line.Length -gt 4096) { $line = '' }
        } catch [System.IO.IOException], [System.InvalidOperationException] {
            # The USB interface may re-enumerate during the firmware restart.
            $serial.Close()
            $line = ''
            $recognized = $false
            $nextSend = 0
        }
        Start-Sleep -Milliseconds 100
    }
    throw 'The display did not confirm USB pairing. If its screen is dark, press RESET without holding BOOT. Open Wi-Fi setup on the display and retry.'
}
finally {
    $serial.Dispose()
}
