#ifndef TRIG_H
#define TRIG_H

/* sine without libm: fold into [-pi/2, pi/2] and use the Taylor series, good to about 1e-6 */
static inline float sin_(float x) {
    const float pi = 3.14159265f, two_pi = 6.28318531f;
    x -= two_pi * (float)(int)(x / two_pi);
    if (x > pi) x -= two_pi;
    if (x < -pi) x += two_pi;
    if (x > pi / 2) x = pi - x;
    if (x < -pi / 2) x = -pi - x;
    float x2 = x * x;
    return x * (1 - x2 / 6 * (1 - x2 / 20 * (1 - x2 / 42 * (1 - x2 / 72))));
}

static inline float cos_(float x) { return sin_(x + 1.57079633f); }

#endif
