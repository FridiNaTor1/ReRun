// A thing that fades covers fewer and fewer of the picture's samples, in steps of an eighth, and still hides what is behind it
// (0x122b10, 0x27f7d8). The original spreads them over 2 x 2 pixels of 4 samples; here over 4 x 4 pixels when a pixel has only one.
// Only a program for things with holes may leave out samples or pixels: whoever can do that keeps the graphics chip from
// settling early what is seen, and with several samples from storing whole pixels in one piece
// (SOLID, the *_solid files). Such a program must not even name the sample mask: what a program names and does not set is
// undefined, and phones then draw nothing.
#ifdef SOLID
const bool kHoles = false;
bool faded(int steps, float samples) { return false; }
#else
const bool kHoles = true;
bool faded(int steps, float samples) {
    gl_SampleMask[0] = -1;
    if (steps == 0) return false;
    int left = 16 - 2 * steps;
    ivec2 at = ivec2(gl_FragCoord.xy);
    int count = int(samples);
    if (count <= 1) {
        const int kOrder[16] = int[](0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5);
        return kOrder[(at.y & 3) * 4 + (at.x & 3)] >= left;
    }
    int quad = ((at.x + at.y) & 1) * 2 + (at.y & 1), mask = 0;
    for (int i = 0; i < count; i++)
        if ((i * 4 + quad) * 4 / count < left) mask |= 1 << i;
    gl_SampleMask[0] = mask;
    return mask == 0;
}
#endif
