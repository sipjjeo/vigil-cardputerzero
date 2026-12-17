#!/bin/sh
# Build mbedTLS static libraries for the host (x86_64, used by make hostnet)
# and for the Cardputer Zero (aarch64, used by make device).
set -e
cd "$(dirname "$0")/.."
JOBS=${JOBS:-$(nproc 2>/dev/null || echo 2)}

echo "==> host mbedTLS"
make -C third_party/mbedtls -j"$JOBS" lib

echo "==> aarch64 mbedTLS"
cmake -S third_party/mbedtls -B third_party/mbedtls-build-aarch64 \
  -DCMAKE_TOOLCHAIN_FILE="$PWD/toolchain-aarch64.cmake" \
  -DCMAKE_BUILD_TYPE=Release -DENABLE_TESTING=Off -DENABLE_PROGRAMS=Off \
  -DMBEDTLS_FATAL_WARNINGS=ON
cmake --build third_party/mbedtls-build-aarch64 -j"$JOBS"
echo "done: third_party/mbedtls-build-aarch64/library/*.a"
