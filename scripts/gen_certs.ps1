# gen_certs.ps1 — Generate self-signed TLS certificates for Door Controller
# Usage: .\gen_certs.ps1 [-HostIP 10.0.0.5]
param(
    [string]$HostIP = "192.168.1.100"
)

$ErrorActionPreference = "Stop"

$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$CertDir = Join-Path (Split-Path -Parent $ScriptDir) "certs"

if (-not (Test-Path $CertDir)) { New-Item -ItemType Directory -Path $CertDir | Out-Null }

Write-Host "Generating self-signed TLS certificates for Door Controller"
Write-Host "  Host IP (SAN): $HostIP"
Write-Host "  Output dir:    $CertDir"

# SAN extension config
$SanCnf = Join-Path $CertDir "san.cnf"
@"
[req]
distinguished_name = req_dn
[req_dn]
[v3_ca]
basicConstraints = critical, CA:TRUE
keyUsage = critical, keyCertSign, cRLSign
subjectKeyIdentifier = hash
[v3_server]
basicConstraints = CA:FALSE
keyUsage = critical, digitalSignature, keyEncipherment
extendedKeyUsage = serverAuth
subjectAltName = DNS:localhost, IP:127.0.0.1, IP:$HostIP
subjectKeyIdentifier = hash
authorityKeyIdentifier = keyid,issuer
"@ | Set-Content -Path $SanCnf -Encoding ascii

# 1. CA key + cert
openssl genrsa -out "$CertDir\ca.key" 2048
openssl req -x509 -new -nodes `
    -key "$CertDir\ca.key" `
    -sha256 -days 365 `
    -out "$CertDir\ca.crt" `
    -subj "/CN=DoorControllerCA" `
    -extensions v3_ca `
    -config "$SanCnf"

# 2. Server key + CSR + cert signed by CA
openssl genrsa -out "$CertDir\server.key" 2048
openssl req -new -nodes `
    -key "$CertDir\server.key" `
    -out "$CertDir\server.csr" `
    -subj "/CN=door-controller-host"

openssl x509 -req `
    -in "$CertDir\server.csr" `
    -CA "$CertDir\ca.crt" `
    -CAkey "$CertDir\ca.key" `
    -CAcreateserial `
    -out "$CertDir\server.crt" `
    -days 365 -sha256 `
    -extensions v3_server `
    -extfile "$SanCnf"

# Clean up intermediates
Remove-Item -Force "$CertDir\server.csr", "$CertDir\ca.srl", "$SanCnf" -ErrorAction SilentlyContinue

Write-Host ""
Write-Host "Done. Generated files:"
Get-ChildItem $CertDir | Format-Table Name, Length
Write-Host "ca.crt  - Embed in ESP32 firmware and trust in Node.js / Mosquitto"
Write-Host "server.crt + server.key - Use on the host (Node.js HTTPS + Mosquitto)"
