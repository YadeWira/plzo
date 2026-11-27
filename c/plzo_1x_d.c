/* plzo - MIT-licensed reimplementation of the LZO1X / LZO1Y / LZO1Z decoders.
 * Written from black-box observation only (see doc/PROVENANCE.md).
 * SPDX-License-Identifier: MIT
 */
#include "plzo_int.h"

/* One body, three bitstreams. VARIANT: 'X', 'Y' or 'Z'. */
#define VARIANT 'X'
#define FN plzo_1x_decode
#include "plzo_1x_d.inc"
#undef VARIANT
#undef FN
#define VARIANT 'Y'
#define FN plzo_1y_decode
#include "plzo_1x_d.inc"
#undef VARIANT
#undef FN
#define VARIANT 'Z'
#define FN plzo_1z_decode
#include "plzo_1x_d.inc"
