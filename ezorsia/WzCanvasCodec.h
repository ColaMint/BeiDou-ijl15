#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

// Pure pixel/stream conversion; independent of COM, the client's allocator and CRT.
namespace WzCanvasCodec {
struct Error { const char* message; };
constexpr size_t kMaxBytes = 256u * 1024u * 1024u;

struct Layout {
    uint32_t format, nativeFormat, width, height;
    size_t inputBytes, outputBytes;
};

struct SplitCandidate {
    uint32_t format = 0;
    size_t nativeBytes = 0, splitBytes = 0;
};

// Some imported WZs use the second integer as the high byte of the format,
// whereas v83 uses it as magLevel. Decide only after checking decoded length.
inline SplitCandidate GetSplitCandidate(uint32_t low, int second,
        uint32_t width, uint32_t height) {
    uint32_t format = 0;
    if (low == 1 && second == 1) format = 257;
    if (low == 1 && second == 2) format = 513;
    if (low == 2 && second == 4 && width % 4 == 0 && height % 4 == 0) format = 1026;
    if (!format || width >= 65536 || height >= 65536) return {};
    const uint32_t scale = uint32_t{1} << second;
    const uint64_t nativeBytes = uint64_t{(width + scale - 1) / scale} *
        ((height + scale - 1) / scale) * (low == 1 ? 2 : 4);
    const uint64_t splitBytes = uint64_t{width} * height * (format == 1026 ? 1 : 2);
    // If probing would exceed the conversion bound, leave native handling alone.
    if (nativeBytes > kMaxBytes || splitBytes > kMaxBytes) return {};
    return {format, static_cast<size_t>(nativeBytes), static_cast<size_t>(splitBytes)};
}

inline Layout GetLayout(uint32_t format, uint32_t logicalWidth,
        uint32_t logicalHeight, int magLevel) {
    if ((format != 257 && format != 517) || logicalWidth >= 65536 ||
            logicalHeight >= 65536 || magLevel < 0 || magLevel > 30) {
        throw Error{"invalid canvas format, dimensions or magLevel"};
    }
    const uint32_t scale = uint32_t{1} << magLevel;
    Layout result{format, format == 257 ? 2u : 513u,
        (logicalWidth + scale - 1) / scale,
        (logicalHeight + scale - 1) / scale, 0, 0};
    const uint64_t pixels = uint64_t{result.width} * result.height;
    const uint64_t input = format == 257 ? pixels * 2 :
        uint64_t{(result.width + 15) / 16} * ((result.height + 15) / 16) * 2;
    const uint64_t output = pixels * (format == 257 ? 4 : 2);
    if (input > kMaxBytes || output > kMaxBytes) {
        throw Error{"canvas conversion exceeds 256 MiB"};
    }
    result.inputBytes = static_cast<size_t>(input);
    result.outputBytes = static_cast<size_t>(output);
    return result;
}

inline std::vector<uint8_t> Convert(const Layout& layout,
        const std::vector<uint8_t>& input) {
    if (input.size() != layout.inputBytes) {
        throw Error{"incorrect canvas pixel data length"};
    }
    std::vector<uint8_t> output(layout.outputBytes);
    if (layout.format == 257) {
        for (size_t i = 0, j = 0; i < input.size(); i += 2, j += 4) {
            const uint16_t pixel = input[i] | (uint16_t{input[i + 1]} << 8);
            for (unsigned channel = 0; channel < 3; ++channel) {
                const uint8_t value = (pixel >> (channel * 5)) & 31;
                output[j + channel] = (value << 3) | (value >> 2);
            }
            output[j + 3] = (pixel & 0x8000) ? 255 : 0;
        }
    } else {
        const size_t blocksWide = (layout.width + 15) / 16;
        for (size_t y = 0; y < layout.height; ++y) {
            for (size_t x = 0; x < layout.width; ++x) {
                const size_t source = ((y / 16) * blocksWide + x / 16) * 2;
                const size_t dest = (y * layout.width + x) * 2;
                output[dest] = input[source];
                output[dest + 1] = input[source + 1];
            }
        }
    }
    return output;
}

// ZLZ accepts a normal zlib stream when the key is zero. Stored DEFLATE blocks
// avoid a new compression-library dependency and a second expensive compression.
// The leading zero is Canvas's payload flag (included in its payload length).
inline std::vector<uint8_t> MakeNativePayload(const std::vector<uint8_t>& pixels) {
    if (pixels.size() > kMaxBytes) throw Error{"canvas pixel buffer too large"};
    std::vector<uint8_t> payload;
    payload.reserve(pixels.size() + (pixels.size() / 65535 + 1) * 5 + 7);
    payload.insert(payload.end(), {0, 0x78, 0x9C});
    size_t offset = 0;
    do {
        const size_t count = (std::min)(pixels.size() - offset, size_t{65535});
        const uint16_t length = static_cast<uint16_t>(count);
        const uint16_t inverse = static_cast<uint16_t>(~length);
        payload.push_back(offset + count == pixels.size() ? 1 : 0);
        payload.push_back(static_cast<uint8_t>(length));
        payload.push_back(static_cast<uint8_t>(length >> 8));
        payload.push_back(static_cast<uint8_t>(inverse));
        payload.push_back(static_cast<uint8_t>(inverse >> 8));
        payload.insert(payload.end(), pixels.begin() + offset, pixels.begin() + offset + count);
        offset += count;
    } while (offset < pixels.size());
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < pixels.size();) {
        const size_t end = (std::min)(pixels.size(), i + 5552);
        for (; i < end; ++i) { a += pixels[i]; b += a; }
        a %= 65521;
        b %= 65521;
    }
    const uint32_t checksum = (b << 16) | a;
    for (int shift = 24; shift >= 0; shift -= 8) {
        payload.push_back(static_cast<uint8_t>(checksum >> shift));
    }
    return payload;
}
} // namespace WzCanvasCodec
