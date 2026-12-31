#pragma once
// GPU room lamps, test builds only (build_flavor.h kKeptRoomsCheck): is what a relight keeps from its last draw what a full draw
// gives now? A sampled relight is drawn a second time, completely, into a target of its own; both are read back some frames later
// and compared texel for texel (docs/features/night-lighting/gpu-room-lamps.md). No game access (tools/kept_copy_test,
// tools/rt_lamps_test).
#include <d3d9.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <format>
#include <string>
#include <utility>
#include <vector>

namespace KeptCheck {

// ---- the comparison ----
enum Kind {
    kOutside, // of no room: room 0's compose or the game's map under them
    kKept,    // a room kept from its last draw
    kDrawn,   // a room drawn by this relight: two draws of the same inputs (the control)
    kRoom0Hi  // room 0's kept sharper floor
};
struct Area {
    Kind kind = kOutside;
    std::string what; // which room and map, for the log
    std::string note; // its last draw, and the inputs that differ from it
    int64_t texels = 0, differ = 0;
    double largest = 0; // in levels of 255
    int x = -1, y = -1; // the first texel that differs
    uint64_t kept = 0, full = 0;
};
// A map's areas and which one each texel belongs to; area 0 is what no room writes
struct Map {
    int w = 0, h = 0;
    bool partial = false;
    std::vector<uint16_t> owner;
    std::vector<Area> areas;
    void Begin(int w_, int h_) { w = w_, h = h_, owner.assign(static_cast<size_t>(w) * h, 0), areas.assign(1, Area{}); }
    // writes: y << 16 | x. In draw order: where two areas meet, the later one shows
    void Add(Area a, const std::vector<uint32_t>& writes) {
        const auto id = static_cast<uint16_t>(areas.size());
        areas.push_back(std::move(a));
        for (const uint32_t at : writes)
            if (const int x = static_cast<int>(at & 0xFFFFu), y = static_cast<int>(at >> 16); x < w && y < h) owner[static_cast<size_t>(y) * w + x] = id;
    }
    // One area alone, of `texels` texels: the others are the same in both targets
    void Whole(int w_, int h_, Area a, int64_t texels) {
        w = w_, h = h_, owner.clear(), a.texels = texels, areas.assign(1, std::move(a));
    }
};
inline float HalfToFloat(uint16_t v) {
    const int e = v >> 10 & 31, f = v & 1023;
    const float m = e == 31 ? (f ? NAN : INFINITY) : e ? std::ldexp(static_cast<float>(f + 1024), e - 25) : std::ldexp(static_cast<float>(f), -24);
    return v & 0x8000 ? -m : m;
}
// The largest channel difference of a texel, in levels (4 bytes: A8R8G8B8, 8 bytes: A16B16G16R16F)
inline double Levels(const uint8_t* a, const uint8_t* b, int bytes) {
    double d = 0;
    if (bytes == 4)
        for (int c = 0; c < 4; c++) d = std::max(d, static_cast<double>(std::abs(a[c] - b[c])));
    else
        for (int c = 0; c < 4; c++) {
            uint16_t p, q;
            std::memcpy(&p, a + 2 * c, 2), std::memcpy(&q, b + 2 * c, 2);
            const double v = p == q ? 0.0 : std::fabs(static_cast<double>(HalfToFloat(p)) - HalfToFloat(q)) * 255.0;
            d = std::max(d, std::isfinite(v) ? v : 1e9);
        }
    return d;
}
// kept: the relit map as it is shown; full: its full draw. Every bit counts
inline void Compare(Map& m, const uint8_t* kept, size_t keptPitch, const uint8_t* full, size_t fullPitch, int bytes) {
    for (const uint16_t o : m.owner) m.areas[o].texels++;
    for (int y = 0; y < m.h; y++) {
        const uint8_t *a = kept + keptPitch * y, *b = full + fullPitch * y;
        if (std::memcmp(a, b, static_cast<size_t>(m.w) * bytes) == 0) continue;
        for (int x = 0; x < m.w; x++, a += bytes, b += bytes) {
            if (std::memcmp(a, b, bytes) == 0) continue;
            Area& r = m.areas[m.owner.empty() ? 0 : m.owner[static_cast<size_t>(y) * m.w + x]];
            if (!r.differ++) r.x = x, r.y = y, std::memcpy(&r.kept, a, bytes), std::memcpy(&r.full, b, bytes);
            r.largest = std::max(r.largest, Levels(a, b, bytes));
        }
    }
}

// ---- the counts ----
struct Sum {
    int64_t texels = 0, differ = 0; // (32 bits are too few for the texels of a long session)
    long areas = 0, areasDiffer = 0;
    double largest = 0;
    void Add(const Area& a) {
        areas++, areasDiffer += a.differ ? 1 : 0, texels += a.texels, differ += a.differ;
        largest = std::max(largest, a.largest);
    }
};
struct Totals {
    long maps = 0, partial = 0, lost = 0; // lost: sampled, not compared (a draw or a target failed, or a device reset came first)
    long cubes = 0;                       // lamps' shadow cubes rendered for the second draws alone
    Sum kind[4];
    void Add(const Map& m) {
        if (m.areas.empty()) return;
        if (m.areas[0].kind == kOutside) maps++, partial += m.partial ? 1 : 0;
        for (const Area& a : m.areas) kind[a.kind].Add(a);
    }
    std::string Line() const {
        const Sum &k = kind[kKept], &d = kind[kDrawn], &o = kind[kOutside], &h = kind[kRoom0Hi];
        return std::format("{} maps drawn again in full ({} partial relights), {} kept rooms, {} texels: {} differ in {} rooms, largest {:.2f}/255; room 0's kept sharper "
                           "floor {} times, {} texels: {} differ in {}, largest {:.2f}/255; control: {} rooms drawn twice, {} of {} texels differ; of no room {} of {}; "
                           "{} not compared, {} shadow cubes rendered for it",
                           maps, partial, k.areas, k.texels, k.differ, k.areasDiffer, k.largest, h.areas, h.texels, h.differ, h.areasDiffer, h.largest, d.areas, d.differ,
                           d.texels, o.differ, o.texels, lost, cubes);
    }
};
inline std::string Describe(const Area& a) {
    return std::format("{}: {} of {} texels ({:.2f}%) differ from a full draw, largest {:.2f}/255, the first at ({}, {}): kept {:X}, drawn {:X}; {}", a.what, a.differ, a.texels,
                       a.texels ? 100.0 * static_cast<double>(a.differ) / static_cast<double>(a.texels) : 0.0, a.largest, a.x, a.y, a.kept, a.full, a.note);
}

// ---- which relights ----
// One of 5 to 11 that keep something (8 on average: a fixed step would meet the same map of a story's eight every time), and at
// most one a second
struct Sampler {
    uint32_t left = 8, last = 0, rng = 0x9E3779B9u;
    bool any = false;
    bool Take(uint32_t now) {
        if (left) left--;
        if (left || (any && now - last < 1000)) return false;
        rng = rng * 1664525u + 1013904223u;
        left = 5 + (rng >> 16) % 7, last = now, any = true;
        return true;
    }
};

// ---- the two targets and their delayed readback ----
class Job {
  public:
    bool Busy() const { return state_ != kIdle; }
    bool Submitted() const { return state_ == kSubmitted || state_ == kReading; }
    IDirect3DTexture9* Kept() const { return t_[0]; }
    IDirect3DTexture9* Full() const { return t_[1]; }
    // (no destructor: a static one would run after the device is gone; ReleaseAll releases it)
    // Two w x h targets for the draws; Submit once both are drawn, Release to give up
    bool Make(IDirect3DDevice9* dev, int w, int h, D3DFORMAT f) {
        Release();
        bytes_ = f == D3DFMT_A8R8G8B8 ? 4 : f == D3DFMT_A16B16G16R16F ? 8 : 0;
        if (!bytes_) return false;
        for (auto*& t : t_)
            if (FAILED(dev->CreateTexture(w, h, 1, D3DUSAGE_RENDERTARGET, f, D3DPOOL_DEFAULT, &t, nullptr)) || !t) return t = nullptr, Release(), false;
        format_ = f, state_ = kMade;
        return true;
    }
    void Submit(IDirect3DDevice9* dev, Map m, uint32_t now) {
        map = std::move(m);
        if (FAILED(dev->CreateQuery(D3DQUERYTYPE_EVENT, &done_))) done_ = nullptr;
        if (done_) done_->Issue(D3DISSUE_END);
        state_ = kSubmitted, at_ = now, polls_ = 0;
    }
    // Once a frame. 1: compared (map), -1: given up, 0: nothing yet. The copies to system memory start once the GPU has passed
    // the draws and are locked some frames later, so the render thread does not wait for the GPU
    int Poll(IDirect3DDevice9* dev, uint32_t now) {
        if (state_ != kSubmitted && state_ != kReading) return 0;
        if (now - at_ > 10000) return Release(), -1;
        polls_++;
        if (state_ == kSubmitted) {
            BOOL passed = FALSE;
            const HRESULT hr = done_ ? done_->GetData(&passed, sizeof passed, 0) : polls_ > 4 ? S_OK : S_FALSE;
            if (FAILED(hr)) return Release(), -1;
            if (hr != S_OK) return 0;
            for (int i = 0; i < 2; i++) {
                IDirect3DSurface9* src = nullptr;
                const bool ok = SUCCEEDED(t_[i]->GetSurfaceLevel(0, &src)) && src &&
                                SUCCEEDED(dev->CreateOffscreenPlainSurface(map.w, map.h, format_, D3DPOOL_SYSTEMMEM, &sys_[i], nullptr)) && sys_[i] &&
                                SUCCEEDED(dev->GetRenderTargetData(src, sys_[i]));
                if (src) src->Release();
                if (!ok) return Release(), -1;
            }
            state_ = kReading, polls_ = 0;
            return 0;
        }
        if (polls_ < 3) return 0;
        D3DLOCKED_RECT r[2] = {};
        for (int i = 0; i < 2; i++) {
            HRESULT hr = sys_[i]->LockRect(&r[i], nullptr, D3DLOCK_READONLY | D3DLOCK_DONOTWAIT);
            if (FAILED(hr) && hr != D3DERR_WASSTILLDRAWING) hr = sys_[i]->LockRect(&r[i], nullptr, D3DLOCK_READONLY); // (the flag refused)
            if (SUCCEEDED(hr)) continue;
            if (i) sys_[0]->UnlockRect();
            return hr == D3DERR_WASSTILLDRAWING ? 0 : (Release(), -1);
        }
        Compare(map, static_cast<const uint8_t*>(r[0].pBits), static_cast<size_t>(r[0].Pitch), static_cast<const uint8_t*>(r[1].pBits), static_cast<size_t>(r[1].Pitch), bytes_);
        for (auto* s : sys_) s->UnlockRect();
        Release();
        return 1;
    }
    void Release() {
        for (auto*& t : t_)
            if (t) t->Release(), t = nullptr;
        for (auto*& s : sys_)
            if (s) s->Release(), s = nullptr;
        if (done_) done_->Release(), done_ = nullptr;
        state_ = kIdle;
    }
    Map map; // (after Poll gave 1: with its counts)

  private:
    enum State { kIdle, kMade, kSubmitted, kReading } state_ = kIdle;
    IDirect3DTexture9* t_[2] = {};
    IDirect3DSurface9* sys_[2] = {};
    IDirect3DQuery9* done_ = nullptr;
    D3DFORMAT format_ = D3DFMT_UNKNOWN;
    int bytes_ = 0, polls_ = 0;
    uint32_t at_ = 0;
};

// ---- both checks and their log ----
struct Checker {
    Job map, hi; // a relit map with its kept rooms; room 0's kept sharper floor
    Sampler mapTurn, hiTurn;
    Totals now, all; // since the last summary line, since the start
    int lines = 0, otherLines = 0; // (differing areas logged one by one: the first 20 kept ones, the first 10 of the control and of no room)
    double ms = 0; // (TakeMs) CPU time of the check inside the relights' own calls
    double TakeMs() { return std::exchange(ms, 0.0); }
    void Lost() { now.lost++, all.lost++; }
    // Once a frame: the jobs read back meanwhile; log(text) for each differing area, the first ones
    template <class Log> void Poll(IDirect3DDevice9* dev, uint32_t tick, Log&& log) {
        for (Job* j : {&map, &hi}) {
            const int r = j->Poll(dev, tick);
            if (r < 0) Lost();
            if (r <= 0) continue;
            now.Add(j->map), all.Add(j->map);
            for (const Area& a : j->map.areas)
                if (int& n = a.kind == kKept || a.kind == kRoom0Hi ? lines : otherLines; a.differ && n < (&n == &lines ? 20 : 10)) n++, log(Describe(a));
        }
    }
    void Release() {
        for (Job* j : {&map, &hi})
            if (j->Busy()) j->Release(), Lost();
    }
};

// ---- the inputs of a draw, to name those that changed since ----
struct Hash {
    uint64_t h = 1469598103934665603ull;
    Hash& Mix(const void* p, size_t n) {
        const auto* b = static_cast<const uint8_t*>(p);
        for (; n >= 8; n -= 8, b += 8) {
            uint64_t v;
            std::memcpy(&v, b, 8);
            h = (h ^ v) * 1099511628211ull, h ^= h >> 29;
        }
        for (; n; n--, b++) h = (h ^ *b) * 1099511628211ull;
        return *this;
    }
    template <class T> Hash& Of(const T& v) { return Mix(&v, sizeof v); }
    template <class T> Hash& All(const std::vector<T>& v) { return Of(v.size()).Mix(v.data(), v.size() * sizeof(T)); }
};
template <size_t N> std::string Changed(const uint64_t (&was)[N], const uint64_t (&now)[N], const char* const (&names)[N]) {
    std::string s;
    for (size_t i = 0; i < N; i++)
        if (was[i] != now[i]) s += (s.empty() ? "" : ", ") + std::string(names[i]);
    return s.empty() ? "none of the inputs recorded" : s;
}

} // namespace KeptCheck
