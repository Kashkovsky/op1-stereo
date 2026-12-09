/* Strum's sample bank (prepare_samples.py -> strum_samples.bin): Jeff Learman's Martin HD28, CC0.
 * Copyright (C) 2026 Hundekraft. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE). */
#ifndef OP1_HOST                                  /* host builds (screen harness, tests) bring their own bank */
.section .rodata
.align 4
.global _strum_bank
_strum_bank:
.incbin "strum_samples.bin"
#endif
