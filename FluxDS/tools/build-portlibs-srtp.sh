#!/bin/bash
set -euo pipefail

OUT=${1:-}
if [[ -z "$OUT" ]]; then
	echo "usage: build-portlibs-srtp.sh <prefix>" >&2
	exit 1
fi

if [[ ! -f /opt/devkitpro/3dsvars.sh ]]; then
	echo "build-portlibs-srtp: needs the devkitARM container or /opt/devkitpro" >&2
	exit 1
fi
source /opt/devkitpro/3dsvars.sh

LIB="$OUT/lib/libmbedtls.a"
if [[ -f "$LIB" ]] && arm-none-eabi-nm "$LIB" | grep mbedtls_ssl_conf_dtls_srtp_protection_profiles >/dev/null; then
	exit 0
fi

TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
cd "$TMP"

curl -fsSL -o mbedtls.tar.gz https://github.com/Mbed-TLS/mbedtls/archive/refs/tags/v2.28.8.tar.gz
echo "4fef7de0d8d542510d726d643350acb3cdb9dc76ad45611b59c9aa08372b4213  mbedtls.tar.gz" | sha256sum -c
curl -fsSL -o mbedtls.patch https://raw.githubusercontent.com/devkitPro/pacman-packages/master/3ds/mbedtls/mbedtls-2.28.8.patch
echo "84892ec63ab68804a582364d8c4bd6c8dfd0d697ed175bddcd5b7339cce35563  mbedtls.patch" | sha256sum -c

tar -xzf mbedtls.tar.gz
cd mbedtls-2.28.8
patch -Np1 -i ../mbedtls.patch
./scripts/config.pl set MBEDTLS_ENTROPY_HARDWARE_ALT
./scripts/config.pl set MBEDTLS_NO_PLATFORM_ENTROPY
./scripts/config.pl set MBEDTLS_CMAC_C
./scripts/config.pl set MBEDTLS_SSL_EXPORT_KEYS
./scripts/config.pl set MBEDTLS_SSL_DTLS_SRTP
./scripts/config.pl unset MBEDTLS_SELF_TEST
./scripts/config.pl unset MBEDTLS_TIMING_C

mkdir -p "$OUT"
arm-none-eabi-cmake \
	-DCMAKE_INSTALL_PREFIX="$OUT" \
	-DCMAKE_C_FLAGS="$CFLAGS $CPPFLAGS" \
	-DCMAKE_CXX_FLAGS="$CFLAGS -fno-exceptions -fno-rtti" \
	-DZLIB_ROOT="${PORTLIBS_PREFIX}" \
	-DENABLE_ZLIB_SUPPORT=TRUE \
	-DENABLE_TESTING=FALSE \
	-DENABLE_PROGRAMS=FALSE \
	.
make -j"$(nproc)"
make install
rm -rf "$OUT/bin"

arm-none-eabi-nm "$OUT/lib/libmbedtls.a" | grep mbedtls_ssl_conf_dtls_srtp_protection_profiles >/dev/null
echo "built DTLS-SRTP mbedtls into $OUT"
