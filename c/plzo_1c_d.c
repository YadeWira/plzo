/* plzo - MIT-licensed reimplementation of the LZO1C decoder.
 * Written from black-box observation only (see doc/PROVENANCE.md).
 * SPDX-License-Identifier: MIT
 */
#include "plzo_int.h"

#define VARIANT 'C'
#define FN plzo_1c_decode
#include "plzo_1bcf_d.inc"
