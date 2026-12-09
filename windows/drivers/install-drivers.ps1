# Installs the in-box WinUSB driver for the Huawei B535 USB-boot ROM and RAM fastboot.
# The INF is signed with a certificate created on this PC only; its private key is deleted.
$ErrorActionPreference = 'Stop'
$id = [Security.Principal.WindowsIdentity]::GetCurrent()
if (-not ([Security.Principal.WindowsPrincipal]$id).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    Start-Process powershell -Verb RunAs -ArgumentList "-NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`""
    exit
}
$src = Split-Path -Parent $PSCommandPath
# The ROM advertises USB 2.10 but has no BOS descriptor; without this Windows fails enumeration
# ("Device Descriptor Request Failed"). Applies only to 12d1:1443 rev 0001.
reg add 'HKLM\SYSTEM\CurrentControlSet\Control\usbflags\12D114430001' /v SkipBOSDescriptorQuery /t REG_DWORD /d 1 /f | Out-Null
reg add 'HKLM\SYSTEM\CurrentControlSet\Control\usbflags\12D136DD0001' /v SkipBOSDescriptorQuery /t REG_DWORD /d 1 /f | Out-Null
$work = Join-Path $env:TEMP ('b535-driver-' + [guid]::NewGuid())
New-Item -ItemType Directory $work | Out-Null
Copy-Item (Join-Path $src 'b535_winusb.inf') $work
$inf = Join-Path $work 'b535_winusb.inf'
$cat = Join-Path $work 'b535_winusb.cat'
New-FileCatalog -Path $work -CatalogFilePath $cat -CatalogVersion 2.0 | Out-Null
$cert = New-SelfSignedCertificate -Type CodeSigningCert -Subject 'CN=B535 OpenWrt Installer local driver' `
    -CertStoreLocation Cert:\CurrentUser\My -KeyExportPolicy NonExportable -NotAfter (Get-Date).AddYears(20)
Set-AuthenticodeSignature -FilePath $cat -Certificate $cert -HashAlgorithm SHA256 | Out-Null
$pub = Join-Path $work 'b535.cer'
Export-Certificate -Cert $cert -FilePath $pub | Out-Null
certutil -f -addstore Root $pub | Out-Null
if ($LASTEXITCODE -ne 0) { throw 'certutil Root failed' }
certutil -f -addstore TrustedPublisher $pub | Out-Null
if ($LASTEXITCODE -ne 0) { throw 'certutil TrustedPublisher failed' }
Remove-Item ("Cert:\CurrentUser\My\" + $cert.Thumbprint) -DeleteKey
pnputil /add-driver $inf /install
$rc = $LASTEXITCODE
Remove-Item -Recurse -Force $work
if ($rc -ne 0 -and $rc -ne 259 -and $rc -ne 3010) { Write-Host "pnputil error $rc"; Read-Host 'Enter'; exit $rc }
Write-Host 'WinUSB driver for B535 installed.'
Start-Sleep 3
