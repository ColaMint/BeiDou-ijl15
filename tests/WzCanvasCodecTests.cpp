#include "../ezorsia/WzCanvasCodec.h"
#include <zlib.h>
#include <cassert>
#include <cstdio>

using namespace WzCanvasCodec;

template<class Fn> void Reject(Fn fn) {
    bool rejected = false;
    try { fn(); } catch (const Error&) { rejected = true; }
    assert(rejected);
}

int main() {
    const auto split1555 = GetSplitCandidate(1, 1, 26, 31);
    assert(split1555.format == 257 && split1555.nativeBytes == 416 && split1555.splitBytes == 1612);
    assert(GetSplitCandidate(1, 2, 32, 32).format == 513);
    assert(GetSplitCandidate(2, 4, 32, 32).format == 1026);
    assert(GetSplitCandidate(1, 4, 32, 32).format == 0);
    assert(GetSplitCandidate(2, 4, 31, 32).format == 0);
    assert(GetSplitCandidate(1, 1, 65535, 65535).format == 0);
    // All 65536 ARGB1555 bit patterns, including transparent coloured pixels.
    const auto layout = GetLayout(257, 256, 256, 0);
    std::vector<uint8_t> source(layout.inputBytes);
    for (uint32_t i = 0; i < 65536; ++i) {
        source[i * 2] = static_cast<uint8_t>(i);
        source[i * 2 + 1] = static_cast<uint8_t>(i >> 8);
    }
    const auto rgba = Convert(layout, source);
    for (uint32_t i = 0; i < 65536; ++i) {
        assert(rgba[i * 4 + 3] == ((i & 0x8000) ? 255 : 0));
        for (unsigned c = 0; c < 3; ++c) {
            const auto channel = rgba[i * 4 + c];
            assert((channel >> 3) == ((i >> (c * 5)) & 31));
            assert((channel & 7) == (channel >> 5));
        }
    }
    // Logical dimensions round UP independently; magLevel never changes format.
    for (int mag = 0; mag <= 30; ++mag) {
        const auto l = GetLayout(257, 257, 129, mag);
        const uint64_t scale = uint64_t{1} << mag;
        assert(l.width == (257 + scale - 1) / scale);
        assert(l.height == (129 + scale - 1) / scale);
        assert(l.nativeFormat == 2 && l.inputBytes == size_t{l.width} * l.height * 2);
        assert(l.outputBytes == size_t{l.width} * l.height * 4);
    }
    assert(GetLayout(257, 256, 256, 4).inputBytes == 512);
    // Four RGB565 samples produce four distinct 16x16 regions at magLevel=2.
    // Partial right/bottom blocks are clipped, not read past their buffers.
    const auto thumb = GetLayout(517, 65, 69, 2);
    assert(thumb.width == 17 && thumb.height == 18 && thumb.inputBytes == 8);
    const auto rgb = Convert(thumb, {0, 0xF8, 0xE0, 7, 31, 0, 0xFF, 0xFF});
    for (size_t y = 0; y < 18; ++y) {
        for (size_t x = 0; x < 17; ++x) {
            const uint16_t expected[] = {0xF800, 0x07E0, 0x001F, 0xFFFF};
            const size_t i = (y * 17 + x) * 2;
            assert((rgb[i] | (uint16_t{rgb[i + 1]} << 8)) == expected[(y >= 16) * 2 + (x >= 16)]);
        }
    }
    assert(GetLayout(517, 256, 256, 4).inputBytes == 2);
    for (uint32_t fmt : {257u, 517u}) {
        auto empty = GetLayout(fmt, 0, 0, 0);
        assert(Convert(empty, {}).empty());
        Reject([&] { Convert(GetLayout(fmt, 16, 16, 0), {}); });
    }
    Reject([] { GetLayout(257, 1, 1, -1); });
    Reject([] { GetLayout(517, 1, 1, 31); });
    Reject([] { GetLayout(257, 65536, 1, 0); });
    Reject([] { GetLayout(257, 65535, 65535, 0); });
    Reject([] { GetLayout(513, 16, 16, 0); });
    // Independent system zlib validates block boundaries and Adler-32.
    for (size_t size : {size_t{0}, size_t{1}, size_t{65534}, size_t{65535},
            size_t{65536}, size_t{131070}, size_t{200000}}) {
        std::vector<uint8_t> pixels(size);
        for (size_t i = 0; i < size; ++i) pixels[i] = static_cast<uint8_t>(i * 37 + i / 251);
        const auto payload = MakeNativePayload(pixels);
        assert(payload.front() == 0);
        std::vector<uint8_t> decoded(size + 1);
        uLongf length = static_cast<uLongf>(decoded.size());
        assert(uncompress(decoded.data(), &length, payload.data() + 1,
            static_cast<uLong>(payload.size() - 1)) == Z_OK);
        assert(length == size && std::equal(pixels.begin(), pixels.end(), decoded.begin()));
    }
    std::puts("WzCanvasCodec: pixel formats, magLevel, edge blocks, bounds and zlib passed");
}
