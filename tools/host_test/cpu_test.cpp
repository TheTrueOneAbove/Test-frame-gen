// SPDX-License-Identifier: GPL-3.0-or-later
// Host test for the CPU frame generator (cpuframe.cpp): synthetic scenes with
// known motion at a phone-like capture size; checks the recovered motion,
// the quality of the generated in-between frame against the analytic ground
// truth (vs. a 50% blend and repeating the frame), and the time it takes.
#include "../../app/src/main/cpp/engine/cpuframe.hpp"
#include "../../app/src/main/cpp/engine/framestats.hpp"
#include "../../app/src/main/cpp/engine/interval.hpp"
#include "../../app/src/main/cpp/engine/latepause.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

using namespace fg;

namespace {

int W = 1520;
int H = 704;

struct Scene {
    float bgVx, bgVy, sqVx, sqVy, sqX0, sqY0, sqSize;
};

float lattice(int x, int y, int seed) {
    uint32_t h = static_cast<uint32_t>(x) * 374761393U + static_cast<uint32_t>(y) * 668265263U +
                 static_cast<uint32_t>(seed) * 2246822519U;
    h = (h ^ (h >> 13)) * 1274126177U;
    h ^= h >> 16;
    return static_cast<float>(h & 0xFFFF) / 65535.0F;
}

float valueNoise(float x, float y, float cell, int seed) {
    const float fx = x / cell, fy = y / cell;
    const int ix = static_cast<int>(std::floor(fx)), iy = static_cast<int>(std::floor(fy));
    float tx = fx - static_cast<float>(ix), ty = fy - static_cast<float>(iy);
    tx = tx * tx * (3.0F - 2.0F * tx);
    ty = ty * ty * (3.0F - 2.0F * ty);
    const float a = lattice(ix, iy, seed), b = lattice(ix + 1, iy, seed);
    const float c = lattice(ix, iy + 1, seed), d = lattice(ix + 1, iy + 1, seed);
    return (a + (b - a) * tx) + ((c + (d - c) * tx) - (a + (b - a) * tx)) * ty;
}

std::vector<uint8_t> render(const Scene& s, float time) {
    std::vector<uint8_t> img(static_cast<size_t>(W) * H * 4);
    const float bx = s.bgVx * time, by = s.bgVy * time;
    const float sx = s.sqX0 + s.sqVx * time, sy = s.sqY0 + s.sqVy * time;
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            const float fx = static_cast<float>(x) + 0.5F, fy = static_cast<float>(y) + 0.5F;
            const bool in = fx >= sx && fx < sx + s.sqSize && fy >= sy && fy < sy + s.sqSize;
            for (int c = 0; c < 3; c++) {
                const float u = in ? fx - sx : fx - bx, v = in ? fy - sy : fy - by;
                const float val = in ? 0.1F + 0.5F * valueNoise(u, v, 13.0F, 30 + c) + 0.35F * valueNoise(u, v, 5.0F, 40 + c)
                                     : 0.15F + 0.4F * valueNoise(u, v, 23.0F, 10 + c) + 0.3F * valueNoise(u, v, 9.0F, 20 + c);
                img[(static_cast<size_t>(y) * W + x) * 4 + c] =
                    static_cast<uint8_t>(std::lround(std::clamp(val, 0.0F, 1.0F) * 255.0F));
            }
            img[(static_cast<size_t>(y) * W + x) * 4 + 3] = 255;
        }
    }
    return img;
}

double psnr(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, int border) {
    double se = 0;
    size_t n = 0;
    for (int y = border; y < H - border; y++)
        for (int x = border; x < W - border; x++)
            for (int c = 0; c < 3; c++) {
                const double d = double(a[(static_cast<size_t>(y) * W + x) * 4 + c]) -
                                 double(b[(static_cast<size_t>(y) * W + x) * 4 + c]);
                se += d * d;
                n++;
            }
    return 10.0 * std::log10(255.0 * 255.0 / std::max(se / double(n), 1e-9));
}

double ms(std::chrono::steady_clock::duration d) {
    return std::chrono::duration<double, std::milli>(d).count();
}

} // namespace

int main() {
    // frame interval: one hitch is ignored, a real slowdown (120 fps menu, 15 fps world) is followed
    FrameInterval iv;
    for (int i = 0; i < 50; i++) iv.add(8.3e6);
    iv.add(66e6);
    const bool hitch = iv.ns < 9e6;
    iv.add(8.3e6);
    for (int i = 0; i < 4; i++) iv.add(66e6);
    const bool slow = iv.ns > 60e6;
    for (int i = 0; i < 60; i++) iv.add(8.3e6);
    if (!hitch || !slow || iv.ns > 9e6) {
        std::printf("FAIL: frame interval (hitch %d, slow %d, back %.1f ms)\n", hitch, slow, iv.ns / 1e6);
        return 1;
    }

    // LSFG pause: 10 s, doubling to 60 s while it is needed again within 20 s of the last one's end
    {
        using namespace std::chrono_literals;
        LatePause p;
        const auto t0 = LatePause::Time{} + 1h;
        const auto expect = [&](const char* what, LatePause::Time now, std::chrono::seconds want) {
            p.start(now);
            if (p.until == now + want && p.active(now) && !p.active(p.until)) return true;
            std::printf("FAIL: LSFG pause %s: %d s, want %d\n", what, static_cast<int>(p.length.count()),
                        static_cast<int>(want.count()));
            return false;
        };
        if (p.active(t0) || !expect("first", t0, 10s) || !expect("again at the end", p.until, 20s) ||
            !expect("again just inside 20 s", p.until + 19999ms, 40s) || !expect("capped", p.until, 60s) ||
            !expect("stays capped", p.until, 60s) || !expect("after 20 s quiet", p.until + 20s, 10s) ||
            !expect("timeout during a pause", p.until - 5s, 20s))
            return 1;
        p.until = {}; // settings changed
        if (p.active(t0) || !expect("after a reset", t0, 10s)) return 1;
    }

    // half-float round trip sanity
    const float probe[] = {0.0F, 1.0F, -2.5F, 0.125F, 3.0e-5F, 100.75F};
    for (float f : probe) {
        const uint16_t h = cpu::toHalf(f);
        const int e = (h >> 10) & 0x1F;
        const float m = static_cast<float>(h & 0x3FF);
        const float back = (h & 0x8000 ? -1.0F : 1.0F) *
                           (e == 0 ? m / 1024.0F * std::ldexp(1.0F, -14) : (1.0F + m / 1024.0F) * std::ldexp(1.0F, e - 15));
        if (std::fabs(back - f) > std::fabs(f) * 0.002F + 1e-6F) {
            std::printf("FAIL: toHalf(%g) -> %g\n", f, back);
            return 1;
        }
    }

    cpu::Pool pool(3);
    const Scene scenes[] = {
        {2.0F, 1.0F, 30.0F, 9.0F, 400.0F, 250.0F, 240.0F},     // moderate motion
        {-6.0F, 3.0F, 56.0F, -18.0F, 300.0F, 380.0F, 260.0F},  // fast object + panning background
    };
    bool ok = true;
    for (int si = 0; si < 2; si++) {
        const Scene& s = scenes[si];
        std::printf("--- scenario %d: square v=(%.0f,%.0f) background v=(%.0f,%.0f) at %dx%d, %d threads\n", si,
                    s.sqVx, s.sqVy, s.bgVx, s.bgVy, W, H, pool.threads());
        const auto f0 = render(s, 0.0F), f1 = render(s, 1.0F), f2 = render(s, 2.0F), gt = render(s, 1.5F);
        cpu::MotionEstimator me;
        me.setup(W, H, 16);
        me.push(f0.data(), W, pool);
        me.push(f1.data(), W, pool);
        me.estimate(pool); // temporal candidate for the next pair
        double tPush = 0, tEst = 0, tWarp = 0;
        std::vector<uint8_t> mid(f1.size());
        const int reps = 10;
        for (int r = 0; r < reps; r++) {
            auto a = std::chrono::steady_clock::now();
            me.push(r % 2 == 0 ? f2.data() : f1.data(), W, pool);
            auto b = std::chrono::steady_clock::now();
            me.estimate(pool);
            auto c = std::chrono::steady_clock::now();
            tPush += ms(b - a);
            tEst += ms(c - b);
        }
        // final state: pair (f1 -> f2)
        me.push(f1.data(), W, pool);
        me.push(f2.data(), W, pool);
        me.estimate(pool);
        for (int r = 0; r < reps; r++) {
            auto a = std::chrono::steady_clock::now();
            cpu::warp(f1.data(), W, f2.data(), W, W, H, me.field(), 0.5F, mid.data(), W, pool);
            tWarp += ms(std::chrono::steady_clock::now() - a);
        }

        // motion at the square centre and on the background
        const cpu::Field& f = me.field();
        auto at = [&](float px, float py, float& vx, float& vy) {
            const int i = std::clamp(static_cast<int>(px / f.cell), 0, f.w - 1);
            const int j = std::clamp(static_cast<int>(py / f.cell), 0, f.h - 1);
            vx = f.dx[static_cast<size_t>(j) * f.w + i];
            vy = f.dy[static_cast<size_t>(j) * f.w + i];
        };
        float sqx, sqy, bgx, bgy;
        at(s.sqX0 + s.sqVx * 1.5F + s.sqSize / 2, s.sqY0 + s.sqVy * 1.5F + s.sqSize / 2, sqx, sqy);
        at(60.0F, 60.0F, bgx, bgy);
        std::printf("square vector (%.1f, %.1f) expected (%.0f, %.0f); background (%.1f, %.1f) expected (%.0f, %.0f)\n",
                    sqx, sqy, s.sqVx, s.sqVy, bgx, bgy, s.bgVx, s.bgVy);
        const bool vecOk = std::fabs(sqx - s.sqVx) <= 2.5F && std::fabs(sqy - s.sqVy) <= 2.5F &&
                           std::fabs(bgx - s.bgVx) <= 2.5F && std::fabs(bgy - s.bgVy) <= 2.5F;

        std::vector<uint8_t> blend(f1.size());
        for (size_t i = 0; i < blend.size(); i++)
            blend[i] = static_cast<uint8_t>((int(f1[i]) + int(f2[i]) + 1) / 2);
        const double pI = psnr(mid, gt, 16), pB = psnr(blend, gt, 16), pR = psnr(f1, gt, 16);
        std::printf("PSNR vs ground truth: CPU interpolated %.2f dB | 50%% blend %.2f dB | repeat %.2f dB\n", pI, pB, pR);
        std::printf("time per real frame: pyramid %.2f ms + motion %.2f ms; per generated frame: warp %.2f ms\n",
                    tPush / reps, tEst / reps, tWarp / reps);
        const bool q = pI > pB + 3.0 && pI > pR + 3.0;
        if (!vecOk || !q) {
            std::printf("FAIL (vectors %s, quality %s)\n", vecOk ? "ok" : "wrong", q ? "ok" : "too low");
            ok = false;
        }
    }
    {
        // 990 frames at 60 fps, 10 at 20 fps; a still screen must not count
        fg::FrameStats f;
        for (int i = 0; i < 990; i++) f.add(1000.0 / 60);
        for (int i = 0; i < 10; i++) f.add(50.0);
        f.add(5000.0);
        std::printf("session stats: average %.1f fps (58.8), 1%% low %.1f fps (20)\n", f.average(), f.low1());
        ok = ok && std::fabs(f.average() - 58.8F) < 0.1F && std::fabs(f.low1() - 20.0F) < 0.2F &&
             fg::FrameStats{}.average() == 0.0F && fg::FrameStats{}.low1() == 0.0F;
    }
    std::printf(ok ? "CPU generator test PASSED\n" : "CPU generator test FAILED\n");
    return ok ? 0 : 1;
}
