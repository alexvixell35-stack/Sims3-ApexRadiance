// Learned foliage places (FoliageVertexLamps::EyeAnchors): places known by their exact bits skip the cell's list, and every
// answer stays the one of the walk, bit for bit. The old class is copied below as the reference. With an argument: how
// long a frame of a still camera takes in a dense bed.
#include "foliage_vertex_lamps.h"
#include <chrono>
#include <cstdio>
#include <cstring>
#include <random>

namespace {
int g_checks = 0, g_failures = 0;
void Check(bool ok, const char* what) {
    g_checks++;
    if (!ok) g_failures++, std::printf("FAIL: %s\n", what);
}

class Walk { // EyeAnchors before the change
public:
    static constexpr float kCell = 2.0f, kMatch = 2.5f, kAgree = 0.3f;
    static constexpr size_t kMax = 60000;
    void Learn(uint32_t mesh, float scale, const float w[3]) {
        auto& v = m_cells[Cell(w)];
        for (Anchor& a : v)
            if (a.mesh == mesh && std::fabs(a.scale - scale) < 1e-3f && Dist2(a.pos, w) < 0.05f * 0.05f) return;
        if (m_count >= kMax) m_cells.clear(), m_count = 0;
        m_cells[Cell(w)].push_back({mesh, scale, {w[0], w[1], w[2]}});
        m_count++;
    }
    bool Offset(uint32_t mesh, const float* scales, const float (*rel)[3], int n, const float eye[3], float out[3]) const {
        float d[9][3];
        int found = 0;
        for (int i = 0; i < n && i < 9; i++) {
            const float w[3] = {rel[i][0] + eye[0], rel[i][1] + eye[1], rel[i][2] + eye[2]};
            const int cx = CellOf(w[0]), cy = CellOf(w[1]), cz = CellOf(w[2]);
            float best = kMatch * kMatch;
            const Anchor* hit = nullptr;
            for (int x = -1; x <= 1; x++)
                for (int y = -1; y <= 1; y++)
                    for (int z = -1; z <= 1; z++) {
                        const auto it = m_cells.find(Key(cx + x, cy + y, cz + z));
                        if (it == m_cells.end()) continue;
                        for (const Anchor& a : it->second) {
                            if (a.mesh != mesh || std::fabs(a.scale - scales[i]) > 1e-3f) continue;
                            const float q = Dist2(a.pos, w);
                            if (q < best) best = q, hit = &a;
                        }
                    }
            if (!hit) continue;
            for (int k = 0; k < 3; k++) d[found][k] = hit->pos[k] - w[k];
            found++;
        }
        if (!found) return false;
        for (int k = 0; k < 3; k++) {
            float s[9];
            for (int i = 0; i < found; i++) s[i] = d[i][k];
            std::nth_element(s, s + found / 2, s + found);
            out[k] = s[found / 2];
        }
        for (int i = 0; i < found; i++)
            for (int k = 0; k < 3; k++)
                if (std::fabs(d[i][k] - out[k]) > kAgree) return false;
        return true;
    }
    size_t Count() const { return m_count; }

private:
    struct Anchor {
        uint32_t mesh;
        float scale;
        float pos[3];
    };
    static float Dist2(const float* a, const float* b) {
        const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
        return x * x + y * y + z * z;
    }
    static int CellOf(float v) { return static_cast<int>(std::floor(v / kCell)); }
    static uint64_t Key(int x, int y, int z) {
        return (static_cast<uint64_t>(static_cast<uint32_t>(x) & 0x1FFFFF) << 42) | (static_cast<uint64_t>(static_cast<uint32_t>(y) & 0x1FFFFF) << 21) |
               (static_cast<uint64_t>(static_cast<uint32_t>(z) & 0x1FFFFF));
    }
    static uint64_t Cell(const float* w) { return Key(CellOf(w[0]), CellOf(w[1]), CellOf(w[2])); }
    std::unordered_map<uint64_t, std::vector<Anchor>> m_cells;
    size_t m_count = 0;
};

struct Plant {
    uint32_t mesh;
    float scale, pos[3];
};

std::vector<Plant> Garden(std::mt19937& rng, int plants, int meshes, float width) {
    std::uniform_real_distribution<float> at(-width, width), high(0.0f, 6.0f);
    std::vector<uint32_t> ids(meshes);
    for (auto& m : ids) m = rng();
    if (meshes > 2) ids[0] = 0, ids[1] = 0xFFFFFFFFu;
    std::vector<Plant> g(plants);
    for (auto& p : g) p = {ids[rng() % meshes], 0.8f + 0.1f * static_cast<float>(rng() % 5), {at(rng) + 900.0f, high(rng) + 40.0f, at(rng) - 700.0f}};
    return g;
}

template <class T> double Time(T& a, const std::vector<Plant>& g, int rounds) {
    const auto t0 = std::chrono::steady_clock::now();
    for (int r = 0; r < rounds; r++)
        for (const Plant& p : g) a.Learn(p.mesh, p.scale, p.pos);
    return std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count() / (static_cast<double>(rounds) * static_cast<double>(g.size()));
}
} // namespace

int main(int argc, char**) {
    std::mt19937 rng(1231);
    size_t asked = 0, answered = 0;
    bool same = true, counts = true;
    for (int town = 0; town < 60; town++) {
        const auto g = Garden(rng, 200 + static_cast<int>(rng() % 3000), 1 + static_cast<int>(rng() % 40), 10.0f + static_cast<float>(rng() % 60));
        Walk before;
        FoliageVertexLamps::EyeAnchors after;
        std::uniform_real_distribution<float> small(-0.06f, 0.06f), drift(-2.6f, 2.6f);
        for (int pass = 0; pass < 3; pass++)
            for (const Plant& p : g) {
                const float w[3] = {p.pos[0] + small(rng), p.pos[1], p.pos[2] + small(rng)};
                for (int frame = 0; frame < 3; frame++) before.Learn(p.mesh, p.scale, w), after.Learn(p.mesh, p.scale, w);
                counts &= before.Count() == after.Count();
            }
        counts &= before.Count() == after.Count();
        for (int q = 0; q < 4000; q++) {
            const float eye[3] = {900.0f, 45.0f, -700.0f}, off[3] = {drift(rng), drift(rng) * 0.3f, drift(rng)};
            const Plant& first = g[rng() % g.size()];
            float rel[9][3], scales[9];
            int n = 0;
            for (size_t k = rng() % g.size(), left = 400; left && k < g.size() && n < 1 + q % 9; k++, left--) {
                if (g[k].mesh != first.mesh) continue;
                scales[n] = g[k].scale;
                for (int c = 0; c < 3; c++) rel[n][c] = g[k].pos[c] - eye[c] + off[c];
                n++;
            }
            float a[3] = {7.0f, 7.0f, 7.0f}, b[3] = {7.0f, 7.0f, 7.0f};
            const uint32_t mesh = q % 50 ? first.mesh : rng(); // now and then a mesh nobody learned
            const bool x = before.Offset(mesh, scales, rel, n, eye, a), y = after.Offset(mesh, scales, rel, n, eye, b);
            asked++, answered += x;
            same &= x == y && std::memcmp(a, b, sizeof(a)) == 0;
        }
    }
    Check(same, "every offset is the one of the walk, bit for bit");
    Check(counts, "as many places are learned");
    Check(answered > asked / 20 && answered < asked, "the questions have both answers");

    { // more places than the table holds, sent twice with the same bits, and places that differ in one value only
        const auto g = Garden(rng, 20000, 12, 60.0f);
        Walk before;
        FoliageVertexLamps::EyeAnchors after;
        bool alike = true;
        for (int pass = 0; pass < 3; pass++)
            for (const Plant& p : g)
                for (int k = 0; k < 4; k++) {
                    const float w[3] = {p.pos[0], p.pos[1] * (k == 1 ? -1.0f : 1.0f), k == 1 ? -0.0f : p.pos[2]};
                    const uint32_t mesh = k == 2 ? p.mesh ^ (rng() | 1u) : p.mesh;
                    const float scale = k == 3 ? p.scale + 0.01f : p.scale;
                    if (pass && k == 2) continue; // (a new mesh each time: once is enough to fill the table)
                    before.Learn(mesh, scale, w), after.Learn(mesh, scale, w);
                    alike &= before.Count() == after.Count();
                }
        const float eye[3] = {900.0f, 45.0f, -700.0f};
        for (const Plant& p : g) {
            const float rel[1][3] = {{p.pos[0] - eye[0] + 0.4f, p.pos[1] - eye[1], p.pos[2] - eye[2]}};
            float a[3] = {}, b[3] = {};
            const bool x = before.Offset(p.mesh, &p.scale, rel, 1, eye, a), y = after.Offset(p.mesh, &p.scale, rel, 1, eye, b);
            alike &= x == y && std::memcmp(a, b, sizeof a) == 0;
        }
        Check(alike, "a garden larger than the table, and places that differ in one value only");
    }

    Walk before; // over the limit both start over at the same place
    FoliageVertexLamps::EyeAnchors after;
    bool full = true;
    for (int i = 0; i < 130000; i++) {
        const float w[3] = {static_cast<float>(i % 400) * 0.5f, 0.0f, static_cast<float>(i / 400) * 0.5f};
        before.Learn(static_cast<uint32_t>(i % 7), 1.0f, w), after.Learn(static_cast<uint32_t>(i % 7), 1.0f, w);
        const float first[3] = {}; // the first place again and again: after a start over it has to be learned anew
        before.Learn(0, 1.0f, first), after.Learn(0, 1.0f, first);
        full &= before.Count() == after.Count();
    }
    Check(full && after.Count() < 60001, "the limit on learned places works as before");
    std::printf("Foliage places: %zu questions, %zu answered; %d checks, %d failures\n", asked, answered, g_checks, g_failures);
    if (argc > 1)
        for (int plants : {1000, 4000, 16000}) {
            const auto g = Garden(rng, plants, 10, 20.0f);
            Walk o;
            FoliageVertexLamps::EyeAnchors w;
            for (const Plant& p : g) o.Learn(p.mesh, p.scale, p.pos), w.Learn(p.mesh, p.scale, p.pos);
            std::printf("  %5d plants in the bed: %.0f ns a plant with the walk, %.0f ns by their bits\n", plants, Time(o, g, 20), Time(w, g, 20));
        }
    return g_failures ? 1 : 0;
}
