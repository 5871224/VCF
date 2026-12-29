#!/usr/bin/env bash
set -euo pipefail
if [[ -z "${WASI_SDK_PATH:-}" ]]; then
  WASI_SDK_PATH="$RUNNER_TEMP/wasi-sdk-24.0-x86_64-linux"
  curl -fsSL --retry 3 https://github.com/WebAssembly/wasi-sdk/releases/download/wasi-sdk-24/wasi-sdk-24.0-x86_64-linux.tar.gz | tar -xz -C "$RUNNER_TEMP"
fi
mkdir -p .cache/vcf-bitboard-engine
"$WASI_SDK_PATH/bin/wasm32-wasi-threads-clang++" -pthread -Wl,--import-memory,--shared-memory,--max-memory=2147483648,--initial-memory=67108864 -std=c++17 -O3 -flto -fno-rtti -msimd128 -DNDEBUG -DVCF_SMP_PATTERN -fno-exceptions -ffunction-sections -fdata-sections -mexec-model=reactor rapfi/vcf-smp.cpp rapfi/vcf-pattern-engine-optimized.cpp -Wl,-z,stack-size=4194304 -Wl,--gc-sections -o .cache/vcf-bitboard-engine/vcf-bitboard-engine-smp.wasm
