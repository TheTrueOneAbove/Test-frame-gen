// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// CPU frame generation: motion estimation and interpolation that run on the
// CPU cores instead of the GPU, so GPU-heavy games keep the whole GPU.
//
//  * CPU + GPU ("hybrid"): the CPU estimates motion, the GPU only draws the
//    final motion-compensated frame (the same single pass it needs anyway to
//    show a frame).
//  * CPU: the CPU also warps the frames and writes them to the output surface
//    directly; FrameGen then uses no GPU time at all.

#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace fg::cpu {

/// Small fixed thread pool; run() splits [0, count) into chunks and blocks.
class Pool {
public:
    /// @param workers extra threads (the calling thread also works)
    explicit Pool(int workers);
    ~Pool();
    Pool(const Pool&) = delete;
    Pool& operator=(const Pool&) = delete;

    void run(int count, const std::function<void(int begin, int end)>& fn);
    [[nodiscard]] int threads() const { return static_cast<int>(workers_.size()) + 1; }

private:
    void work();

    std::vector<std::thread> workers_;
    std::mutex mtx_;
    std::condition_variable cv_;
    std::condition_variable doneCv_;
    const std::function<void(int, int)>* job_ = nullptr;
    int count_ = 0;
    int chunk_ = 1;
    int next_ = 0;
    int active_ = 0;
    uint64_t generation_ = 0;
    bool quit_ = false;
};

/// 8-bit luma image with an edge-replicating sampler.
struct Plane {
    std::vector<uint8_t> px;
    int w = 0;
    int h = 0;
    void resize(int width, int height) {
        w = width;
        h = height;
        px.assign(static_cast<size_t>(w) * static_cast<size_t>(h), 0);
    }
    [[nodiscard]] const uint8_t* row(int y) const { return px.data() + static_cast<size_t>(y) * w; }
};

/// Motion field: one vector per cell (cell x cell frame pixels), prev -> cur.
struct Field {
    int w = 0;
    int h = 0;
    int cell = 16;
    std::vector<float> dx;   ///< frame pixels
    std::vector<float> dy;
    std::vector<float> cost; ///< mean absolute luma difference of the match (0..1)
    void resize(int gw, int gh) {
        w = gw;
        h = gh;
        const size_t n = static_cast<size_t>(gw) * static_cast<size_t>(gh);
        dx.assign(n, 0.0F);
        dy.assign(n, 0.0F);
        cost.assign(n, 0.0F);
    }
};

/// Hierarchical block-matching motion estimation on a luma pyramid
/// (1/2 .. 1/16 resolution): full search on the coarsest level, then
/// candidate (spatial, temporal, zero) + local refinement on each finer one,
/// matched symmetrically around the in-between frame, and a 3x3 vector median.
class MotionEstimator {
public:
    static constexpr int kLevels = 4; ///< pyramid levels: 1/2, 1/4, 1/8, 1/16

    /// @param cell motion grid cell size in frame pixels (multiple of 16)
    void setup(int width, int height, int cell = 16);
    [[nodiscard]] int width() const { return width_; }
    [[nodiscard]] int height() const { return height_; }

    /// Adds a new frame (RGBA8, row stride in pixels). The previous one is kept.
    void push(const uint8_t* rgba, int stridePx, Pool& pool);
    /// Two frames were pushed since setup().
    [[nodiscard]] bool ready() const { return frames_ >= 2; }
    /// Estimates motion between the last two frames.
    void estimate(Pool& pool);
    [[nodiscard]] const Field& field() const { return field_; }

private:
    void buildPyramid(const uint8_t* rgba, int stridePx, int slot, Pool& pool);
    void searchLevel(int level, Pool& pool);

    int width_ = 0;
    int height_ = 0;
    int frames_ = 0;
    int cur_ = 0;
    Plane pyr_[2][kLevels];
    Field field_;     ///< result
    Field coarse_;    ///< scratch: vectors of the level above (in that level's pixels)
    Field level_;     ///< scratch: vectors of the current level
    Field previous_;  ///< last result (temporal candidate)
    Field median_;    ///< scratch for the median filter
};

/// Writes the in-between frame at time t (0 = prev, 1 = cur) as RGBA8.
/// Per 4x4 tile a vector is interpolated from the motion grid; per pixel the
/// two motion-compensated samples are blended, falling back to the
/// temporally closer frame where they disagree (occlusion) or the vector is
/// unreliable.
void warp(const uint8_t* prev, int prevStride, const uint8_t* cur, int curStride, int width,
          int height, const Field& field, float t, uint8_t* dst, int dstStride, Pool& pool);

/// Copies an RGBA8 image (strides in pixels).
void copy(const uint8_t* src, int srcStride, int width, int height, uint8_t* dst, int dstStride,
          Pool& pool);

/// IEEE half from float (for uploading the motion grid to the GPU).
uint16_t toHalf(float f);

} // namespace fg::cpu
