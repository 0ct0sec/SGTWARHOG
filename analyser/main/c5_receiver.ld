/* This bank is inaccessible to the CPU for the duration of a PHY snapshot.
 * The heap exclusion in c5_receiver.c covers dynamic allocations. */
warhog_c5_iq_buffer = 0x40830000;
ASSERT(_iram_end <= 0x40820000, "C5 analyser code overlaps modem capture bank")
ASSERT(_data_end <= 0x40820000, "C5 analyser data overlaps modem capture bank")
ASSERT(_heap_start <= 0x40820000, "C5 analyser static allocations overlap modem capture bank")
