// SPDX-License-Identifier: GPL-3.0-or-later
#include "cpuframe.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace fg::cpu {

// --- thread pool ---------------------------------------------------------------

Pool::Pool(int workers) {
    for (int i = 0; i < std::max(0, workers); i++)
        workers_.emplace_back([this] { work(); });
}

Pool::~Pool() {
    {
        std::lock_guard<std::mutex> lk(mtx_);
        quit_ = true;
    }
    cv_.notify_all();
    for (auto& t : workers_)
        t.join();
}

void Pool::run(int count, const std::function<void(int, int)>& fn) {
    if (count <= 0)
        return;
    if (workers_.empty() || count == 1) {
        fn(0, count);
        return;
    }
    {
        std::lock_guard<std::mutex> lk(mtx_);
        job_ = &fn;
        count_ = count;
        chunk_ = std::max(1, count / (threads() * 4));
        next_ = 0;
        active_ = static_cast<int>(workers_.size());
        generation_++;
    }
    cv_.notify_all();
    for (;;) {
        int b, e;
        {
            std::lock_guard<std::mutex> lk(mtx_);
            if (next_ >= count_)
                break;
            b = next_;
            e = std::min(count_, b + chunk_);
            next_ = e;
        }
        fn(b, e);
    }
    std::unique_lock<std::mutex> lk(mtx_);
    doneCv_.wait(lk, [this] { return active_ == 0; });
    job_ = nullptr;
}

void Pool::work() {
    uint64_t seen = 0;
    std::unique_lock<std::mutex> lk(mtx_);
    for (;;) {
        cv_.wait(lk, [&] { return quit_ || generation_ != seen; });
        if (quit_)
            return;
        seen = generation_;
        const auto* job = job_;
        for (;;) {
            if (next_ >= count_)
                break;
            const int b = next_;
            const int e = std::min(count_, b + chunk_);
            next_ = e;
            lk.unlock();
            (*job)(b, e);
            lk.lock();
        }
        if (--active_ == 0)
            doneCv_.notify_all();
    }
}

// --- helpers ---------------------------------------------------------------------

namespace {

constexpr float kLambda = 0.004F;  ///< bias towards the predicted vector (per level pixel)
constexpr int kCoarseRadius = 5;   ///< full search radius on the coarsest level

inline int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

inline int floorHalf(int d) { return d >> 1; } // arithmetic shift: floor(d / 2)

// clang / GCC vector extensions: NEON on the phone, SSE in the host test
using U8x8 = uint8_t __attribute__((vector_size(8)));
using S16x8 = int16_t __attribute__((vector_size(16)));

inline int sum8(S16x8 v) {
    int s = 0;
    for (int k = 0; k < 8; k++) s += v[k];
    return s;
}

/// Sum of |prev(x - a) - cur(x + b)| over a B x B window at (x0, y0).
// Mean-removed SAD of a BxB block: insensitive to brightness changes between the
// frames (lighting, flicker, exposure); a quarter of the mean difference is kept
// so flat dark areas don't match flat bright ones.
template <int B>
inline int sad(const Plane& prev, const Plane& cur, int x0, int y0, int dx, int dy) {
    static_assert(B == 4 || B == 8);
    constexpr int kVecs = B * B / 8;
    const int ax = floorHalf(dx), ay = floorHalf(dy);
    const int bx = dx - ax, by = dy - ay;
    const int px = x0 - ax, py = y0 - ay, cx = x0 + bx, cy = y0 + by;
    uint8_t pe[B * B], ce[B * B]; // the block with replicated edges, only filled at the borders
    const uint8_t *p = pe, *c = ce;
    size_t ps = B, cs = B;
    if (px >= 0 && py >= 0 && cx >= 0 && cy >= 0 && px + B <= prev.w && py + B <= prev.h &&
        cx + B <= cur.w && cy + B <= cur.h) {
        p = prev.row(py) + px;
        c = cur.row(cy) + cx;
        ps = static_cast<size_t>(prev.w);
        cs = static_cast<size_t>(cur.w);
    } else {
        for (int r = 0; r < B; r++) {
            const uint8_t* pr = prev.row(clampi(py + r, 0, prev.h - 1));
            const uint8_t* cr = cur.row(clampi(cy + r, 0, cur.h - 1));
            for (int k = 0; k < B; k++) {
                pe[r * B + k] = pr[clampi(px + k, 0, prev.w - 1)];
                ce[r * B + k] = cr[clampi(cx + k, 0, cur.w - 1)];
            }
        }
    }
    S16x8 diff[kVecs];
    S16x8 acc{};
    for (int v = 0; v < kVecs; v++) {
        U8x8 a, b;
        if constexpr (B == 8) {
            std::memcpy(&a, p + ps * v, 8);
            std::memcpy(&b, c + cs * v, 8);
        } else { // two rows of four
            uint32_t w[4];
            std::memcpy(&w[0], p + ps * (2 * v), 4);
            std::memcpy(&w[1], p + ps * (2 * v + 1), 4);
            std::memcpy(&w[2], c + cs * (2 * v), 4);
            std::memcpy(&w[3], c + cs * (2 * v + 1), 4);
            using U32x2 = uint32_t __attribute__((vector_size(8)));
            a = reinterpret_cast<U8x8>(U32x2{w[0], w[1]});
            b = reinterpret_cast<U8x8>(U32x2{w[2], w[3]});
        }
        diff[v] = __builtin_convertvector(a, S16x8) - __builtin_convertvector(b, S16x8);
        acc += diff[v];
    }
    const int d = sum8(acc) / (B * B); // mean difference
    const auto mean = static_cast<int16_t>(d);
    S16x8 dev{};
    for (int v = 0; v < kVecs; v++) {
        const S16x8 e = diff[v] - mean;
        dev += e < 0 ? -e : e;
    }
    return sum8(dev) + (B * B) * std::abs(d) / 4;
}

// 4 RGBA pixels, 16 bit per channel
using Px4 = int16_t __attribute__((vector_size(32)));
using Bytes16 = uint8_t __attribute__((vector_size(16)));

inline __attribute__((always_inline)) Px4 load4(const uint8_t* p) {
    Bytes16 b;
    std::memcpy(&b, p, sizeof(b));
    return __builtin_convertvector(b, Px4);
}
inline __attribute__((always_inline)) Px4 abs4(Px4 v) { return v < 0 ? -v : v; }
inline __attribute__((always_inline)) Px4 clamp256(Px4 v) {
    const Px4 lo{}, hi = lo + int16_t{256};
    v = v < lo ? lo : v;
    return v > hi ? hi : v;
}
/// (v * weight) >> 8 without overflow (a widening multiply on NEON).
inline __attribute__((always_inline)) Px4 scale4(Px4 v, Px4 weight) {
    using Wide = int __attribute__((vector_size(64)));
    return __builtin_convertvector((__builtin_convertvector(v, Wide) * __builtin_convertvector(weight, Wide)) >> 8, Px4);
}
/// Each pixel's green (~ luma) in all four of its channels.
inline __attribute__((always_inline)) Px4 green4(Px4 v) {
    return __builtin_shufflevector(v, v, 1, 1, 1, 1, 5, 5, 5, 5, 9, 9, 9, 9, 13, 13, 13, 13);
}

} // namespace

// --- motion estimation ---------------------------------------------------------------

void MotionEstimator::setup(int width, int height, int cell) {
    width_ = width;
    height_ = height;
    frames_ = 0;
    cur_ = 0;
    cell = std::max(16, cell / 16 * 16);
    const int gw = (width + cell - 1) / cell;
    const int gh = (height + cell - 1) / cell;
    for (auto& slot : pyr_) {
        int w = width / 2, h = height / 2;
        for (auto& lvl : slot) {
            lvl.resize(std::max(8, w), std::max(8, h));
            w /= 2;
            h /= 2;
        }
    }
    for (Field* f : {&field_, &coarse_, &level_, &previous_, &median_}) {
        f->resize(gw, gh);
        f->cell = cell;
    }
    previous_.cost.assign(previous_.cost.size(), 1.0F); // no temporal candidate yet
}

void MotionEstimator::buildPyramid(const uint8_t* rgba, int stridePx, int slot, Pool& pool) {
    Plane& l0 = pyr_[slot][0];
    // level 0: luma averaged over 2x2 frame pixels
    pool.run(l0.h, [&](int y0, int y1) {
        for (int y = y0; y < y1; y++) {
            const int sy = std::min(2 * y, height_ - 2);
            const uint8_t* r0 = rgba + static_cast<size_t>(sy) * stridePx * 4;
            const uint8_t* r1 = r0 + static_cast<size_t>(stridePx) * 4;
            uint8_t* out = l0.px.data() + static_cast<size_t>(y) * l0.w;
            for (int x = 0; x < l0.w; x++) {
                const int sx = std::min(2 * x, width_ - 2) * 4;
                const int r = r0[sx] + r0[sx + 4] + r1[sx] + r1[sx + 4];
                const int g = r0[sx + 1] + r0[sx + 5] + r1[sx + 1] + r1[sx + 5];
                const int b = r0[sx + 2] + r0[sx + 6] + r1[sx + 2] + r1[sx + 6];
                out[x] = static_cast<uint8_t>((77 * r + 150 * g + 29 * b) >> 10);
            }
        }
    });
    for (int l = 1; l < kLevels; l++) {
        const Plane& src = pyr_[slot][l - 1];
        Plane& dst = pyr_[slot][l];
        for (int y = 0; y < dst.h; y++) {
            const uint8_t* a = src.row(std::min(2 * y, src.h - 1));
            const uint8_t* b = src.row(std::min(2 * y + 1, src.h - 1));
            uint8_t* out = dst.px.data() + static_cast<size_t>(y) * dst.w;
            for (int x = 0; x < dst.w; x++) {
                const int x0 = std::min(2 * x, src.w - 1), x1 = std::min(2 * x + 1, src.w - 1);
                out[x] = static_cast<uint8_t>((a[x0] + a[x1] + b[x0] + b[x1] + 2) >> 2);
            }
        }
    }
}

void MotionEstimator::push(const uint8_t* rgba, int stridePx, Pool& pool) {
    cur_ ^= 1;
    buildPyramid(rgba, stridePx, cur_, pool);
    frames_ = std::min(frames_ + 1, 2);
}

void MotionEstimator::searchLevel(int l, Pool& pool) {
    const Plane& prev = pyr_[cur_ ^ 1][l];
    const Plane& cur = pyr_[cur_][l];
    const int scale = 2 << l;                 // frame pixels per level pixel
    const float cellL = static_cast<float>(field_.cell) / static_cast<float>(scale);
    const bool coarsest = l == kLevels - 1;
    const int B = coarsest ? 4 : 8;
    auto fn = [coarsest](const Plane& p, const Plane& c, int x0, int y0, int dx, int dy) {
        return coarsest ? sad<4>(p, c, x0, y0, dx, dy) : sad<8>(p, c, x0, y0, dx, dy);
    };
    const float norm = 1.0F / (static_cast<float>(B * B) * 255.0F);
    const int gw = field_.w, gh = field_.h;
    const bool temporal = previous_.cost[0] < 1.0F || previous_.cost.back() < 1.0F;

    pool.run(gh, [&](int j0, int j1) {
        for (int j = j0; j < j1; j++) {
            int leftX = 0, leftY = 0; // the match of the cell to the left (coarsest level)
            for (int i = 0; i < gw; i++) {
                const size_t idx = static_cast<size_t>(j) * gw + i;
                const int x0 = static_cast<int>(std::lround((static_cast<float>(i) + 0.5F) * cellL)) - B / 2;
                const int y0 = static_cast<int>(std::lround((static_cast<float>(j) + 0.5F) * cellL)) - B / 2;
                int bestX = 0, bestY = 0;
                float best = 1e30F;
                float bestRaw = 1.0F;
                float testedRaw[16];
                int tested[16][2]; // neighbours mostly share a vector: match each one once
                int nTested = 0;
                auto test = [&](int dx, int dy, int px, int py) {
                    const float bias = kLambda * static_cast<float>(std::abs(dx - px) + std::abs(dy - py));
                    if (bias >= best)
                        return; // cannot win even with a perfect match
                    if (!coarsest) {
                        for (int k = 0; k < nTested; k++)
                            if (tested[k][0] == dx && tested[k][1] == dy)
                                return;
                    }
                    const float raw = static_cast<float>(fn(prev, cur, x0, y0, dx, dy)) * norm;
                    if (!coarsest) {
                        tested[nTested][0] = dx;
                        tested[nTested][1] = dy;
                        testedRaw[nTested++] = raw;
                    }
                    const float c = raw + bias;
                    if (c < best) {
                        best = c;
                        bestRaw = raw;
                        bestX = dx;
                        bestY = dy;
                    }
                };
                if (coarsest) {
                    // two likely vectors give an upper bound for the best cost: vectors whose bias alone
                    // is above it are skipped (the result is that of the full search)
                    auto costAt = [&](int dx, int dy) {
                        return static_cast<float>(fn(prev, cur, x0, y0, dx, dy)) * norm +
                               kLambda * static_cast<float>(std::abs(dx) + std::abs(dy));
                    };
                    float bound = costAt(0, 0);
                    if (leftX != 0 || leftY != 0)
                        bound = std::min(bound, costAt(leftX, leftY));
                    for (int dy = -kCoarseRadius; dy <= kCoarseRadius; dy++)
                        for (int dx = -kCoarseRadius; dx <= kCoarseRadius; dx++)
                            if (kLambda * static_cast<float>(std::abs(dx) + std::abs(dy)) <= bound)
                                test(dx, dy, 0, 0);
                    leftX = bestX;
                    leftY = bestY;
                } else {
                    // candidates from the level above (x2), its neighbours, last frame and zero
                    const int px = static_cast<int>(std::lround(coarse_.dx[idx] * 2.0F));
                    const int py = static_cast<int>(std::lround(coarse_.dy[idx] * 2.0F));
                    test(px, py, px, py);
                    const int nb[4][2] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}};
                    for (const auto& n : nb) {
                        const int ni = i + n[0], nj = j + n[1];
                        if (ni < 0 || nj < 0 || ni >= gw || nj >= gh)
                            continue;
                        const size_t k = static_cast<size_t>(nj) * gw + ni;
                        test(static_cast<int>(std::lround(coarse_.dx[k] * 2.0F)),
                             static_cast<int>(std::lround(coarse_.dy[k] * 2.0F)), px, py);
                    }
                    if (temporal) {
                        test(static_cast<int>(std::lround(previous_.dx[idx] / static_cast<float>(scale))),
                             static_cast<int>(std::lround(previous_.dy[idx] / static_cast<float>(scale))), px, py);
                    }
                    test(0, 0, px, py);
                    // local refinement around the best candidate
                    const int cx = bestX, cy = bestY;
                    for (int dy = -1; dy <= 1; dy++)
                        for (int dx = -1; dx <= 1; dx++)
                            if (dx != 0 || dy != 0)
                                test(cx + dx, cy + dy, px, py);
                }
                float fx = 0.0F, fy = 0.0F;
                if (l == 0) {
                    // sub-pixel: fit a parabola through the costs around the best match
                    auto rawAt = [&](int dx, int dy) {
                        for (int k = 0; k < nTested; k++)
                            if (tested[k][0] == dx && tested[k][1] == dy)
                                return testedRaw[k];
                        return static_cast<float>(fn(prev, cur, x0, y0, dx, dy)) * norm;
                    };
                    const float c0 = bestRaw;
                    const float cl = rawAt(bestX - 1, bestY), cr = rawAt(bestX + 1, bestY);
                    const float cu = rawAt(bestX, bestY - 1), cd = rawAt(bestX, bestY + 1);
                    const float denX = cl - 2.0F * c0 + cr, denY = cu - 2.0F * c0 + cd;
                    if (denX > 1e-6F) fx = std::clamp(0.5F * (cl - cr) / denX, -0.5F, 0.5F);
                    if (denY > 1e-6F) fy = std::clamp(0.5F * (cu - cd) / denY, -0.5F, 0.5F);
                }
                level_.dx[idx] = static_cast<float>(bestX) + fx;
                level_.dy[idx] = static_cast<float>(bestY) + fy;
                level_.cost[idx] = bestRaw;
            }
        }
    });
    std::swap(level_, coarse_);
}

void MotionEstimator::estimate(Pool& pool) {
    if (!ready())
        return;
    for (int l = kLevels - 1; l >= 0; l--)
        searchLevel(l, pool); // result of each level ends up in coarse_
    // coarse_ now holds level-0 vectors (half-resolution pixels) -> frame pixels
    const int gw = field_.w, gh = field_.h;
    for (size_t k = 0; k < coarse_.dx.size(); k++) {
        median_.dx[k] = coarse_.dx[k] * 2.0F;
        median_.dy[k] = coarse_.dy[k] * 2.0F;
        median_.cost[k] = coarse_.cost[k];
    }
    // 3x3 vector median: removes isolated wrong matches
    pool.run(gh, [&](int j0, int j1) {
        for (int j = j0; j < j1; j++) {
            for (int i = 0; i < gw; i++) {
                float vx[9], vy[9], vc[9];
                int n = 0;
                for (int dj = -1; dj <= 1; dj++) {
                    for (int di = -1; di <= 1; di++) {
                        const int ni = i + di, nj = j + dj;
                        if (ni < 0 || nj < 0 || ni >= gw || nj >= gh)
                            continue;
                        const size_t k = static_cast<size_t>(nj) * gw + ni;
                        vx[n] = median_.dx[k];
                        vy[n] = median_.dy[k];
                        vc[n] = median_.cost[k];
                        n++;
                    }
                }
                int best = 0;
                float bestD = 1e30F;
                for (int a = 0; a < n; a++) {
                    float d = 0;
                    for (int b = 0; b < n; b++)
                        d += std::fabs(vx[a] - vx[b]) + std::fabs(vy[a] - vy[b]);
                    if (d < bestD) {
                        bestD = d;
                        best = a;
                    }
                }
                const size_t idx = static_cast<size_t>(j) * gw + i;
                field_.dx[idx] = vx[best];
                field_.dy[idx] = vy[best];
                // keep the cell's own matching cost as its reliability
                field_.cost[idx] = vx[best] == median_.dx[idx] && vy[best] == median_.dy[idx]
                                       ? median_.cost[idx]
                                       : std::max(median_.cost[idx], vc[best]);
            }
        }
    });
    previous_.dx = field_.dx;
    previous_.dy = field_.dy;
    previous_.cost = field_.cost;
}

// --- warp ------------------------------------------------------------------------------

void warp(const uint8_t* prev, int prevStride, const uint8_t* cur, int curStride, int width,
          int height, const Field& f, float t, uint8_t* dst, int dstStride, Pool& pool) {
    const int tilesY = (height + 3) / 4;
    const int wt = std::clamp(static_cast<int>(std::lround(t * 256.0F)), 0, 256); // weight of cur
    const bool nearPrev = t < 0.5F;
    const float invCell = 1.0F / static_cast<float>(f.cell);
    // scene change (cut, flash, menu): most of the frame found no match, so motion can
    // only make a ghost; show the nearer real frame (same rule as the GPU path)
    size_t unmatched = 0;
    for (float c : f.cost) unmatched += c > 0.06F ? 1 : 0;
    if (!f.cost.empty() && static_cast<float>(unmatched) > 0.45F * static_cast<float>(f.cost.size())) {
        copy(nearPrev ? prev : cur, nearPrev ? prevStride : curStride, width, height, dst, dstStride, pool);
        return;
    }
    pool.run(tilesY, [&](int ty0, int ty1) {
        for (int ty = ty0; ty < ty1; ty++) {
            const int y0 = ty * 4, y1 = std::min(height, y0 + 4);
            for (int x0 = 0; x0 < width; x0 += 4) {
                const int x1 = std::min(width, x0 + 4);
                // candidate vectors: bilinear blend at the tile centre and the four
                // surrounding grid cells; keep the one whose two motion-compensated
                // samples agree best over the tile (sharp object edges)
                const float gx = (static_cast<float>(x0) + 2.0F) * invCell - 0.5F;
                const float gy = (static_cast<float>(y0) + 2.0F) * invCell - 0.5F;
                const int i0 = clampi(static_cast<int>(std::floor(gx)), 0, f.w - 1);
                const int j0 = clampi(static_cast<int>(std::floor(gy)), 0, f.h - 1);
                const int i1 = std::min(i0 + 1, f.w - 1), j1 = std::min(j0 + 1, f.h - 1);
                const float fx = std::clamp(gx - static_cast<float>(i0), 0.0F, 1.0F);
                const float fy = std::clamp(gy - static_cast<float>(j0), 0.0F, 1.0F);
                const size_t k00 = static_cast<size_t>(j0) * f.w + i0, k10 = static_cast<size_t>(j0) * f.w + i1;
                const size_t k01 = static_cast<size_t>(j1) * f.w + i0, k11 = static_cast<size_t>(j1) * f.w + i1;
                auto lerp2 = [&](const std::vector<float>& v) {
                    const float a = v[k00] + (v[k10] - v[k00]) * fx;
                    const float b = v[k01] + (v[k11] - v[k01]) * fx;
                    return a + (b - a) * fy;
                };
                const float cvx[5] = {lerp2(f.dx), f.dx[k00], f.dx[k10], f.dx[k01], f.dx[k11]};
                const float cvy[5] = {lerp2(f.dy), f.dy[k00], f.dy[k10], f.dy[k01], f.dy[k11]};
                const float ccost[5] = {lerp2(f.cost), f.cost[k00], f.cost[k10], f.cost[k01], f.cost[k11]};
                // the same pixels in both frames and no motion here (menus, HUD, still scenes): plain copy
                bool still = true;
                for (int c = 0; c < 5 && still; c++)
                    still = cvx[c] == 0.0F && cvy[c] == 0.0F;
                const size_t rowBytes = static_cast<size_t>(x1 - x0) * 4;
                for (int y = y0; y < y1 && still; y++)
                    still = std::memcmp(prev + (static_cast<size_t>(y) * prevStride + x0) * 4,
                                        cur + (static_cast<size_t>(y) * curStride + x0) * 4, rowBytes) == 0;
                if (still) {
                    for (int y = y0; y < y1; y++) {
                        uint8_t* out = dst + (static_cast<size_t>(y) * dstStride + x0) * 4;
                        std::memcpy(out, cur + (static_cast<size_t>(y) * curStride + x0) * 4, rowBytes);
                        for (size_t k = 3; k < rowBytes; k += 4) out[k] = 255;
                    }
                    continue;
                }
                int ax = 0, ay = 0, bx = 0, by = 0, pick = 0, bestErr = 1 << 30;
                int tried[5][4];
                for (int c = 0; c < 5; c++) {
                    const int cax = static_cast<int>(std::lround(-t * cvx[c]));
                    const int cay = static_cast<int>(std::lround(-t * cvy[c]));
                    const int cbx = static_cast<int>(std::lround((1.0F - t) * cvx[c]));
                    const int cby = static_cast<int>(std::lround((1.0F - t) * cvy[c]));
                    tried[c][0] = cax;
                    tried[c][1] = cay;
                    tried[c][2] = cbx;
                    tried[c][3] = cby;
                    bool seen = false; // neighbouring cells mostly round to the same samples
                    for (int k = 0; k < c && !seen; k++)
                        seen = std::memcmp(tried[k], tried[c], sizeof(tried[c])) == 0;
                    if (seen)
                        continue;
                    // checkerboard half of the tile is enough to rank the candidates
                    int err = 0;
                    const bool inside = x1 - x0 == 4 && x0 + std::min(cax, cbx) >= 0 && x0 + 3 + std::max(cax, cbx) < width;
                    for (int y = y0; y < y1; y++) {
                        const uint8_t* pa = prev + static_cast<size_t>(clampi(y + cay, 0, height - 1)) * prevStride * 4;
                        const uint8_t* pb = cur + static_cast<size_t>(clampi(y + cby, 0, height - 1)) * curStride * 4;
                        if (inside) { // the same sum without edge clamps
                            const uint8_t* qa = pa + (x0 + cax + ((y - y0) & 1)) * 4 + 1;
                            const uint8_t* qb = pb + (x0 + cbx + ((y - y0) & 1)) * 4 + 1;
                            err += std::abs(qa[0] - qb[0]) + std::abs(qa[8] - qb[8]);
                            continue;
                        }
                        for (int x = x0 + ((y - y0) & 1); x < x1; x += 2) {
                            err += std::abs(static_cast<int>(pa[clampi(x + cax, 0, width - 1) * 4 + 1]) -
                                            static_cast<int>(pb[clampi(x + cbx, 0, width - 1) * 4 + 1]));
                        }
                    }
                    if (err < bestErr) {
                        bestErr = err;
                        pick = c;
                        ax = cax;
                        ay = cay;
                        bx = cbx;
                        by = cby;
                    }
                    if (bestErr <= 24)
                        break; // the blended vector already matches (smooth motion): done
                }
                const float cost = ccost[pick];
                const int fullX = bx - ax, fullY = by - ay; // whole prev -> cur motion of the tile
                const bool moving = fullX != 0 || fullY != 0;
                // reliability of the vector (same curve as the GPU warp): 256 = trust it
                const bool inside = x1 - x0 == 4 && x0 + std::min({ax, bx, fullX}) >= 0 &&
                                    x0 + 3 + std::max({ax, bx, fullX}) < width;
                const int vecConf = clampi(static_cast<int>((1.0F - (cost - 0.05F) * 8.0F) * 256.0F), 0, 256);
                const Px4 wts = Px4{} + static_cast<int16_t>(wt), conf = Px4{} + static_cast<int16_t>(vecConf);
                for (int y = y0; y < y1; y++) {
                    const uint8_t* pa = prev + static_cast<size_t>(clampi(y + ay, 0, height - 1)) * prevStride * 4;
                    const uint8_t* pb = cur + static_cast<size_t>(clampi(y + by, 0, height - 1)) * curStride * 4;
                    const uint8_t* praw = nearPrev ? prev + static_cast<size_t>(y) * prevStride * 4
                                                   : cur + static_cast<size_t>(y) * curStride * 4;
                    uint8_t* out = dst + static_cast<size_t>(y) * dstStride * 4;
                    const uint8_t* sp = prev + static_cast<size_t>(y) * prevStride * 4;
                    const uint8_t* sc = cur + static_cast<size_t>(y) * curStride * 4;
                    const uint8_t* fw = cur + static_cast<size_t>(clampi(y + fullY, 0, height - 1)) * curStride * 4;
                    if (inside) { // four pixels at once: the scalar loop below without edge clamps
                        const Px4 a = load4(pa + (x0 + ax) * 4), b = load4(pb + (x0 + bx) * 4);
                        const Px4 r = load4(praw + x0 * 4), near = nearPrev ? a : b;
                        const Px4 match = clamp256(int16_t{256} - (abs4(green4(a) - green4(b)) - int16_t{20}) * int16_t{4});
                        const Px4 blend = a + scale4(b - a, wts);
                        const Px4 warped = near + scale4(blend - near, match);
                        Px4 res = r + scale4(warped - r, conf);
                        if (moving) {
                            const Px4 p0 = load4(sp + x0 * 4), c0 = load4(sc + x0 * 4);
                            const Px4 g0 = green4(p0);
                            const Px4 e = abs4(g0 - green4(c0));
                            const Px4 moved = abs4(g0 - green4(load4(fw + (x0 + fullX) * 4)));
                            const Px4 fixed = (e < int16_t{6}) & (moved > e + int16_t{32});
                            res = fixed != int16_t{0} ? p0 + scale4(c0 - p0, wts) : res;
                        }
                        Bytes16 px = __builtin_convertvector(res, Bytes16);
                        px |= Bytes16{0, 0, 0, 255, 0, 0, 0, 255, 0, 0, 0, 255, 0, 0, 0, 255};
                        std::memcpy(out + x0 * 4, &px, sizeof(px));
                        continue;
                    }
                    for (int x = x0; x < x1; x++) {
                        if (moving) {
                            // static pixels (HUD, crosshair, text): the same in both frames
                            // here, while their content did not move along with the tile
                            const int e = std::abs(static_cast<int>(sp[x * 4 + 1]) - static_cast<int>(sc[x * 4 + 1]));
                            const int moved = std::abs(static_cast<int>(sp[x * 4 + 1]) -
                                                       static_cast<int>(fw[clampi(x + fullX, 0, width - 1) * 4 + 1]));
                            if (e < 6 && moved > e + 32) {
                                for (int ch = 0; ch < 3; ch++)
                                    out[x * 4 + ch] = static_cast<uint8_t>(
                                        sp[x * 4 + ch] + (((sc[x * 4 + ch] - sp[x * 4 + ch]) * wt) >> 8));
                                out[x * 4 + 3] = 255;
                                continue;
                            }
                        }
                        const uint8_t* a = pa + clampi(x + ax, 0, width - 1) * 4;
                        const uint8_t* b = pb + clampi(x + bx, 0, width - 1) * 4;
                        const uint8_t* r = praw + x * 4;
                        // agreement of the two motion-compensated samples (green ~ luma)
                        const int d = std::abs(static_cast<int>(a[1]) - static_cast<int>(b[1]));
                        const int match = clampi(256 - (d - 20) * 4, 0, 256);
                        const uint8_t* near = nearPrev ? a : b;
                        for (int ch = 0; ch < 3; ch++) {
                            const int blend = a[ch] + (((b[ch] - a[ch]) * wt) >> 8);
                            const int warped = near[ch] + (((blend - near[ch]) * match) >> 8);
                            out[x * 4 + ch] = static_cast<uint8_t>(r[ch] + (((warped - r[ch]) * vecConf) >> 8));
                        }
                        out[x * 4 + 3] = 255;
                    }
                }
            }
        }
    });
}

void copy(const uint8_t* src, int srcStride, int width, int height, uint8_t* dst, int dstStride,
          Pool& pool) {
    pool.run(height, [&](int y0, int y1) {
        for (int y = y0; y < y1; y++) {
            std::memcpy(dst + static_cast<size_t>(y) * dstStride * 4,
                        src + static_cast<size_t>(y) * srcStride * 4, static_cast<size_t>(width) * 4);
        }
    });
}

uint16_t toHalf(float f) {
    uint32_t x;
    std::memcpy(&x, &f, 4);
    const uint32_t sign = (x >> 16) & 0x8000U;
    int32_t exp = static_cast<int32_t>((x >> 23) & 0xFF) - 127 + 15;
    uint32_t mant = x & 0x7FFFFFU;
    if (exp <= 0) {
        if (exp < -10)
            return static_cast<uint16_t>(sign);
        mant |= 0x800000U;
        const uint32_t shift = static_cast<uint32_t>(14 - exp);
        uint32_t h = mant >> shift;
        if ((mant >> (shift - 1)) & 1U)
            h++;
        return static_cast<uint16_t>(sign | h);
    }
    if (exp >= 31)
        return static_cast<uint16_t>(sign | 0x7C00U); // inf (values here never get that large)
    uint32_t h = (static_cast<uint32_t>(exp) << 10) | (mant >> 13);
    if (mant & 0x1000U)
        h++; // round
    return static_cast<uint16_t>(sign | h);
}

} // namespace fg::cpu
