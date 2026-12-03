#include <sys/types.h>

i64 clamp(i64 n, i64 min, i64 max)
    { return n > min ? (n < max ? n : max) : min; }
u8 compare128(u128 x, u128 y) { // 0 if they are equal
    if (x.low != y.low)
        return 0;
    if (x.high != y.high)
        return 0;
    return 1;
}