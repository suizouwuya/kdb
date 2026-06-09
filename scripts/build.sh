#!/usr/bin/env bash
# =============================================================================
# One-click build for ksdb (library + stress-test executable).
#
# Steps:
#   1. generate self-signed TLS certificates (if missing) via ./buildca.sh
#   2. configure + compile with CMake (Release by default; ./build.sh debug for Debug)
#   3. copy kdb.config into build/ and prepare kdbdata/
#
# Output layout (all under <project-root>/build/):
#   testcluster  kdb.config  cert/  kdbdata/
#
# Dependencies (install once, see README):
#   Ubuntu: build-essential cmake libssl-dev libboost-filesystem-dev \
#           libboost-system-dev libboost-date-time-dev
#   CentOS: gcc-c++ make cmake openssl-devel boost-devel
# Boost/OpenSSL are statically linked; deploy without runtime boost/openssl .so packages.
# =============================================================================
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"   # <project-root>/scripts
ROOT_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"                     # <project-root>
BUILD_DIR="$ROOT_DIR/build"
CERT_DIR="$BUILD_DIR/cert"

mkdir -p "$BUILD_DIR"

# 1) TLS certificates ---------------------------------------------------------
if [ ! -f "$CERT_DIR/ca.crt" ]; then
    echo "[build] certificates not found, generating into $CERT_DIR ..."
    KDB_CERT_DIR="$CERT_DIR" bash "$SCRIPT_DIR/buildca.sh"
fi

# 2) configure + build --------------------------------------------------------
# Default Release (-O3); pass "debug" (any case) for Debug (-g -O0): ./build.sh debug
if [ "${1:-}" ] && [ "$(printf '%s' "$1" | tr '[:upper:]' '[:lower:]')" = "debug" ]; then
    BUILD_TYPE="Debug"
else
    BUILD_TYPE="${BUILD_TYPE:-Release}"
fi
CMAKE_ARGS=(
    -S "$ROOT_DIR"
    -B "$BUILD_DIR"
    -DCMAKE_BUILD_TYPE="$BUILD_TYPE"
    -DBoost_USE_STATIC_LIBS=ON
    -DOPENSSL_USE_STATIC_LIBS=ON
)
if [ "$BUILD_TYPE" = "Release" ]; then
    CMAKE_ARGS+=(-DCMAKE_CXX_FLAGS_RELEASE="-O3 -DNDEBUG")
fi
cmake "${CMAKE_ARGS[@]}"
cmake --build "$BUILD_DIR" -- -j"$(nproc 2>/dev/null || echo 2)"

# 3) runtime config & data dir ------------------------------------------------
cp "$ROOT_DIR/config/kdb.config" "$BUILD_DIR/kdb.config"
mkdir -p "$BUILD_DIR/kdbdata"

cat <<EOF

[build] done. Binary: $BUILD_DIR/testcluster  (CMAKE_BUILD_TYPE=$BUILD_TYPE)

Run the single-node test (kdb.config is read beside the executable):

  cd "$BUILD_DIR"
  ./testcluster
  ./testcluster 20 5    # 20 threads, 5000 operations
EOF
