/*
 * Copyright (C) 2026 The Strand Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#pragma once

#include <SkImage.h>
#include <SkRuntimeEffect.h>
#include <SkSurface.h>
#include <android-base/properties.h>
#include <renderengine/DisplaySettings.h>
#include <renderengine/LayerSettings.h>

#include <mutex>
#include <vector>

#include "BlurFilter.h"
#include "RuntimeEffectManager.h"

namespace android {
namespace renderengine {
namespace skia {

/**
 * Dual filter Kawase blur that does as little GPU work as the frame allows.
 *
 * It draws the same picture as KawaseBlurDualFilterV2 (same shaders, same radius to step
 * mapping), and adds:
 *
 * Backdrop cache. The blur input is everything drawn below the blurred layer. When those
 * layers and the display settings are the same as in an earlier frame, the input pixels are
 * too. The common case is the notification shade over a still home screen or app: only the
 * shade's own content changes, so the blur is drawn once and then reused.
 *  - same backdrop, same rect, same radius: nothing is rendered, the last result is returned.
 *  - same backdrop and rect, new radius (shade or dialog fade in): the downsample pyramid is
 *    kept and only the upsample passes run.
 *
 * Persistent opaque surfaces. Every pass renders to surfaces owned by the filter instead of
 * scratch targets, in 8-bit opaque formats (no alpha blending read back, and compressible
 * by the GPU) unless the input needs F16 for HDR. Downsample levels are kept apart from
 * upsample levels so the pyramid survives a radius change.
 *
 * Lite mode. sys.strand.blur.lite=1 caps the pass count at two, which roughly halves the
 * upsample cost at large radii. The Strand daemon sets it in battery and thermal profiles.
 */
class StrandBlurFilter : public BlurFilter {
public:
    static constexpr int kMaxLevels = 4;
    static constexpr int kCacheSlots = 2;

    explicit StrandBlurFilter(RuntimeEffectManager& effectManager);
    ~StrandBlurFilter() override {}

    void setBackdrop(const DisplaySettings& display, const std::vector<LayerSettings>& layers,
                     size_t count) override;

    sk_sp<SkImage> generateTemporaryImage(SkiaGpuContext* context, const DisplaySettings& display,
                                          const uint32_t radius, const sk_sp<SkImage> blurInput,
                                          const SkRect& blurRect) const override;

private:
    // A layer below the blur, without the parts that change every frame for the same pixels
    // (the acquire fence) and without holding on to its buffer.
    struct LayerSnap {
        LayerSettings settings;
        uint64_t bufferId = 0;
    };
    struct Backdrop {
        DisplaySettings display;
        std::vector<LayerSnap> layers;
        float maxWhitePoint = 0.f;
    };

    struct Slot {
        // What the cached pyramid was made from
        bool valid = false;
        const SkiaGpuContext* context = nullptr;
        Backdrop backdrop;
        SkIRect rect = SkIRect::MakeEmpty();
        SkColorType colorType = kUnknown_SkColorType;
        // GPU context that created the surfaces below: they can't be drawn
        // with another one (protected vs unprotected, or after a reset)
        const SkiaGpuContext* surfacesContext = nullptr;

        // Downsample pyramid, level 0 at 1/4 of the blur rect
        sk_sp<SkSurface> down[kMaxLevels];
        // Upsample targets, and the radius/lite pair that last filled up[0]
        sk_sp<SkSurface> up[kMaxLevels];
        sk_sp<SkSurface> result;
        uint32_t radius = 0;
        bool lite = false;
        int depth = 0;  // pyramid levels filled below level 0
        uint64_t lastUse = 0;
    };

    static LayerSnap snap(const LayerSettings& layer);
    static bool sameLayer(const LayerSnap& a, const LayerSnap& b);
    static bool sameBackdrop(const Backdrop& a, const Backdrop& b);

    void blurIntoSlot(Slot& slot, SkiaGpuContext* context, uint32_t radius, bool lite,
                      const sk_sp<SkImage>& input, const SkIRect& rect, bool reusePyramid) const;
    static bool ensureSurface(SkiaGpuContext* context, sk_sp<SkSurface>& surface,
                              const SkImageInfo& info);
    void draw(const sk_sp<SkSurface>& dst, const sk_sp<SkImage>& src, const SkMatrix& srcToDst,
              const sk_sp<SkRuntimeEffect>& effect, float offset, float alpha) const;

    sk_sp<SkRuntimeEffect> mQuarterDownEffect;
    sk_sp<SkRuntimeEffect> mHalfDownEffect;
    sk_sp<SkRuntimeEffect> mUpEffect;

    const bool mCacheEnabled;
    mutable android::base::CachedBoolProperty mLiteProp{"sys.strand.blur.lite"};

    mutable std::mutex mMutex;
    // Backdrop of the following generateTemporaryImage() calls, set by setBackdrop()
    Backdrop mPending;
    bool mPendingCacheable = false;

    mutable Slot mSlots[kCacheSlots];
    mutable uint64_t mUseCounter = 0;
    mutable uint64_t mHits = 0, mPartialHits = 0, mMisses = 0;
};

} // namespace skia
} // namespace renderengine
} // namespace android
