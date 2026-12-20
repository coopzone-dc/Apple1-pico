#!/bin/bash
set -euo pipefail

DISTRO=`git status |grep ^On|awk '{print $3}'`
echo ${DISTRO}

echo "PICO_SDK_PATH=${PICO_SDK_PATH:-<unset>}"
mkdir -p uf2
cd uf2
rm -rf *

builds=(
  "pico:-DPICO_BOARD=pico"
  "pico2:-DPICO_BOARD=pico2"
  "pico_acia:-DPICO_BOARD=pico -DAPPLE1_ENABLE_ACIA=ON"
  "pico2_acia:-DPICO_BOARD=pico2 -DAPPLE1_ENABLE_ACIA=ON"
  "pico_acia:-DPICO_BOARD=pico -DAPPLE1_ENABLE_LED_LATCH=ON -DAPPLE1_ENABLE_ACIA=ON"
  "pico2_acia:-DPICO_BOARD=pico2 -DAPPLE1_ENABLE_LED_LATCH=ON -DAPPLE1_ENABLE_ACIA=ON"
  "pico_spi:-DPICO_BOARD=pico -DAPPLE1_SD_LIBRARY=LEGACY_SPI"
  "pico2_spi:-DPICO_BOARD=pico2 -DAPPLE1_SD_LIBRARY=LEGACY_SPI"
  "pico_spi_acia:-DPICO_BOARD=pico -DAPPLE1_ENABLE_ACIA=ON -DAPPLE1_SD_LIBRARY=LEGACY_SPI"
  "pico2_spi_acia:-DPICO_BOARD=pico2 -DAPPLE1_ENABLE_ACIA=ON -DAPPLE1_SD_LIBRARY=LEGACY_SPI"
  "pico_spi_acia_LED:-DPICO_BOARD=pico -DAPPLE1_ENABLE_LED_LATCH=ON -DAPPLE1_ENABLE_ACIA=ON -DAPPLE1_SD_LIBRARY=LEGACY_SPI"
  "pico2_spi_acia_LED:-DPICO_BOARD=pico2 -DAPPLE1_ENABLE_LED_LATCH=ON -DAPPLE1_ENABLE_ACIA=ON -DAPPLE1_SD_LIBRARY=LEGACY_SPI"
)

jobs="${JOBS:-$(nproc 2>/dev/null || echo 4)}"

for entry in "${builds[@]}"; do
  name="${entry%%:*}"
  flags="${entry#*:}"
  rm -rf "$name"
  mkdir -p "$name"
  (
    cd "$name"
    # shellcheck disable=SC2086
    cmake $flags ../..
    make -j"$jobs"
  )
  cp "${name}/apple1.uf2" "apple1_${name}_${DISTRO}.uf2"
done
