/* plzo - MIT-licensed reimplementation of the LZO1B decoder.
 * Written from black-box observation only (see doc/PROVENANCE.md).
 * SPDX-License-Identifier: MIT
 */
#include "plzo_int.h"

#define VARIANT 'B'
#define FN plzo_1b_decode
#include "plzo_1bcf_d.inc"
