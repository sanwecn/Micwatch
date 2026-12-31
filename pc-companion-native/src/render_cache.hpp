#pragma once

#include <cstdint>

namespace nomi {

struct HeaderStaticCacheKey {
    int width = 0;
    int height = 0;
    uint32_t dpi = 0;
    bool showSpeakerMeter = false;
    bool gdiplusOk = false;
    uint64_t themeGen = 0;

    bool operator==(const HeaderStaticCacheKey&) const = default;
};

struct HeaderStaticCacheState {
    HeaderStaticCacheKey key{};
    bool valid = false;

    bool needsRebuild(int width, int height, uint32_t dpi, bool showSpeakerMeter, bool gdiplusOk,
                      uint64_t themeGen = 0) const {
        if (!valid) return true;
        HeaderStaticCacheKey next{width, height, dpi, showSpeakerMeter, gdiplusOk, themeGen};
        return !(key == next);
    }

    void markBuilt(int width, int height, uint32_t dpi, bool showSpeakerMeter, bool gdiplusOk, uint64_t themeGen = 0) {
        key = HeaderStaticCacheKey{width, height, dpi, showSpeakerMeter, gdiplusOk, themeGen};
        valid = true;
    }

    void invalidate() { valid = false; }
};

struct DpiResourceCacheKey {
    uint32_t dpi = 0;
    bool gdiplusOk = false;
    uint64_t themeGen = 0;

    bool operator==(const DpiResourceCacheKey&) const = default;
};

struct DpiResourceCacheState {
    DpiResourceCacheKey key{};
    bool valid = false;

    bool needsRebuild(uint32_t dpi, bool gdiplusOk, uint64_t themeGen = 0) const {
        if (!valid) return true;
        DpiResourceCacheKey next{dpi, gdiplusOk, themeGen};
        return !(key == next);
    }

    void markBuilt(uint32_t dpi, bool gdiplusOk, uint64_t themeGen = 0) {
        key = DpiResourceCacheKey{dpi, gdiplusOk, themeGen};
        valid = true;
    }

    void invalidate() { valid = false; }
};

struct HaloPenCacheState {
    uint32_t color = 0;
    int width = 0;
    bool valid = false;

    bool needsUpdate(uint32_t nextColor, int nextWidth) const {
        return !valid || color != nextColor || width != nextWidth;
    }

    void markUpdated(uint32_t nextColor, int nextWidth) {
        color = nextColor;
        width = nextWidth;
        valid = true;
    }

    void invalidate() { valid = false; }
};

constexpr bool paintBandIntersects(int paintTop, int paintBottom, int bandTop, int bandBottom) noexcept {
    if (paintBottom <= paintTop || bandBottom <= bandTop) {
        return false;
    }
    return paintTop < bandBottom && paintBottom > bandTop;
}

} // namespace nomi
