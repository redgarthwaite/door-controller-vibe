#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
CERT_DIR="$SCRIPT_DIR/../certs"

mkdir -p "$CERT_DIR"

# Default host IP — override with: ./gen_certs.sh 10.0.0.5
HOST_IP="${1:-192.168.1.100}"

echo "Generating self-signed TLS certificates for Door Controller"
echo "  Host IP (SAN): $HOST_IP"
echo "  Output dir:    $CERT_DIR"

# SAN extension config (needed so the ESP32 can validate the cert by IP)
SAN_CNF="$CERT_DIR/san.cnf"
cat > "$SAN_CNF" <<EOF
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
subjectAltName = DNS:localhost, IP:127.0.0.1, IP:$HOST_IP
subjectKeyIdentifier = hash
authorityKeyIdentifier = keyid,issuer
EOF

# 1. CA key + cert
openssl genrsa -out "$CERT_DIR/ca.key" 2048
openssl req -x509 -new -nodes \
    -key "$CERT_DIR/ca.key" \
    -sha256 -days 365 \
    -out "$CERT_DIR/ca.crt" \
    -subj "/CN=DoorControllerCA" \
    -extensions v3_ca \
    -config "$SAN_CNF"

# 2. Server key + CSR + cert signed by CA
openssl genrsa -out "$CERT_DIR/server.key" 2048
openssl req -new -nodes \
    -key "$CERT_DIR/server.key" \
    -out "$CERT_DIR/server.csr" \
    -subj "/CN=door-controller-host"

openssl x509 -req \
    -in "$CERT_DIR/server.csr" \
    -CA "$CERT_DIR/ca.crt" \
    -CAkey "$CERT_DIR/ca.key" \
    -CAcreateserial \
    -out "$CERT_DIR/server.crt" \
    -days 365 -sha256 \
    -extensions v3_server \
    -extfile "$SAN_CNF"

# Clean up intermediates
rm -f "$CERT_DIR/server.csr" "$CERT_DIR/ca.srl" "$SAN_CNF"

echo ""
echo "Done. Generated files:"
ls -la "$CERT_DIR"
echo ""
echo "ca.crt  — Embed in ESP32 firmware and trust in Node.js / Mosquitto"
echo "server.crt + server.key — Use on the host (Node.js HTTPS + Mosquitto)"
