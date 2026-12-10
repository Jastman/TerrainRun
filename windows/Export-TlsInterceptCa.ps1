<#
.SYNOPSIS
  Finds out whether HTTPS to api.cesium.com is intercepted by a non-public CA and exports that CA chain for the game.
.DESCRIPTION
  Opens a TLS connection to api.cesium.com:443 with SslStream, lets Windows build the chain (it can fetch missing intermediates, which the game's OpenSSL cannot), and prints ONLY
  the issuer names. If the chain does not end in a root that is publicly well known (the root's issuer/subject is not one of the usual public CAs: a heuristic, you decide), the
  non-leaf certificates (intermediates and root) are written as PEM to <InstallRoot>\Tokens\extra_ca\. The launcher appends them to the bundle the game reads, at every start.
  Use -Force to export even when the chain looks public (the usual cause then is a server chain missing an intermediate). Nothing is ever sent beyond the TLS handshake.
.EXAMPLE
  powershell -ExecutionPolicy Bypass -File windows\Export-TlsInterceptCa.ps1 -InstallRoot C:\TerrainRunARCADE
#>
[CmdletBinding()]
param(
  [string]$InstallRoot = "C:\TerrainRunARCADE",
  [string]$HostName = "api.cesium.com",
  [switch]$Force
)
$ErrorActionPreference = "Stop"
$PublicRoots = 'DigiCert|Amazon|Starfield|GlobalSign|Let.s Encrypt|ISRG|Sectigo|USERTrust|COMODO|Google Trust|GTS Root|Microsoft|Baltimore|Entrust|GoDaddy|Cloudflare|Go Daddy|Certum|IdenTrust|Buypass|SSL\.com'

$Tcp = New-Object System.Net.Sockets.TcpClient
$Tcp.Connect($HostName, 443)
$Captured = $null
$Cb = [System.Net.Security.RemoteCertificateValidationCallback]{ param($s, $c, $ch, $e) $true }
$Ssl = New-Object System.Net.Security.SslStream($Tcp.GetStream(), $false, $Cb)
$Ssl.AuthenticateAsClient($HostName)
$Leaf = New-Object System.Security.Cryptography.X509Certificates.X509Certificate2($Ssl.RemoteCertificate)
$Ssl.Dispose(); $Tcp.Dispose()

$Chain = New-Object System.Security.Cryptography.X509Certificates.X509Chain
$Chain.ChainPolicy.RevocationMode = "NoCheck"
[void]$Chain.Build($Leaf)
$Certs = @($Chain.ChainElements | ForEach-Object { $_.Certificate })
Write-Host "Chain Windows built for ${HostName}:"
for ($i = 0; $i -lt $Certs.Count; $i++) { Write-Host ("  [{0}] subject: {1}`n       issuer:  {2}" -f $i, $Certs[$i].GetNameInfo("SimpleName", $false), $Certs[$i].GetNameInfo("SimpleName", $true)) }
$Root = $Certs[$Certs.Count - 1]
$RootName = $Root.Subject
$Public = $RootName -match $PublicRoots
Write-Host ("Root: {0}" -f $Root.GetNameInfo("SimpleName", $false))
if ($Public -and -not $Force) {
  Write-Host "The chain ends in a root that looks like a public CA: no interception detected. If the game still fails, rerun with -Force (exports the chain's intermediates and root anyway: a server chain missing an intermediate is fixed that way)." -ForegroundColor Yellow
  return
}
if ($Certs.Count -lt 2) { Write-Host "Only the leaf was returned; nothing to export." -ForegroundColor Yellow; return }
$Dir = Join-Path $InstallRoot "Tokens\extra_ca"
New-Item -ItemType Directory -Path $Dir -Force | Out-Null
$Sb = New-Object System.Text.StringBuilder
for ($i = 1; $i -lt $Certs.Count; $i++) {
  $b64 = [Convert]::ToBase64String($Certs[$i].RawData, "InsertLineBreaks")
  [void]$Sb.Append("-----BEGIN CERTIFICATE-----`n$b64`n-----END CERTIFICATE-----`n")
}
$Out = Join-Path $Dir "intercept_chain.pem"
[System.IO.File]::WriteAllText($Out, $Sb.ToString(), (New-Object System.Text.UTF8Encoding($false)))
Write-Host ("Wrote {0} certificate(s) to {1}. Restart the game through the launcher (it logs 'TLS mode: ... extra trusted CAs: N')." -f ($Certs.Count - 1), $Out) -ForegroundColor Green
