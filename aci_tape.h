/* aci_tape.h - physical cassette interface constants, shared by aci.c and aci_test.c */
#ifndef ACI_TAPE_H
#define ACI_TAPE_H

/* Physical cassette interface pins (first available digital & ADC pins) */
#define TAPE_OUT_PIN        0     /* GP0  -> via 1uF-10uF cap + divider to MIC/Line-In */
#define TAPE_IN_PIN         26    /* GP26 (ADC0) -> biased at 1.65V, cap-coupled to EAR */
#define TAPE_IN_ADC_CHAN    0
#define TAPE_ADC_HYSTERESIS 45    /* Noise margin (~36 mV) around calibrated DC midpoint */

#endif
