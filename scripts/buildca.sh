#!/usr/bin/env bash
# =============================================================================
# Generate a self-signed CA plus server/client certificate-key pairs used for
# the inter-node TLS of the ksdb cluster.
#
# Output directory: $KDB_CERT_DIR (default: ./cert)
# Files produced:   ca.crt ca.key server.crt server.key client.crt client.key
#
# The ksdb runtime reads certdir from kdb.config (kdb.certdir); KDB_CERT_DIR overrides at runtime.
# =============================================================================
set -euo pipefail

CERT_DIR="${KDB_CERT_DIR:-./cert}"
DAYS="${KDB_CERT_DAYS:-3650}"

SUBJ_CA="/C=CN/O=ksdb/CN=ksdb-test-ca"
SUBJ_SERVER="/C=CN/O=ksdb/CN=ksdb-server"
SUBJ_CLIENT="/C=CN/O=ksdb/CN=ksdb-client"

if ! command -v openssl >/dev/null 2>&1; then
    echo "[buildca] error: openssl not found in PATH" >&2
    exit 1
fi

mkdir -p "$CERT_DIR"
cd "$CERT_DIR"

echo "[buildca] generating CA ..."
openssl genrsa -out ca.key 2048
openssl req -x509 -new -nodes -key ca.key -sha256 -days "$DAYS" -subj "$SUBJ_CA" -out ca.crt

echo "[buildca] generating server certificate ..."
openssl genrsa -out server.key 2048
openssl req -new -key server.key -subj "$SUBJ_SERVER" -out server.csr
openssl x509 -req -in server.csr -CA ca.crt -CAkey ca.key -CAcreateserial \
    -days "$DAYS" -sha256 -out server.crt

echo "[buildca] generating client certificate ..."
openssl genrsa -out client.key 2048
openssl req -new -key client.key -subj "$SUBJ_CLIENT" -out client.csr
openssl x509 -req -in client.csr -CA ca.crt -CAkey ca.key -CAcreateserial \
    -days "$DAYS" -sha256 -out client.crt

rm -f server.csr client.csr ca.srl

echo "[buildca] done. certificates in: $(pwd)"
