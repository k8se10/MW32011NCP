# Signs a first-party plugin DLL for the loader's whitelist. Writes <dll>.sig (64-byte ECDSA P-256 over SHA-256 of the file).
# The private key lives OUTSIDE the repo (default %USERPROFILE%\.ncp-signing\ncp_first_party.pfx); it is never committed.
param([Parameter(Mandatory)][string]$Dll, [string]$KeyDir = "$env:USERPROFILE\.ncp-signing")
$ErrorActionPreference = "Stop"
$pfx = Join-Path $KeyDir "ncp_first_party.pfx"
if (-not (Test-Path $pfx)) { Write-Host "sign: no signing key at $pfx, skipping (the loader will treat this plugin as third-party)"; exit 0 }
$pw = (Get-Content (Join-Path $KeyDir "pfx_password.txt") -Raw).Trim()
$cert = [System.Security.Cryptography.X509Certificates.X509Certificate2]::new($pfx, $pw)
$ec = [System.Security.Cryptography.X509Certificates.ECDsaCertificateExtensions]::GetECDsaPrivateKey($cert)
$bytes = [System.IO.File]::ReadAllBytes($Dll)
$sig = $ec.SignData($bytes, [System.Security.Cryptography.HashAlgorithmName]::SHA256)  # default format is IEEE P1363 (r||s, 64 bytes)
[System.IO.File]::WriteAllBytes("$Dll.sig", $sig)
Write-Host "sign: $Dll.sig ($($sig.Length) bytes, cert $($cert.Thumbprint))"
