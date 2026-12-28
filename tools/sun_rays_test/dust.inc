    // the dust: motes hang in the room, each at a place of its own, lit only where the window's light passes. The room is bare but for a board that stands in half of that
    // light and a screen between the camera and it. A mote is looked for from three places: two of them give where it hangs, and the third must see it there
    if (only.empty() || only == "dust") {
        bare(true); const size_t objects = things.size(); const Params was = g.p;
        thing([](Soup& s) { Box(s, 4.0, 0, 0.45, 5.6, 1.6, 0.5); }, 0, 0, 2, 0, 0.3f, 0.5f, 0.3f), thing([](Soup& s) { Box(s, 3.2, 0, 0, 3.8, 1.9, 0.1); }, 0, 0, 5, 0, 0.1f, 0.2f, 0.9f);
        Thing &board = things[objects], &screen = things[objects + 1]; board.shown = screen.shown = false;
        g.p.lightShafts = g.p.softGlow = 0.0f, g.p.dustSpeed = 0.0f, g.p.dustFineness = 0.4f, g.p.dustAmount = 0.0f;
        const float most = kMost.dustAmount;
        // the light of the dust alone, the three colours of a pixel together, and its bright spots
        struct Mote { double x, y; int light; };
        const auto dust = [&](const Camera& cam) { Picture with; for (int i = 0; i < 4; i++) with = Shot(cam, true); const float held = g.p.dustAmount; g.p.dustAmount = 0.0f; const Picture without = Shot(cam, true); g.p.dustAmount = held;
            std::vector<int> d(with.size()); for (size_t i = 0; i < d.size(); i++) for (int k = 0; k < 24; k += 8) d[i] += int((with[i] >> k) & 255) - int((without[i] >> k) & 255); return d; };
        const auto motes = [&](const std::vector<int>& d, int least) {
            std::vector<Mote> r;
            for (int y = 4; y < int(kH) - 4; y++) for (int x = 4; x < int(kW) - 4; x++) {
                const int v = d[size_t(y) * kW + x]; if (v < least) continue;
                bool top = true; double sx = 0, sy = 0, s = 0; int light = 0;
                for (int j = -3; j <= 3 && top; j++) for (int i = -3; i <= 3; i++) { const int o = d[size_t(y + j) * kW + x + i]; top = top && (o < v || (o == v && (j > 0 || (j == 0 && i >= 0)))); if (std::abs(i) < 3 && std::abs(j) < 3) sx += i * o, sy += j * o, s += o, light += o; }
                if (top) r.push_back({x + sx / s + 0.5, y + sy / s + 0.5, light});
            }
            return r;
        };
        const auto total = [](const std::vector<int>& d) { double s = 0; for (const int v : d) s += v; return s; };
        // where the light passes (lot space): m inside the first or the second window's beam, below 0 outside it, and never behind the board
        const auto lit = [&](const double p[3]) {
            const double k = (p[2] - 2.0) / -lightNow[2], x = p[0] + lightNow[0] * k, y = p[1] + lightNow[1] * k; if (k < 0) return -1.0;
            const double b = (p[2] - 2.475) / -lightNow[2], bx = p[0] + lightNow[0] * b, by = p[1] + lightNow[1] * b;
            const double open = p[0] < 6.0 ? std::min({x - 3.0, 5.0 - x, y - 0.9, 2.2 - y}) : std::min({x - 6.9, 8.4 - x, y - 0.2, 2.2 - y});
            return board.shown && b > 0 ? std::min(open, -std::min({bx - 4.0, 5.6 - bx, 1.6 - by})) : open;
        };
        const auto onScreen = [&](const Mat& v, const double p[3], double& x, double& y) { double q[4] = {}; const double w[4] = {p[0] + kLotAt[0], p[1] + kLotAt[1], p[2] + kLotAt[2], 1}; for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) q[i] += v.m[i * 4 + j] * w[j]; x = (q[0] / q[3] * 0.5 + 0.5) * kW, y = (0.5 - q[1] / q[3] * 0.5) * kH; return q[3] > 0.3; };

        ReleaseShaders(), g.dustClock = 100.0; settled(inside); // (the same motes every time)
        Check(!g.dustVb && !g.dustVs && !g.dustPs, "without dust nothing is made for it and nothing is drawn");

        const Camera besides{{4.35, 2.25, 7.3}, {4.1, 0.2, 3.4}}, above{{4.75, 2.6, 7.05}, {4.2, 0.3, 3.3}};
        g.p.dustAmount = most, board.shown = true; settled(inside), Sleep(300), settled(inside);
        const auto a = dust(inside), b = dust(besides), c = dust(above); Save(file("dust-board"), Shot(inside, true));
        const auto ma = motes(a, 14), mb = motes(b, 8), mc = motes(c, 8); const Mat va = View(inside), vb = View(besides), vc = View(above);
        int found = 0, inLight = 0, byChance = 0; double worst = 1.0, least = 1e9, farthest = 0.0;
        for (const Mote& m : ma) {
            bool seen = false, chance = false;
            for (const Mote& n : mb) {
                double A[3][4] = {}; // (the place nearest to both lines of sight)
                for (const auto& [v, s] : {std::pair<const Mat&, const Mote&>{va, m}, std::pair<const Mat&, const Mote&>{vb, n}}) for (int r = 0; r < 2; r++) {
                    const double at = r ? 1.0 - s.y / kH * 2.0 : s.x / kW * 2.0 - 1.0; double e[4]; for (int j = 0; j < 4; j++) e[j] = v.m[r * 4 + j] - at * v.m[12 + j];
                    e[3] = -(e[3] + e[0] * kLotAt[0] + e[1] * kLotAt[1] + e[2] * kLotAt[2]); for (int i = 0; i < 3; i++) for (int j = 0; j < 4; j++) A[i][j] += e[i] * e[j];
                }
                const auto det = [&](int k) { double q[3][3]; for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) q[i][j] = A[i][j == k ? 3 : j]; return q[0][0] * (q[1][1] * q[2][2] - q[1][2] * q[2][1]) - q[0][1] * (q[1][0] * q[2][2] - q[1][2] * q[2][0]) + q[0][2] * (q[1][0] * q[2][1] - q[1][1] * q[2][0]); };
                const double all = det(-1); if (std::fabs(all) < 1e-12) continue;
                const double p[3] = {det(0) / all, det(1) / all, det(2) / all}; double x, y;
                if (p[2] < 1.9 || p[2] > 6.5 || !onScreen(va, p, x, y) || std::hypot(x - m.x, y - m.y) > 0.8 || !onScreen(vb, p, x, y) || std::hypot(x - n.x, y - n.y) > 0.8 || !onScreen(vc, p, x, y)) continue;
                for (const Mote& o : mc) { const double off = std::hypot(x - o.x, y - o.y); chance = chance || std::hypot(x + 37 - o.x, y - o.y) < 1.5; if (off < 1.5 && !seen) seen = true, found++, inLight += lit(p) > -0.05, worst = std::min(worst, lit(p)), least = std::min(least, p[2]), farthest = std::max(farthest, p[2]); }
            }
            byChance += chance;
        }
        // a pixel with dust in it: somewhere along its line of sight the light passes
        int stray = 0, dusty = 0;
        for (size_t i = 0; i < a.size(); i++) if (a[i] > 1) {
            const double sx = (double(i % kW) + 0.5) / kW * 2 - 1, sy = 1 - (double(i / kW) + 0.5) / kH * 2; double z[3], x[3], y[3]; for (int k = 0; k < 3; k++) z[k] = inside.at[k] - inside.eye[k]; Unit(z); const double up[3] = {0, 1, 0}; Cross(up, z, x); Unit(x); Cross(z, x, y);
            bool any = false; dusty++;
            for (double t = 0.3, last = inside.eye[0]; t < 12 && !any; t += 0.02) { double p[3]; for (int k = 0; k < 3; k++) p[k] = inside.eye[k] + t * (z[k] + x[k] * sx * (double(kW) / kH) / 1.6 + y[k] * sy / 1.6);
                if (p[1] < 0 || p[2] < 1.95 || p[0] < 2 || p[0] > 9 || ((p[0] > 6) != (last > 6) && (p[2] < 4.4 || p[2] > 5.6 || p[1] > 2.1))) break; last = p[0], any = lit(p) > -0.05; }
            stray += !any;
        }
        std::printf("%-14s %zu motes: %d seen from a third place where the first two put them (%d by chance), %d of those in the light, at worst %.3f m, from %.2f to %.2f m into the room | %d dusty pixels, %d out of the light\n", "dust", ma.size(), found, byChance, inLight, worst, least - 2.0, farthest - 2.0, dusty, stray);
        Check(ma.size() > 40 && found > 0.75 * ma.size() && byChance < 0.2 * ma.size(), "a mote keeps its place in the room whatever the camera does");
        Check(inLight >= found - std::min(byChance, found / 20) && stray == 0, "every mote hangs where the window's light passes, not in the board's shade");
        Check(farthest - least > 0.8, "the motes hang at many depths"); Check(dusty > 500 && stray <= dusty / 500, "no dust shows where no light passes");
        board.shown = false; settled(inside), Sleep(300);
        const auto whole = dust(inside); const Picture before = Shot(inside, false); screen.shown = true; const Picture behind = Shot(inside, false); settled(inside); const auto hidden = dust(inside); Save(file("dust-screen"), Shot(inside, true));
        double open = 0, shut = 0; for (size_t i = 0; i < before.size(); i++) if (before[i] != behind[i]) open += whole[i], shut += std::abs(hidden[i]); screen.shown = false; settled(inside);
        std::printf("%-14s the board lets %.0f%% of the dust's light stand | behind a screen: %.0f of it without the screen, %.0f with it\n", "dust", 100.0 * total(a) / total(whole), open, shut);
        Check(total(a) < 0.85 * total(whole), "furniture shades the dust behind it"); Check(open > 1000 && shut < 0.002 * open, "nothing of the dust shows through what stands before it");

        // the three settings, each from its least to its most
        g.p.dustAmount = 0.5f * most; // (more, and those behind one another count as one)
        const auto row = [&](const char* what, float Params::*setting, std::initializer_list<float> values, const Camera& cam) {
            struct End { double light, count, each; }; std::vector<End> r; const float held = g.p.*setting;
            for (const float v : values) { g.p.*setting = v; const auto d = dust(cam); const auto m = motes(d, 5); r.push_back({total(d), double(m.size()), total(d) / std::max<double>(double(m.size()), 1)}); Save(file(std::format("dust-{}-{:.0f}", what, v * 100)), Shot(cam, true)); }
            g.p.*setting = held; std::printf("%-14s %s:", "dust", what); for (const End& e : r) std::printf(" %.0f motes, light %.0f, %.0f each;", e.count, e.light, e.each); std::printf("\n"); return r;
        };
        const auto amounts = row("amount", &Params::dustAmount, {0.0f, 0.1f * most, 0.3f * most, 0.6f * most, most}, inside);
        bool grows = amounts[0].count == 0 && amounts[0].light < 5; /* (a pixel may still ease by 1/255 on a busy computer; the faintest mote is 36) */ for (size_t i = 1; i < amounts.size(); i++) grows = grows && amounts[i].light > 1.15 * amounts[i - 1].light && amounts[i].count > amounts[i - 1].count;
        Check(grows, "Dust amount: none at 0, and more with every step");
        const auto grains = row("fineness", &Params::dustFineness, {0.2f, 0.5f, 0.8f, kMost.dustFineness}, Camera{{3.2, 1.5, 4.6}, {4.5, 1.0, 2.8}}); bool finer = true; // (from near by: across the room every mote is as small as the pixels let it be)
        for (size_t i = 1; i < grains.size(); i++) finer = finer && grains[i].count > 1.1 * grains[i - 1].count && grains[i].each < 0.9 * grains[i - 1].each;
        Check(finer, "Dust fineness: more motes and smaller ones with every step");
        settled(inside), Sleep(500), settled(inside); // (the roof picture eases after the camera has jumped)
        double moved[3] = {}; const float speeds[3] = {0.0f, 0.35f, kMost.dustSpeed};
        for (int i = 0; i < 3; i++) {
            const auto first = motes(dust(inside), 14); const Picture p = Shot(inside, true); g.p.dustSpeed = speeds[i]; const ULONGLONG t0 = GetTickCount64(); while (GetTickCount64() - t0 < 400) Shot(inside, true), Sleep(5);
            g.p.dustSpeed = 0.0f; const Picture q = Shot(inside, true); if (i == 0) { // (the roof picture may still ease, and turn a pixel of the light by a step)
                int by = 0; for (size_t k = 0; k < p.size(); k++) for (int s = 0; s < 24; s += 8) by = std::max(by, std::abs(int((p[k] >> s) & 255) - int((q[k] >> s) & 255))); Check(by <= 1, "Dust speed 0: the picture stands still"); }
            const auto then = motes(dust(inside), 8); std::vector<double> way; for (const Mote& m : first) { double near1 = 1e9; for (const Mote& n : then) near1 = std::min(near1, std::hypot(m.x - n.x, m.y - n.y)); way.push_back(near1); }
            std::nth_element(way.begin(), way.begin() + way.size() / 2, way.end()); moved[i] = way[way.size() / 2];
        }
        std::printf("%-14s in 0.4 s a mote goes %.2f, %.2f and %.2f pixels at speed 0, 0.35 and %.2f\n", "dust", moved[0], moved[1], moved[2], speeds[2]);
        Check(moved[0] < 0.01 && moved[1] > 0.2 && moved[2] > 1.7 * moved[1], "Dust speed: still, slow, faster");

        // the light's own colour, and the moon's
        const auto tint = [&](const Camera& cam) { const Picture with = settled(cam); const float held = g.p.dustAmount; g.p.dustAmount = 0.0f; const Picture without = Shot(cam, true); g.p.dustAmount = held; std::array<double, 3> s{};
            for (size_t i = 0; i < with.size(); i++) for (int k = 0; k < 3; k++) s[k] += double((with[i] >> (16 - 8 * k)) & 255) - double((without[i] >> (16 - 8 * k)) & 255); return s; };
        const auto day = tint(inside); GameClock(0.0f); const auto none = tint(inside); g.p.moonlight = Params{}.moonlight; const auto night = tint(inside); Save(file("dust-moon"), Shot(inside, true)); g.p.moonlight = 0.0f, GameClock(13.0f); settled(inside);
        std::printf("%-14s red, green and blue: by day %.0f %.0f %.0f, by moonlight %.0f %.0f %.0f, with Moonlight at 0 %.0f %.0f %.0f\n", "dust", day[0], day[1], day[2], night[0], night[1], night[2], none[0], none[1], none[2]);
        Check(day[0] > 1.1 * day[2] && night[2] > 1.1 * night[0] && night[1] > 0 && night[1] < 0.5 * day[1] && none[1] == 0, "the dust has the colour of the light it hangs in, faint by the moon's");

        // the device: as it was, and nothing kept across a reset; then the same motes again
        const int changed = statesChanged, compared = statesCompared; compareState = true; settled(inside), settled(second); g.p.lightShafts = 0.125f; settled(inside); compareState = false, g.p.lightShafts = 0.0f;
        Check(statesCompared > compared && statesChanged == changed, "the dust leaves the device as the game had it");
        const auto old = motes(dust(inside), 14); const bool held = g.dustVb != nullptr; OnPreReset(dev); Check(held && !g.dustVb, "the dust's buffer is let go before a device reset");
        for (int i = 0; i < 60; i++) Shot(inside, true), Sleep(8);
        const auto now = motes(dust(inside), 8); size_t again = 0; for (const Mote& m : old) again += std::any_of(now.begin(), now.end(), [&](const Mote& n) { return std::hypot(m.x - n.x, m.y - n.y) < 0.5; });
        std::printf("%-14s after a reset %zu of %zu motes are where they were\n", "dust", again, old.size()); Check(again > 0.95 * old.size(), "after a device reset the dust hangs where it hung");
        things.resize(objects), g.p = was; bare(false); settled(inside);
    }
