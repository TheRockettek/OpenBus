// Stable ordered coverage preserves authored alpha and depth order. Use the
// same 8x8 Bayer pattern for colour and motion/depth at the current pixel.
bool sizeFadeVisible(float coverage, vec2 upwardPixel) {
    if (coverage >= 1.) return true;
    ivec2 pixel = ivec2(upwardPixel) & 7;
    int rank = 0;
    for (int bit = 0; bit < 3; ++bit) {
        int x = (pixel.x >> bit) & 1;
        int y = (pixel.y >> bit) & 1;
        rank = (rank << 2) | ((x ^ y) << 1) | y;
    }
    return coverage * 64. > float(rank) + .5;
}
