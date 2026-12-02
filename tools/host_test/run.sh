#!/bin/bash
# Host-side tests of the memory map / ROM-overwrite logic and the IRQ/NMI support (no Pico SDK needed).
# Run from the project root:  bash tools/host_test/run.sh
cd "$(dirname "$0")/../.." || exit 1
rc=0
gcc -std=gnu11 -Wall -Wextra -Werror=implicit-function-declaration -fsyntax-only -I tools/host_test/stubs -I . ext_bus.c || rc=1
for clk in 0 200000; do   # main.c must build with and without the overclock
  gcc -std=gnu11 -Wall -Werror=implicit-function-declaration -DSYS_CLOCK_KHZ=$clk -DAPPLE1_ROOT=\"apple1\" -fsyntax-only -I tools/host_test/stubs -I . main.c || rc=1
done
for cfg in "1 1 1" "1 0 1" "1 1 0" "0 1 1" "1 0 0"; do
  set -- $cfg
  gcc -std=gnu11 -Werror=implicit-function-declaration -DEXT_BUS_ENABLE=$1 -DEXT_WIN_8000=$2 -DAUTO_ROM_OVERWRITE=$3 -DAPPLE1_ROOT=\"apple1\" \
      -I tools/host_test/stubs -I . -o /tmp/map_test tools/host_test/map_test.c || exit 1
  /tmp/map_test || rc=1
done

# interrupt tests: real cpu core + real ext_bus.c drain/re-check; NAIVE build must reproduce the race
for irq in 1 0; do
  gcc -std=gnu11 -Werror=implicit-function-declaration -DEXT_BUS_ENABLE=1 -DEXT_IRQ=$irq -DAPPLE1_ROOT=\"apple1\" \
      -I tools/host_test/stubs -I . -o /tmp/irq_test tools/host_test/irq_test.c || exit 1
  /tmp/irq_test || rc=1
done
gcc -std=gnu11 -DNAIVE -DEXT_BUS_ENABLE=1 -DEXT_IRQ=1 -DAPPLE1_ROOT=\"apple1\" -I tools/host_test/stubs -I . -o /tmp/irq_naive tools/host_test/irq_test.c || exit 1
/tmp/irq_naive || rc=1


# SD-card START address: new feature tests, plus proof that nothing that existed before changed
# (same scenarios run on the pre-change aci.c snapshot; only the ? help text may differ)
gcc -std=gnu11 -Wall -Werror=implicit-function-declaration -DAPPLE1_ROOT=\"apple1\" -I tools/host_test/stubs -I . \
    -o /tmp/sd_test tools/host_test/sd_test.c || exit 1
/tmp/sd_test || rc=1
gcc -std=gnu11 -DLEGACY_ONLY -DAPPLE1_ROOT=\"apple1\" -I tools/host_test/stubs -I . -o /tmp/legacy_new tools/host_test/sd_test.c || exit 1
gcc -std=gnu11 -DLEGACY_ONLY -DACI_SRC=\"legacy/aci_before_start.c\" -DAPPLE1_ROOT=\"apple1\" \
    -I tools/host_test/stubs -I tools/host_test -I . -o /tmp/legacy_old tools/host_test/sd_test.c || exit 1
if diff <(/tmp/legacy_old | grep -v '^\*?') <(/tmp/legacy_new | grep -v '^\*?') > /dev/null; then
  echo "  => legacy SD/MAP behaviour identical to before the START feature"
else
  echo "  FAIL: legacy SD/MAP behaviour changed"; rc=1
fi
exit $rc
