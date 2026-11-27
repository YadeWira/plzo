/* plzo - MIT-licensed reimplementation of the LZO1F decoder.
 * Written from black-box observation only (see doc/PROVENANCE.md).
 * SPDX-License-Identifier: MIT
 */
#include "plzo_int.h"

#define VARIANT 'F'
#define FN plzo_1f_decode
#include "plzo_1bcf_d.inc"
