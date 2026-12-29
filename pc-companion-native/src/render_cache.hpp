#pragma once

#include <cstdint>

namespace nomi {

struct HeaderStaticCacheKey {
    int width = 0;
    int height = 0;
    uint32_t dpi = 0;
    bool showSpeakerMeter = false;
    bool gdiplusOk = false;

    bool operator==(const HeaderStaticCacheKey&) const = default;
};

struct HeaderStaticCacheState {
    HeaderStaticCacheKey key{};
    bool valid = false;

    bool needsRebuild(int width, int height, uint32_t dpi, bool showSpeakerMeter, bool gdiplusOk) const {
        if (!valid) return true;
        HeaderStaticCacheKey next{width, height, dpi, showSpeakerMeter, gdiplusOk};
        return !(key == next);
    }

    void markBuilt(int width, int height, uint32_t dpi, bool showSpeakerMeter, bool gdiplusOk) {
        key = HeaderStaticCacheKey{width, height, dpi, showSpeakerMeter, gdiplusOk};
        valid = true;
    }

    void invalidate() { valid = false; }
};

struct DpiResourceCacheKey {
    uint32_t dpi = 0;
    bool gdiplusOk = false;

    bool operator==(const DpiResourceCacheKey&) const = default;
};

struct DpiResourceCacheState {
    DpiResourceCacheKey key{};
    bool valid = false;

    bool needsRebuild(uint32_t dpi, bool gdiplusOk) const {
        if (!valid) return true;
        DpiResourceCacheKey next{dpi, gdiplusOk};
        return !(key == next);
    }

    void markBuilt(uint32_t dpi, bool gdiplusOk) {
        key = DpiResourceCacheKey{dpi, gdiplusOk};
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

} // namespace nomi
