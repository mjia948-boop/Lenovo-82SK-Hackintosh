// Synthetic 12900H identity used only when building the user-space replay.
static inline void cpuid_leaf(uint32_t leaf, uint32_t, uint32_t *a, uint32_t *b, uint32_t *c, uint32_t *d) {
    *a = *b = *c = *d = 0;
    if (leaf == 0) {
        *a = 0x1a;
        *b = 0x756e6547;
        *c = 0x6c65746e;
        *d = 0x49656e69;
    } else if (leaf == 1) {
        *a = 0x906a3;
    } else if (leaf == 6) {
        *a = 1u << 7;
    } else if (leaf == 7) {
        *d = 1u << 15;
    } else if (leaf == 0x80000000u) {
        *a = 0x80000004u;
    } else if (leaf >= 0x80000002u && leaf <= 0x80000004u) {
        const char brand[48] = "12th Gen Intel(R) Core(TM) i9-12900H";
        const char *p = brand + 16 * (leaf - 0x80000002u);
        memcpy(a,p,4);
        memcpy(b,p+4,4);
        memcpy(c,p+8,4);
        memcpy(d,p+12,4);
    }
}
