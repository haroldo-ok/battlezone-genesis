/**
 * bz_math.h  – Battlezone Genesis Port math API
 * (bz_sqrt, bz_rand, bz_rand_seed declared in bz_defs.h via inline/extern;
 *  this header adds the non-inline declarations.)
 */

#ifndef BZ_MATH_H
#define BZ_MATH_H

#include "bz_defs.h"

void  bz_rand_seed(u16 seed);

#endif /* BZ_MATH_H */
