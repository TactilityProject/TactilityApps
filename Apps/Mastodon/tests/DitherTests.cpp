// SPDX-License-Identifier: GPL-3.0-or-later
// Host test of the conversion of pictures to black and white
#include "../main/Source/Dither.h"

#include <cassert>
#include <cstddef>
#include <vector>

using mastodon::ditherToBlackAndWhite;

int main() {
    constexpr uint32_t side = 64;
    auto whiteShare = [](const std::vector<uint8_t>& pixels) {
        std::size_t white = 0;
        for (uint8_t pixel : pixels) {
            assert(pixel == 0 || pixel == 255);
            white += pixel == 255;
        }
        return white * 100 / pixels.size();
    };
    std::vector<uint8_t> out(side * side);

    std::vector<uint16_t> flat(side * side, 0x0000);
    assert(ditherToBlackAndWhite(reinterpret_cast<const uint8_t*>(flat.data()), side, side, false, out.data()));
    assert(whiteShare(out) == 0);
    flat.assign(side * side, 0xFFFF);
    assert(ditherToBlackAndWhite(reinterpret_cast<const uint8_t*>(flat.data()), side, side, false, out.data()));
    assert(whiteShare(out) == 100);

    // A middle grey becomes a mix of both, where a threshold would make it one of them
    flat.assign(side * side, static_cast<uint16_t>((16 << 11) | (32 << 5) | 16));
    assert(ditherToBlackAndWhite(reinterpret_cast<const uint8_t*>(flat.data()), side, side, false, out.data()));
    assert(whiteShare(out) > 42 && whiteShare(out) < 60);

    // Transparent pixels are paper
    std::vector<uint8_t> clear(side * side * 4, 0);
    assert(ditherToBlackAndWhite(clear.data(), side, side, true, out.data()));
    assert(whiteShare(out) == 100);
    for (std::size_t i = 3; i < clear.size(); i += 4) clear[i] = 255;
    assert(ditherToBlackAndWhite(clear.data(), side, side, true, out.data()));
    assert(whiteShare(out) == 0);
}
