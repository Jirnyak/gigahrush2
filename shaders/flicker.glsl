#ifndef FLICKER_GLSL
#define FLICKER_GLSL

float flicker_hash11(float p) {
    p = fract(p * 0.1031);
    p *= p + 33.33;
    p *= p + p;
    return fract(p);
}

#endif // FLICKER_GLSL
