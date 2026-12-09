# Sets the chosen wired adapter to 192.168.8.100/24 without a gateway (router maintenance LAN).
# "restore" argument returns the adapter to automatic (DHCP) settings.
$ErrorActionPreference = 'Stop'
$restore = $args -contains 'restore'
$list = @(Get-NetAdapter -Physical | Where-Object { $_.MediaType -eq '802.3' } | Sort-Object Name)
if (-not $list) { Write-Host 'Net provodnyh setevyh adapterov.'; Read-Host 'Enter'; exit 1 }
for ($i = 0; $i -lt $list.Count; $i++) {
    $a = $list[$i]
    $ip = (Get-NetIPAddress -InterfaceIndex $a.ifIndex -AddressFamily IPv4 -ErrorAction SilentlyContinue | ForEach-Object IPAddress) -join ','
    Write-Host ("[{0}] {1} | {2} | {3} | IP: {4}" -f ($i + 1), $a.Name, $a.InterfaceDescription, $a.Status, $ip)
}
$n = Read-Host 'Nomer adaptera, k kotoromu podkluchen router (Enter = otmena)'
if (-not $n) { exit 0 }
$a = $list[[int]$n - 1]
if ($restore) {
    Set-NetIPInterface -InterfaceIndex $a.ifIndex -Dhcp Enabled
    Set-DnsClientServerAddress -InterfaceIndex $a.ifIndex -ResetServerAddresses
    Write-Host ($a.Name + ': vozvrashcheno avtomaticheskoe poluchenie adresa (DHCP).')
} else {
    Get-NetIPAddress -InterfaceIndex $a.ifIndex -AddressFamily IPv4 -ErrorAction SilentlyContinue | Remove-NetIPAddress -Confirm:$false
    Get-NetRoute -InterfaceIndex $a.ifIndex -DestinationPrefix 0.0.0.0/0 -ErrorAction SilentlyContinue | Remove-NetRoute -Confirm:$false
    Set-NetIPInterface -InterfaceIndex $a.ifIndex -Dhcp Disabled
    New-NetIPAddress -InterfaceIndex $a.ifIndex -IPAddress 192.168.8.100 -PrefixLength 24 | Out-Null
    Write-Host ($a.Name + ': 192.168.8.100 / 255.255.255.0, bez shluza.')
    Start-Sleep 3
    if (Test-Connection 192.168.8.1 -Count 2 -Quiet) { Write-Host 'Router 192.168.8.1 otvechaet.' }
    else { Write-Host 'Router 192.168.8.1 poka ne otvechaet (v rezhime USB-boot eto normalno).' }
}
Read-Host 'Enter'
