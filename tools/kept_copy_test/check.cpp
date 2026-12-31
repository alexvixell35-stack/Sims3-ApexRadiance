// Offline check of kept_copy.h: synthetic story maps relit step by step as RtOutdoorLamps and GpuRoomLamps::ComposeOver do it
// (game writes, rooms solved again, lamp edits, rooms gone and new, other rules, a new copy). After every relight the copy must be
// the one a full draw gives, pixel for pixel; the rooms drawn are counted against the rule before (any write or solve draws all).
// kept_check.h's comparison, which test builds run in game, reads the same maps: it must name the rooms kept with an input changed that
// their key misses (planted), all of them and no other.
#include "features/kept_check.h"
#include "features/kept_copy.h"
#include "features/phys_lamp_pick.h"
#include <algorithm>
#include <cstdio>
#include <map>
#include <random>
#include <vector>
static int g_failed = 0, g_checks = 0;
static void Check(bool ok, const char* what) {
    g_checks++;
    if (!ok) g_failed++, std::printf("FAILED: %s\n", what);
}
constexpr int kW = 32, kH = 24;
using Px = std::vector<uint64_t>;
static uint64_t Hash(uint64_t a, uint64_t b) {
    a = (a ^ b) * 1099511628211ull;
    return a ^ a >> 29;
}
struct Room {
    std::vector<uint32_t> writes; // y << 16 | x
    size_t restores = 0;          // the last of them: left as the game's
    uint64_t version = 0, lamps = 0, drawn = 0;
    uint64_t hidden = 0, hiddenDrawn = 0; // (planted) an input of the draw that the key misses
    uint64_t Key() const { return Hash(Hash(1469598103934665603ull, version), lamps) | 1; }
};
static size_t At(uint32_t w) { return static_cast<size_t>(w >> 16) * kW + (w & 0xFFFF); }
static void Draw(const Room& r, uint64_t rules, const Px& game, Px& out) {
    for (size_t i = 0; i < r.writes.size(); i++)
        out[At(r.writes[i])] = i + r.restores >= r.writes.size() ? game[At(r.writes[i])] : Hash(Hash(r.Key() + r.hidden * 1099511628211ull, rules), r.writes[i]);
}
static void Room0(uint64_t light, const Px& game, Px& out) {
    out = game;
    for (size_t i = 0; i < out.size(); i += 3) out[i] = Hash(light, i); // (its texels lie under the rooms' places too)
}
// what a run leaves out, to see that the comparison finds it
enum Skip { kNone, kNoRestores, kNoOverlap, kNoRules, kNoOut, kHidden };
struct Result {
    long relights = 0, wrong = 0, drawn = 0, drawnBefore = 0, keptAfterWrite = 0;
    long stale = 0, misnamed = 0; // planted stale rooms kept; relights whose check names other rooms than those
    KeptCheck::Totals check;
};
static Result Run(unsigned seed, int steps, Skip skip) {
    std::mt19937 rng(seed);
    const auto pick = [&](int n) { return static_cast<int>(rng() % static_cast<unsigned>(n)); };
    uint64_t versions = 0, rules = 1, light = 1;
    std::map<int, Room> rooms;
    const auto solve = [&](int id) {
        Room r;
        r.version = ++versions;
        // (its own cells of the map; now and then a few of its neighbour's)
        const int x0 = id % 4 * 8, y0 = id / 4 * 8, over = pick(8) == 0 ? 2 : 0;
        for (int y = 0; y < 8; y++)
            for (int x = 0; x < 8 + over; x++)
                if (x0 + x < kW && pick(5)) r.writes.push_back(static_cast<uint32_t>(y0 + y) << 16 | static_cast<uint32_t>(x0 + x));
        std::shuffle(r.writes.begin(), r.writes.end(), rng);
        r.restores = r.writes.size() / 8;
        rooms[id] = r;
    };
    for (int id = 0; id < 9; id++) solve(id);
    Px game(kW * kH), tex[2] = {Px(kW * kH), Px(kW * kH)};
    for (auto& v : game) v = rng();
    int out = 0;
    bool relit = false;
    KeptCopy::State cs;
    Result res;
    for (int s = 0; s < steps; s++) {
        bool wrote = false;
        const int what = pick(20);
        if (what < 11 || what >= 18)
            for (int i = pick(200); i >= 0; i--) game[rng() % game.size()] = rng(), wrote = true;
        if (what >= 9 && what < 14) solve(pick(12));
        if (what == 14 && !rooms.empty()) rooms.begin()->second.lamps++;
        if (what == 15 && rooms.size() > 3) rooms.erase(std::next(rooms.begin(), pick(static_cast<int>(rooms.size()))));
        if (what == 16) light++;
        if (what == 17) rules++;
        if (skip == kHidden && !rooms.empty() && pick(10) == 0) std::next(rooms.begin(), pick(static_cast<int>(rooms.size())))->second.hidden++;
        if (what == 18) out ^= 1; // (another copy: the state's says so)
        uint64_t set = 1469598103934665603ull;
        for (const auto& [id, r] : rooms) set = Hash(Hash(set, static_cast<uint64_t>(id)), r.version);
        const auto writes = [&] {
            std::vector<const std::vector<uint32_t>*> w;
            for (const auto& [id, r] : rooms) w.push_back(&r.writes);
            return w;
        };
        // the rule before: no write since, the same rooms
        const bool same = relit && !wrote && KeptCopy::Partial(cs, set, rules, &tex[out]);
        KeptCopy::State c = cs;
        if (skip == kNoRules) c.rules = rules;
        if (skip == kNoOut) c.out = &tex[out];
        if (skip == kNoOverlap) c.disjoint = true;
        const bool keep = relit && KeptCopy::Rooms(c, rules, &tex[out]);
        const Px before = tex[out];
        Room0(light, game, tex[out]);
        Px full = tex[out];
        KeptCheck::Map cm;
        cm.Begin(kW, kH);
        std::vector<char> stale(1, 0);
        for (auto& [id, r] : rooms) {
            Draw(r, rules, game, full);
            const bool unchanged = r.drawn == r.Key();
            KeptCheck::Area area;
            area.kind = keep && unchanged ? KeptCheck::kKept : KeptCheck::kDrawn;
            cm.Add(area, r.writes);
            stale.push_back(keep && unchanged && r.hidden != r.hiddenDrawn);
            r.hiddenDrawn = r.hidden;
            if (!(same && unchanged)) res.drawnBefore++;
            if (keep && unchanged) {
                for (const uint32_t w : r.writes) tex[out][At(w)] = before[At(w)];
                if (skip != kNoRestores)
                    for (size_t i = r.writes.size() - r.restores; i < r.writes.size(); i++) tex[out][At(r.writes[i])] = game[At(r.writes[i])];
                res.keptAfterWrite += wrote ? 1 : 0;
            } else
                Draw(r, rules, game, tex[out]), res.drawn++;
            r.drawn = r.Key();
        }
        cs.disjoint = PhysLampPick::WritesDisjoint(kW, kH, writes()), cs.set = set, cs.valid = true, cs.rules = rules, cs.out = &tex[out];
        relit = true;
        res.relights++;
        res.wrong += tex[out] != full;
        const auto bytes = [](const Px& p) { return reinterpret_cast<const uint8_t*>(p.data()); };
        KeptCheck::Compare(cm, bytes(tex[out]), kW * 8, bytes(full), kW * 8, 8);
        res.check.Add(cm);
        bool named = true;
        for (size_t i = 0; i < stale.size(); i++) res.stale += stale[i], named = named && (cm.areas[i].differ != 0) == (stale[i] != 0);
        res.misnamed += named ? 0 : 1;
        tex[out] = full; // (each step judged alone)
    }
    return res;
}
int main() {
    { // the rule itself
        KeptCopy::State c;
        int copy = 0, other = 0;
        Check(!KeptCopy::Rooms(c, 0, nullptr), "a copy never drawn holds nothing");
        c.valid = c.disjoint = true, c.set = 5, c.rules = 7, c.out = &copy;
        Check(KeptCopy::Partial(c, 5, 7, &copy), "a partial relight with the same rooms");
        Check(!KeptCopy::Partial(c, 6, 7, &copy), "no partial relight with other rooms");
        Check(KeptCopy::Rooms(c, 7, &copy), "rooms kept in a full relight");
        Check(!KeptCopy::Rooms(c, 8, &copy) && !KeptCopy::Rooms(c, 7, &other), "other rules, another copy: drawn");
        c.valid = false;
        Check(!KeptCopy::Rooms(c, 7, &copy), "a room not drawn: nothing kept");
    }
    Result sum;
    for (unsigned seed = 1; seed <= 40; seed++) {
        const Result r = Run(seed, 1000, kNone);
        sum.relights += r.relights, sum.wrong += r.wrong, sum.drawn += r.drawn, sum.drawnBefore += r.drawnBefore, sum.keptAfterWrite += r.keptAfterWrite;
    }
    std::printf("%ld relights, %ld differ from a full draw; rooms drawn %ld (the rule before: %ld), %ld kept through a write of the game's map\n", sum.relights, sum.wrong, sum.drawn,
                sum.drawnBefore, sum.keptAfterWrite);
    Check(sum.wrong == 0, "every relight is the full draw");
    Check(sum.keptAfterWrite > 0 && sum.drawn < sum.drawnBefore, "fewer rooms drawn than before");
    { // the check test builds run in game
        int64_t texels = 0, differ = 0;
        long rooms = 0, stale = 0, found = 0, misnamed = 0, control = 0;
        for (unsigned seed = 1; seed <= 10; seed++) {
            const Result r = Run(seed, 1000, kNone);
            rooms += r.check.kind[KeptCheck::kKept].areas, texels += r.check.kind[KeptCheck::kKept].texels;
            for (const KeptCheck::Sum& s : r.check.kind) differ += s.differ;
            misnamed += r.misnamed;
        }
        std::printf("the check: %ld kept rooms, %lld texels compared, %lld differ\n", rooms, static_cast<long long>(texels), static_cast<long long>(differ));
        Check(rooms > 0 && texels > 0 && differ == 0 && misnamed == 0, "the check finds nothing where the rule holds");
        misnamed = 0;
        for (unsigned seed = 1; seed <= 10; seed++) {
            const Result r = Run(seed, 1000, kHidden);
            stale += r.stale, found += r.check.kind[KeptCheck::kKept].areasDiffer, misnamed += r.misnamed;
            control += static_cast<long>(r.check.kind[KeptCheck::kDrawn].differ + r.check.kind[KeptCheck::kOutside].differ);
        }
        std::printf("  with an input the key misses: %ld stale rooms kept, %ld found, %ld relights with another room named, %ld texels of rooms drawn or of none differ\n", stale,
                    found, misnamed, control);
        Check(stale > 0 && found == stale && misnamed == 0 && control == 0, "the check names every stale room and no other");
        KeptCheck::Sampler turn;
        int taken = 0, close = 0;
        uint32_t lastAt = 0;
        for (uint32_t i = 0; i < 80000; i++) // (one relight each 200 ms: the step decides; then each 10 ms: the second does)
            if (const uint32_t at = i < 40000 ? i * 200 : 8000000 + (i - 40000) * 10; turn.Take(at)) close += taken && at - lastAt < 1000, taken++, lastAt = at;
        std::printf("  sampled: %d of 40000 relights 200 ms apart and 40000 10 ms apart, %d within a second of the last\n", taken, close);
        Check(taken > 4500 && taken < 6000 && close == 0, "one relight of 8 on average, one a second at most");
        KeptCheck::Totals played;
        KeptCheck::Map big;
        big.Whole(1024, 1024, KeptCheck::Area{}, 1024 * 1024);
        for (int i = 0; i < 5000; i++) played.Add(big);
        Check(played.kind[KeptCheck::kOutside].texels == 5000ll * 1024 * 1024, "the texels of 5000 maps are counted in full");
        const uint16_t one = 0x3C00, less = 0x3BFF; // (1 and the half float below it)
        uint16_t a[4] = {one, 0, 0, 0}, b[4] = {less, 0, 0, 0};
        const uint8_t c[4] = {1, 2, 3, 250}, d[4] = {1, 5, 3, 249};
        Check(std::fabs(KeptCheck::Levels(reinterpret_cast<uint8_t*>(a), reinterpret_cast<uint8_t*>(b), 8) - 255.0 / 2048.0) < 1e-6 && KeptCheck::Levels(c, d, 4) == 3.0,
              "a difference in levels");
    }
    const char* const names[] = {"", "restores", "overlap", "rules", "copy"};
    for (const Skip k : {kNoRestores, kNoOverlap, kNoRules, kNoOut}) {
        long wrong = 0;
        for (unsigned seed = 1; seed <= 10; seed++) wrong += Run(seed, 1000, k).wrong;
        std::printf("  without the %s test: %ld relights differ\n", names[k], wrong);
        Check(wrong > 0, "the comparison finds a left-out condition");
    }
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
