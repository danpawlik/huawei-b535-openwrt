# Read-only: Windows view of the Huawei USB devices (problem status, IDs, driver, usbflags).
$out = Join-Path $PSScriptRoot 'usb-diag2.txt'
& {
  Get-PnpDevice | Where-Object InstanceId -like 'USB\VID_12D1*' | ForEach-Object {
    "=== $($_.InstanceId)  [$($_.Status)] $($_.FriendlyName)  Present=$($_.Present)"
    foreach ($k in 'DEVPKEY_Device_ProblemCode','DEVPKEY_Device_ProblemStatus','DEVPKEY_Device_HardwareIds','DEVPKEY_Device_CompatibleIds','DEVPKEY_Device_Service','DEVPKEY_Device_DriverInfPath','DEVPKEY_Device_Parent') {
      $p = Get-PnpDeviceProperty -InstanceId $_.InstanceId -KeyName $k -ErrorAction SilentlyContinue
      $v = $p.Data; if ($v -is [array]) { $v = $v -join ' | ' }
      if ($k -eq 'DEVPKEY_Device_ProblemStatus' -and $v) { $v = '0x{0:X8}' -f [uint32]$v }
      "  $($k -replace 'DEVPKEY_Device_',''): $v"
    }
  }
  '=== usbflags'
  Get-ChildItem 'HKLM:\SYSTEM\CurrentControlSet\Control\usbflags' -ErrorAction SilentlyContinue | Where-Object PSChildName -like '12D1*' | ForEach-Object { "  $($_.PSChildName): " + (($_ | Get-ItemProperty | Out-String).Trim() -replace '\s+',' ') }
  '=== setupapi (36DD)'
  $log = "$env:windir\INF\setupapi.dev.log"
  if (Test-Path $log) { Select-String -Path $log -Pattern 'PID_36DD' -Context 0,25 | Select-Object -Last 2 | ForEach-Object { $_.Line; $_.Context.PostContext } }
} *>&1 | Out-File -Encoding utf8 $out
Get-Content $out
