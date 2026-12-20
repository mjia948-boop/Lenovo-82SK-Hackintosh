#pragma once

// 26.7.4 25G429, x86_64 release kernel only. KDK manifest and OS build
// are deliberately pinned. A later release needs a new compatibility test.
static constexpr char expected_version[] =
    "Darwin Kernel Version 25.6.0: Fri Nov 20 16:07:39 PST 2026; root:xnu-12377.161.15.702.20~3/RELEASE_X86_64";

static bool target_kernel(const char *name) {
    return name && strcmp(name, expected_version) == 0;
}

// x86_64 XNU locore.s guarded helper calling conventions and return paths.
// The named functions take (index, lo*, hi*) and (index, value), respectively.
// Each returns zero on success and one on a fault. Fingerprints are data,
// never executed. Any ABI or compiler change requires a fresh review.
static constexpr uint8_t read_abi[] = {
    0x89,0xf9,0x48,0x89,0xd7,0x0f,0x32,0x89,0x06,0x89,0x17,0x31,0xc0,0xc3,
    0x48,0xc7,0xc0,0x01,0,0,0,0xc3
};
static constexpr uint8_t write_abi[] = {
    0x89,0xf9,0x89,0xf0,0x48,0xc1,0xee,0x20,0x89,0xf2,0x0f,0x30,0x31,0xc0,
    0xc3,0xb8,0x01,0,0,0,0xc3
};
static bool msr_abi_matches(const void *reader, const void *writer) {
    return reader && writer && !memcmp(reader, read_abi, sizeof(read_abi)) &&
           !memcmp(writer, write_abi, sizeof(write_abi));
}

// Both signatures are from the original local plugin. Enforce their relative
// distance and uniqueness inside the exported XCPM function boundaries. No
// absolute kernel offset, first-match fallback or version-override path.
static const uint8_t *unique_setter(const uint8_t *start, size_t length) {
    static const uint8_t write_sig[] = {
        0x89, 0xf8, 0xc1, 0xea, 0x18, 0xb9, 0x74, 0x07, 0x00, 0x00, 0x0f, 0x30
    };
    static const uint8_t prologue_sig[] = {
        0x55, 0x48, 0x89, 0xe5, 0x53, 0x50, 0x89, 0xfb
    };
    constexpr size_t writer = 0x168;
    if (!start || length > 0x2000 || length < writer + sizeof(write_sig)) return nullptr;
    const uint8_t *match = nullptr;
    for (size_t offset = 0; offset <= length - writer - sizeof(write_sig); ++offset) {
        const auto *candidate = start + offset;
        if (!memcmp(candidate, prologue_sig, sizeof(prologue_sig)) &&
            !memcmp(candidate + writer, write_sig, sizeof(write_sig))) {
            if (match) return nullptr;
            match = candidate;
        }
    }
    return match;
}
