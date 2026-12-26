$bytes = [System.IO.File]::ReadAllBytes('binaries/SPEED2.EXE')
for ($i = 0; $i -lt ($bytes.Length - 4); $i++) {
    if ($bytes[$i] -eq 0xD0 -and $bytes[$i+1] -eq 0x09 -and $bytes[$i+2] -eq 0x87 -and $bytes[$i+3] -eq 0x00) {
        $prefix = [System.BitConverter]::ToString($bytes, [Math]::Max(0, $i - 3), 7)
        $va = $i + 0x401000 - 0x1000
        Write-Host "Match at offset 0x$($i.ToString('X')) (VA ~0x$($va.ToString('X'))): $prefix"
    }
}
