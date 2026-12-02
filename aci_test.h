/* aci_test.h - cassette level-setting tests, called from aci.c (Z and X commands) */
#ifndef ACI_TEST_H
#define ACI_TEST_H
#include "aci.h"

/* Z: play the test tape out of GP0 (~2 min 38 s). Returns NULL, or an error text. */
const char *aci_tape_test_write(const aci_host_t *h);

/* X: read the test tape from GP26, printing a live level meter, per-block status and a verdict.
 * Returns NULL, or an error text ("ABORTED", "TIMEOUT", "SIGNAL LOST"). */
const char *aci_tape_test_read(const aci_host_t *h);

#endif
