    const struct { const char* name; const Camera& cam; } views[] = {{"front", front}, {"inside", inside}, {"high", high}, {"low", low}, {"second", second}};
    const auto file = [&](const std::string& name) { return out.empty() ? std::string() : out + "/" + name + ".bmp"; };
    const auto settled = [&](const Camera& cam) { Picture p; for (int i = 0; i < 24; i++) p = Shot(cam, true); return p; };
    std::vector<Spot> spots;
    for (double z = 2.4; z < 7.8; z += 0.2) for (double x = 2.3; x < 8.8; x += 0.2) if (std::fabs(x - 6.0) > 0.25) spots.push_back({x, 0.0, z});
    // the same places from every camera
    const auto same = [&](const char* what, double most) {
        std::vector<std::vector<float>> seen;
        for (const auto& v : views) { const Picture with = settled(v.cam), without = Shot(v.cam, false); Save(file(std::string(what) + "-" + v.name), with); seen.push_back(LightAt(v.cam, spots, with, without)); }
        double worst = 0, sum = 0, peak = 0; int n = 0, lit = 0, off = 0; Spot at{};
        for (size_t i = 0; i < spots.size(); i++) {
            float lo = 1e9f, hi = -1.0f; int k = 0;
            for (const auto& s : seen) if (s[i] >= 0) lo = std::min(lo, s[i]), hi = std::max(hi, s[i]), k++;
            if (k < 2) continue;
            n++, sum += hi - lo, lit += hi > 0.1f, peak = std::max<double>(peak, hi), off += hi - lo > 0.1f;
            if (hi - lo > worst) worst = hi - lo, at = spots[i];
        }
        std::printf("%-14s places %d lit %d peak %.2f | between cameras: mean %.4f worst %.3f at (%.1f %.1f), %d places differ by over 0.1\n", what, n, lit, peak, n ? sum / n : 0.0, worst, at.x, at.z, off);
        Check(lit > 10, "the room holds sunlight");
        Check(off <= most * n, "a place keeps its light whatever the camera");
    };
    // the camera on the move: a place's light from one frame to the next
    const auto moving = [&](const char* what, double most) {
        Spot at{}; int when = 0; std::vector<float> before; double sum = 0, worst = 0; int n = 0, off = 0;
        settled(inside);
        for (int f = 0; f < 60; f++) {
            Camera c = inside; const double t = f / 60.0; c.eye[0] += 1.6 * t, c.eye[1] += 0.9 * t, c.eye[2] -= 1.2 * t, c.at[0] += 0.5 * t;
            const Picture with = Shot(c, true); const auto now = LightAt(c, spots, with, Shot(c, false));
            for (size_t i = 0; i < now.size() && !before.empty(); i++) if (now[i] >= 0 && before[i] >= 0) { const double d = std::fabs(now[i] - before[i]); sum += d, n++, off += d > 0.1; if (d > worst) worst = d, at = spots[i], when = f; }
            before = now;
        }
        std::printf("%-14s moving camera: %d comparisons, mean change %.4f worst %.3f at (%.1f %.1f) frame %d, %d over 0.1\n", what, n, n ? sum / n : 0.0, worst, at.x, at.z, when, off);
        Check(off <= most * n, "the light holds still while the camera moves");
    };
    // one line across the floor: how much the slope of the light jumps (a crease or a step shows as a large second difference)
    const auto line = [&](const char* what, const Camera& cam, Spot a, Spot b) {
        std::vector<Spot> l; for (int i = 0; i <= 160; i++) { const double t = i / 160.0; l.push_back({a.x + (b.x - a.x) * t, 0, a.z + (b.z - a.z) * t}); }
        const Picture with = settled(cam), without = Shot(cam, false); const auto v = LightAt(cam, l, with, without); double worst = 0; std::string s;
        for (size_t i = 0; i < v.size(); i++) { if (i >= 4 && i + 4 < v.size() && v[i - 4] >= 0 && v[i] >= 0 && v[i + 4] >= 0) worst = std::max<double>(worst, std::fabs(v[i - 4] - 2 * v[i] + v[i + 4])); if (i % 8 == 0) s += std::format(" {:.2f}", v[i]); }
        std::printf("%-14s along the floor:%s | sharpest bend %.3f\n", what, s.c_str(), worst);
        Save(file(what), with);
    };
    if (only.empty() || only == "patch") { same("patch", 0.02), moving("patch", 0.01); }
    if (only.empty() || only == "sim") { // a Sim and a plant in the light: their own shapes on the floor, and the Sim's moves with it
        const Thing pot = things[3], leaves = things[4]; things[0].shown = things[1].shown = false; things[3].at = things[4].at = Place(3.4, 0, 2.5);
        const auto dark = [&](double x, double z) { const Picture with = settled(low); return LightAt(low, {{x, 0, z}}, with, Shot(low, false))[0]; };
        simAt[0] = 4.3, simAt[2] = 2.65, simTurn = 0; const float behind = dark(4.17, 2.95), beside = dark(4.47, 2.95); Save(file("sim"), Shot(low, true)), Save(file("sim-front"), settled(front));
        simAt[0] = 4.9; const float left = dark(4.17, 2.95); Save(file("sim-moved"), Shot(low, true));
        std::printf("%-14s behind the Sim %.2f, beside it %.2f, behind it once it has walked on %.2f\n", "sim", behind, beside, left);
        Check(behind >= 0 && behind < 0.25f && beside > 0.5f && left > 0.5f, "a Sim's shadow is where the Sim stands");
        things[0].shown = things[1].shown = true, things[3] = pot, things[4] = leaves, simAt[0] = 4.7, simAt[2] = 4.5, simTurn = 0.3;
    }
    const auto bare = [&](bool on) { for (Thing& t : things) t.shown = !on; simAt[0] = on ? 7.0 : 4.7, simAt[2] = on ? 7.6 : 4.5; }; // the room without its furniture
    const Spot from{2.2, 0, 3.2}, to{5.8, 0, 3.2}, deep{3.6, 0, 2.2}, deepTo{3.6, 0, 7.8};
    if (only.empty() || only == "soft") { bare(true); g.p.softEdge = 0.35f; line("soft-across", front, from, to), line("soft-deep", front, deep, deepTo); g.p.softEdge = 0.05f; bare(false); }
    g.p.softGlow = 0.6f;
    if (only.empty() || only == "glow") { same("glow", 0.02), moving("glow", 0.01); }
    if (only.empty() || only == "glowline") { bare(true); line("glow-across", front, from, to), line("glow-deep", front, deep, deepTo); g.p.glowSoftness = 1.0f, g.p.softGlow = 1.0f; line("glow-wide", front, deep, deepTo); g.p.glowSoftness = 0.0f; line("glow-tight", front, deep, deepTo); g.p.glowSoftness = Params{}.glowSoftness; bare(false); }
    g.p.softGlow = 0.0f, g.p.lightShafts = 0.6f;
    if (only.empty() || only == "shafts") { g.p.dustAmount = 0.4f; for (const auto& v : views) Save(file(std::string("shafts-") + v.name), settled(v.cam)); g.p.dustAmount = 0.0f; }
    g.p.lightShafts = 0.0f;
    if (only.empty() || only == "grass") { // a room without a floor, almost no light of its own: the ground's colour is one or two steps of 8 bits, and the light still shows it as it is
        bare(true); Wall* ground = nullptr; for (Wall& w : walls) if (w.n[1] == -1.0) ground = &w;
        const std::array<float, 4> was = {ground->colour[0], ground->colour[1], ground->colour[2], ground->colour[3]}; const Camera above{{3.9, 2.9, 6.2}, {3.9, 0.0, 3.0}};
        const auto level = [&](float r, float gg, float b) { ground->colour[0] = r, ground->colour[1] = gg, ground->colour[2] = b; };
        const auto part = [](DWORD c, int shift) { return float((c >> shift) & 255); };
        ground->grass = true; level(1, 1, 1); const Picture real = Shot(above, false);
        for (const float dim : {0.004f, 0.007f, 0.012f, 0.03f, 0.12f, 0.2f, 0.35f}) {
            level(dim, dim, dim); const Picture with = settled(above), without = Shot(above, false); Save(file(std::format("grass-{:.0f}", dim * 1000)), with);
            const Mat vp = View(above); int lit = 0, grey = 0; double s = 0, step = 0, t = 0, own = 0;
            for (double z = 2.75; z < 3.2; z += 0.004) for (double x = 3.3; x < 4.6; x += 0.004) {
                double q[4] = {}; const double p[4] = {x + kLotAt[0], kLotAt[1], z + kLotAt[2], 1}; for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) q[i] += vp.m[i * 4 + j] * p[j];
                const int px = int((q[0] / q[3] * 0.5 + 0.5) * kW), py = int((0.5 - q[1] / q[3] * 0.5) * kH); if (px < 0 || py < 0 || px + 2 >= int(kW) || py >= int(kH)) continue;
                const size_t at = size_t(py) * kW + px; const DWORD c = with[at], a = real[at];
                lit++, grey += part(c, 0) > 0.75f * part(c, 8), s += part(c, 8), t += part(a, 8), step += std::fabs(part(c, 8) - part(with[at + 2], 8)), own += std::fabs(part(a, 8) - part(real[at + 2], 8)); // (from one pixel to the next but one: the slow fall of the light is no roughness)
            }
            const double n = std::max(lit, 1), mean = s / n, rough = step / std::max(s, 1.0); own /= std::max(t, 1.0);
            std::printf("%-14s ground at %.1f of 255: lit green %.0f, %.1f%% of it grey, rough %.3f (the ground itself %.3f)\n", "grass", dim * t / n, mean, 100.0 * grey / n, rough, own);
            Check(lit > 5000 && mean > 25, "nearly black ground in the light is lit"); Check(grey < lit / 100, "nearly black grass is lit green, without grey dots"); Check(rough < own * 1.1, "the light on nearly black ground is no rougher than the ground");
            if (dim > 0.1f) Check(rough > own * 0.65, "dark grass keeps its blades in the light"); // (a share of the light as large on a dark blade as on a light one made it one flat green)
        }
        ground->grass = false; std::copy(was.begin(), was.end(), ground->colour); bare(false);
    }
    if (only.empty() || only == "clock") {
        // a spot in the first window's patch: how much light, and how much redder than blue it is
        const auto lit = [&](Spot s, const Picture& with, const Picture& without) {
            const Mat vp = View(inside); double q[4] = {}; const double p[4] = {s.x + kLotAt[0], kLotAt[1], s.z + kLotAt[2], 1};
            for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) q[i] += vp.m[i * 4 + j] * p[j];
            const double px = (q[0] / q[3] * 0.5 + 0.5) * kW, py = (0.5 - q[1] / q[3] * 0.5) * kH;
            if (!(q[3] > 0.3) || !(px >= 0 && px < kW && py >= 0 && py < kH)) return std::array<float, 2>{-1.0f, 0.0f};
            const size_t at = size_t(py) * kW + size_t(px);
            const auto part = [&](int shift) { return float((with[at] >> shift) & 255) / float(std::max<DWORD>((without[at] >> shift) & 255, 1)) - 1.0f; };
            return std::array<float, 2>{part(8), part(16) - part(0)};
        };
        const auto brightest = [&](const Picture& with, const Picture& without) { Spot best{}; float most = -1; for (const Spot& s : spots) if (s.x < 5.8) if (const float v = lit(s, with, without)[0]; v > most) most = v, best = s; return best; };
        bare(true);
        g.p.moonlight = 0.6f;
        GameClock(13.0f);
        const Picture none = Shot(inside, false), noon = settled(inside);
        const Spot sunny = brightest(noon, none);
        const auto day = lit(sunny, noon, none);
        // the lighting style and the weather: the patch takes the game's own sunlight
        const auto under = [&](float r, float gg, float b, float clear, float partly, float overcast, float stormy) { Game::Light(r, gg, b), Game::Weather(clear, partly, overcast, stormy); return lit(sunny, settled(inside), none); };
        const auto gold = under(1.0f, 0.55f, 0.2f, 1, 0, 0, 0), cold = under(0.7f, 0.8f, 1.0f, 1, 0, 0, 0), dimmed = under(0.5f, 0.45f, 0.375f, 1, 0, 0, 0), grey = under(1.0f, 0.9f, 0.75f, 0, 0, 1, 0), storm = under(1.0f, 0.9f, 0.75f, 0, 0, 0, 1), half = under(1.0f, 0.9f, 0.75f, 0.5f, 0, 0.5f, 0);
        std::printf("%-14s light %.2f, red over blue %.2f | a golden style %.2f, %.2f; a cold one %.2f, %.2f; one half as bright %.2f | overcast %.2f, stormy %.2f, clouding over %.2f\n", "style, weather", day[0], day[1], gold[0], gold[1], cold[0], cold[1], dimmed[0], grey[0], storm[0], half[0]);
        Check(gold[1] > day[1] + 0.2f && cold[1] < -0.1f && dimmed[0] < 0.65f * day[0], "the patch follows the lighting style's sunlight");
        Check(grey[0] < 0.45f * day[0] && storm[0] < 0.2f * day[0] && half[0] > grey[0] + 0.05f && half[0] < day[0] - 0.05f, "clouds take the sun's patches away");
        Game::Weather(1, 0, 0, 0), GameClock(13.0f), settled(inside);
        // dusk in live mode in winter, then Build mode: noon by its clock, no season, the smooth night on its way down
        for (int i = 0; i < 30; i++) GameClock(18.98f, 2.0f, -2.5f), Shot(inside, true);
        const auto until = [&](float hour, Spot s, float want, bool night) { // ms until the light is within a tenth of what it becomes
            const ULONGLONG t0 = GetTickCount64(); double took = -1; Picture p;
            while (GetTickCount64() - t0 < 6000) {
                const float gone = std::min(1.0f, float(GetTickCount64() - t0) / 500.0f);
                GameClock(hour, 0, 0, night ? gone : 1.0f - gone), p = Shot(inside, true);
                const bool there = std::fabs(lit(s, p, none)[0] - want) < 0.1f;
                if (there && took < 0) took = double(GetTickCount64() - t0); else if (!there) took = -1;
                if (took >= 0 && GetTickCount64() - t0 > took + 1200) break;
            }
            return took;
        };
        const double back = until(12.0f, sunny, day[0], false);
        const auto built = lit(sunny, settled(inside), none);
        Save(file("clock-build-day"), settled(inside));
        const float was = g.p.intensity; g.p.intensity = was * 0.4f; const auto dimmer = lit(sunny, settled(inside), none); g.p.intensity = was;
        g.p.patchLength = 0.8f; const Spot further = brightest(settled(inside), none); const auto moved = lit(sunny, settled(inside), none); g.p.patchLength = 0.0f;
        GameClock(0.0f); const Picture moon = settled(inside); const Spot moonlit = brightest(moon, none); const auto night = lit(moonlit, moon, none); Save(file("clock-build-night"), moon);
        GameClock(12.0f); settled(inside);
        const double dark = until(0.0f, moonlit, night[0], true), again = until(12.0f, sunny, day[0], false);
        std::printf("%-14s noon %.2f, red over blue %.2f | Build mode's day after dusk %.2f, %.2f, there after %.0f ms | brightness at 40%%: %.2f, length at 80%%: %.2f there, now brightest at (%.1f %.1f) | its night %.2f, %.2f after %.0f ms, day again after %.0f ms\n", "clock", day[0], day[1], built[0], built[1], back, dimmer[0], moved[0], further.x, further.z, night[0], night[1], dark, again);
        Check(day[0] > 0.3f && std::fabs(built[0] - day[0]) < 0.05f && built[1] > 0.0f, "Build mode's day has the sun's light, not the moon's");
        Check(dimmer[0] < 0.6f * built[0] && moved[0] < 0.5f * built[0] + 0.3f && (further.z > sunny.z + 0.2 || moved[0] < built[0] - 0.1f), "the sun's settings work in Build mode");
        Check(night[0] > 0.02f && night[1] < 0.0f, "Build mode's night has the moon's");
        Check(back >= 0 && back < 150 && dark >= 0 && dark < 150 && again >= 0 && again < 150, "the light follows a switch of day and night at once");
        // the moon's hue where the game's own night light is none (its Moonlight at 0) and as that light comes: the night's outside, with no step
        {
            const auto hue = [&](float light, float pull) { NightColour::SetPull(pull, 1.0f); Game::Light(light, 0.8f * light, 0.6f * light); return lit(moonlit, settled(inside), none); };
            GameClock(0.0f);
            const auto cool = hue(0.0f, 1.0f), plain = hue(0.0f, 0.0f), warmer = hue(0.2f, 0.0f);
            float step = 0, last = cool[1];
            for (int i = 1; i <= 25; i++) { const float now = hue(i * 0.002f, 1.0f)[1]; step = std::max(step, std::fabs(now - last)), last = now; }
            std::printf("%-14s red over blue: Night color 100%% %.3f, 0%% %.3f, a warm night's light %.3f | largest step as that light comes %.3f\n", "moon hue", cool[1], plain[1], warmer[1], step);
            Check(cool[1] < -0.05f && std::fabs(plain[1]) < 0.02f && warmer[1] > 0.02f, "the moon through a window takes the night's hue");
            Check(step < 0.25f * (last - cool[1]), "the moon's hue does not step as the game's light comes");
            NightColour::SetPull(1.0f, 0.0f), GameClock(0.0f), settled(inside);
        }
        // a whole dusk and dawn: nothing jumps, and the sun's light is gone before the moon's comes
        float worst = 0, before[2] = {-1, -1}; double at = 0;
        for (double h = 16.5; h < 32.0; h += 0.02) {
            const double c = h >= 24 ? h - 24 : h; if (c > 8.5 && c < 16.5) break; if (c > 20.0 || c < 5.0) continue;
            GameClock(float(c)); const Picture p = Shot(inside, true); const float now[2] = {lit(sunny, p, none)[0], lit(moonlit, p, none)[0]};
            for (int i = 0; i < 2; i++) { if (before[i] >= 0 && std::fabs(now[i] - before[i]) > worst) worst = std::fabs(now[i] - before[i]), at = c; before[i] = now[i]; }
        }
        std::printf("%-14s dusk and dawn, every 1.2 game minutes: largest change %.3f at %.2f h\n", "clock", worst, at);
        Check(worst < 0.06f, "dusk and dawn bring no jump");
        GameClock(13.0f), g.p.moonlight = 0.0f; bare(false); settled(inside);
    }
    if (only.empty() || only == "lots") {
        // the same two windows in a larger lot: 60 others listed before them, and glass known for the first one only
        const auto lights = [&](const char* name) {
            std::array<float, 2> most{};
            for (int w = 0; w < 2; w++) {
                const Camera& cam = w ? second : inside; const Picture with = settled(cam); const auto v = LightAt(cam, spots, with, Shot(cam, false));
                for (size_t i = 0; i < spots.size(); i++) if ((spots[i].x > 6.0) == (w == 1)) most[w] = std::max(most[w], v[i]);
                Save(file(std::string("lots-") + name + (w ? "-second" : "-first")), with);
            }
            return most;
        };
        bare(true); const auto own = Game::lot; const auto alone = lights("alone");
        auto large = std::make_shared<RtLampProxy::Lot>(*own); std::vector<RtLampProxy::Edge> row;
        for (int i = 0; i < 60; i++) { RtLampProxy::Edge e; e.x0 = float(i - 30), e.x1 = e.x0 + 1, e.z0 = e.z1 = 40; e.open = true, e.glazed = true, e.o.u0 = 0.2f, e.o.u1 = 0.8f, e.o.sill = 0.9f; for (float& h : e.o.head) h = 2.2f; row.push_back(e); }
        large->stories[0].edges.insert(large->stories[0].edges.begin(), row.begin(), row.end());
        Game::lot = large, Game::lotGen++; const auto many = lights("large");
        auto glass = std::make_shared<RtLampProxy::Lot>(*own); RtLampProxy::GlassPane pane; const float at[3] = {4.0f, 1.55f, 2.0f}; std::memcpy(pane.c, at, sizeof at); pane.a1[0] = 1, pane.a2[1] = 1, pane.h1 = 1.0f, pane.h2 = 0.65f; glass->panes.push_back(pane);
        Game::lot = glass, Game::lotGen++; const auto some = lights("glass");
        std::printf("%-14s first and second window: alone %.2f %.2f | after 60 others in the list %.2f %.2f | glass known for the first only %.2f %.2f\n", "lots", alone[0], alone[1], many[0], many[1], some[0], some[1]);
        Check(alone[0] > 0.5f && alone[1] > 0.3f && std::fabs(many[0] - alone[0]) < 0.05f && std::fabs(many[1] - alone[1]) < 0.05f, "a large lot's windows give the same light");
        Check(std::fabs(some[0] - alone[0]) < 0.05f && std::fabs(some[1] - alone[1]) < 0.05f, "a window without glass of its own in the lot's list gives light too");
        Game::lot = own, Game::lotGen++; bare(false); settled(inside);
    }
    const auto of = [&](std::initializer_list<const char*> names) { return only.empty() || std::any_of(names.begin(), names.end(), [&](const char* n) { return only == n; }); };
    if (only.rfind("b-", 0) == 0 || of({"glass", "arch", "curtain", "swap", "moved", "night", "neighbour", "basement", "awning", "raised", "lamps", "crowd", "moon", "long", "table", "cutaway", "pleat", "blind", "same", "afar", "late", "hidden", "cupboard", "cupboard2", "address", "coarse", "copies", "inset", "faces", "cutwall", "cellar", "porch", "upstairs", "stairwell", "claimed", "lampshade", "walker", "models", "flowers", "bay"})) {
        // windows, doors and arches as the game draws them: a frame, and glass by the game's own glass shader (here the pretend one, made known by hand)
        const auto known = [&] {
            for (IDirect3DVertexShader9* vs : {glassVs, glass2Vs}) {
                WindowBars::Shader w; w.id = vs == glassVs ? 1 : 2, w.glass = true, w.portal = vs == glassVs; UINT n = 0; vs->GetFunction(nullptr, &n); std::vector<DWORD> t(n / 4); vs->GetFunction(t.data(), &n);
                w.info = ObjectVs::Analyse(reinterpret_cast<const uint32_t*>(t.data()), t.size()); if (!WindowBars::g.shaders.count(vs)) vs->AddRef(); WindowBars::g.shaders[vs] = w; // (the list holds each of its shaders)
            }
        };
        const auto own = Game::lot; const size_t objects = things.size();
        const auto fresh = [&] { things.resize(objects), WindowBars::Forget(), ForgetLot(), ObjectShadows::Release(), known(); };
        fresh();
        const auto put = [&](const std::function<void(Soup&)>& f, double x, double z, double turn, int wall, bool glass = false) { Soup q; f(q); Thing t{Make(q, true), Place(x, 0, z, turn), {0.5f, 0.35f, 0.2f, 1}}; t.glass = glass, t.wall = wall, things.push_back(t); return things.size() - 1; };
        // what the light on the floor must look like: the sun's way back from each place to the wall z = 2, and whether it is open there (open: m to the nearest edge, below 0 shut)
        // (open: where the light passes on the wall's own plane; hole: the frame's, which is `deep` metres to each side of that, so a ray must be inside of it as it comes and as it goes)
        const auto shape = [&](const char* what, const Camera& cam, double x0, double x1, const std::function<double(double, double)>& open, const std::function<double(double, double)>& hole = [](double x, double y) { return std::min({x - 3.1, 4.9 - x, y - 1.0, 2.1 - y}); }, double deep = 0.09) {
            std::vector<Spot> fine; for (double z = 2.4; z < 5.4; z += 0.06) for (double x = x0; x < x1; x += 0.06) fine.push_back({x, 0.0, z});
            const Picture with = settled(cam); Save(file(std::string("glass-") + what), with); const auto v = LightAt(cam, fine, with, Shot(cam, false)); int lit = 0, dark = 0, wrong = 0; Spot at{}; float got = 0;
            for (size_t i = 0; i < fine.size(); i++) {
                if (v[i] < 0) continue;
                const auto on = [&](const std::function<double(double, double)>& f, double z) { const double k = (fine[i].z - z) / -lightNow[2]; return f(fine[i].x + lightNow[0] * k, lightNow[1] * k); };
                const double d = std::min({on(open, 2.0), on(hole, 2.0 - deep), on(hole, 2.0 + deep)}); if (std::fabs(d) < 0.09) continue; // (the soft edge)
                (d > 0 ? lit : dark)++; if (d > 0 ? v[i] < 0.6f : v[i] > 0.12f) { if (!wrong++) at = fine[i], got = v[i]; }
            }
            std::printf("%-14s %d places in the light, %d out of it, %d wrong", what, lit, dark, wrong); if (wrong) std::printf(" (first at %.2f %.2f: %.2f)", at.x, at.z, got); std::printf("\n");
            Check(lit > 40 && dark > 100 && wrong <= (lit + dark) / 200, what);
        };
        const auto box = [](double x, double y, double x0, double y0, double x1, double y1) { return std::min({x - x0, x1 - x, y - y0, y1 - y}); };
        const auto rooms = [&](const std::function<void(RtLampProxy::Story&)>& change) {
            auto l = std::make_shared<RtLampProxy::Lot>(*own); RtLampProxy::Story& t = l->stories[0]; t.room.assign(4 * 144, 0);
            for (int z = 2; z < 8; z++) for (int x = 2; x < 9; x++) for (int q = 0; q < 4; q++) t.room[4 * (z * 12 + x) + q] = x < 6 ? 1 : 2;
            t.edges[0].kind = t.edges[1].kind = RtLampProxy::kWindowCut, t.edges[5].kind = RtLampProxy::kDoorCut; change(t); Game::lot = l, Game::lotGen++;
        };
        bare(true);
        // a window of 2 x 1.3 m with a wide post and a rail; its two faces are drawn apart, and its frame has room for more lamps than one shader takes
        const auto frame = [](double post, double rail) { return [=](Soup& q) { Box(q, -1.0, 0.9, -0.09, -0.9, 2.2, 0.09); Box(q, 0.9, 0.9, -0.09, 1.0, 2.2, 0.09); Box(q, -0.9, 0.9, -0.09, 0.9, 1.0, 0.09); Box(q, -0.9, 2.1, -0.09, 0.9, 2.2, 0.09);
            if (post > -5) Box(q, post - 0.11, 1.0, -0.05, post + 0.11, 2.1, 0.05); if (rail > 0) Box(q, -0.9, rail - 0.11, -0.05, 0.9, rail + 0.11, 0.05); }; };
        const auto pane = [](Soup& q) { const double a[3] = {-0.95, 0.95, 0}, u[3] = {1.9, 0, 0}, v[3] = {0, 1.2, 0}; Quad(q, a, u, v); };
        const auto crossed = [&](double x, double y) { return std::max({box(x, y, 3.1, 1.0, 3.89, 1.44), box(x, y, 4.11, 1.0, 4.9, 1.44), box(x, y, 3.1, 1.66, 3.89, 2.1), box(x, y, 4.11, 1.66, 4.9, 2.1)}); };
        if (only.empty() || only == "glass") {
            rooms([](auto&) {});
            const size_t f1 = put(frame(0.0, 1.55), 4.0, 2.0, 0, 0), g1 = put(pane, 4.0, 2.0, 0, 0, true);
            shape("a cross of bars", inside, 2.3, 5.8, crossed);
            Check(WindowBars::Windows().size() == 1 && WindowBars::MeshOf(WindowBars::Windows()[0]).kind == WindowMask::Kind::Glass, "one window is read, from its glass");
            const auto lights = [&](const Camera& cam) { return LightAt(cam, spots, settled(cam), Shot(cam, false)); };
            { const auto a = lights(inside), b = lights(front); int off = 0, n = 0; for (size_t i = 0; i < a.size(); i++) if (a[i] >= 0 && b[i] >= 0) n++, off += std::fabs(a[i] - b[i]) > 0.15; std::printf("%-14s cut away: %d of %d places differ\n", "glass", off, n); Check(n > 50 && off <= n / 40, "a window that is cut away with its wall keeps its light"); }
            // another window put in its place: the game tells of a new lot, and draws the other from then on
            things[f1].shown = things[g1].shown = false; const size_t f2 = put(frame(0.35, 0), 4.0, 2.0, 0, 0), g2 = put(pane, 4.0, 2.0, 0, 0, true); Shot(inside, true); Sleep(300); Shot(inside, true); Shot(inside, true); Game::lotGen++;
            shape("another window", inside, 2.3, 5.8, [&](double x, double y) { return std::max(box(x, y, 3.1, 1.0, 4.24, 2.1), box(x, y, 4.46, 1.0, 4.9, 2.1)); });
            // a door with a small glass, in a wall whose door is closed; and one with none
            things[f2].shown = things[g2].shown = false; rooms([](auto& t) { // (the game's walls come a square at a time)
                RtLampProxy::Edge d = t.edges[0], l = d, r = d; l.x1 = d.x0 = 3.5f, d.x1 = r.x0 = 4.5f, l.open = r.open = d.open = false, l.kind = r.kind = 0, d.kind = RtLampProxy::kDoorCut, t.edges[0] = d, t.edges.push_back(l), t.edges.push_back(r);
            });
            const auto leaf = [](Soup& q) { Box(q, -0.45, 0, -0.09, 0.45, 0.8, 0.09); Box(q, -0.45, 0.8, -0.09, -0.3, 1.8, 0.09); Box(q, 0.3, 0.8, -0.09, 0.45, 1.8, 0.09); Box(q, -0.45, 1.8, -0.09, 0.45, 2.1, 0.09); };
            const auto door = [](Soup& q) { Box(q, -0.45, 0, -0.09, 0.45, 2.1, 0.09); }; const auto eye = [](Soup& q) { const double a[3] = {-0.35, 0.75, 0}, u[3] = {0.7, 0, 0}, v[3] = {0, 1.1, 0}; Quad(q, a, u, v); };
            const size_t d1 = put(leaf, 4.0, 2.0, 0, 0), d2 = put(eye, 4.0, 2.0, 0, 0, true);
            settled(inside), Sleep(300);
            shape("a door's glass", inside, 2.3, 5.8, [&](double x, double y) { return box(x, y, 3.7, 0.8, 4.3, 1.8); }, [&](double x, double y) { return box(x, y, 3.7, 0.8, 4.3, 1.8); });
            things[d1].shown = things[d2].shown = false; put(door, 4.0, 2.0, 0, 0); Game::lotGen++; settled(inside), Sleep(300);
            { const auto v = lights(inside); float most = 0; for (size_t i = 0; i < v.size(); i++) if (spots[i].x < 5.8) most = std::max(most, v[i]); std::printf("%-14s most light behind it %.2f\n", "a solid door", most); Check(most < 0.05f, "a solid door lets nothing in"); }
        }
        if (only.empty() || only == "arch") {
            fresh();
            const auto arched = [](auto& t) { t.edges[0].glazed = false, t.edges[0].kind = RtLampProxy::kArchCut, t.edges[0].o.u0 = 0.25f, t.edges[0].o.u1 = 0.75f, t.edges[0].o.sill = 0.0f, t.edges[5].kind = RtLampProxy::kArchCut; };
            rooms(arched);
            // the round arch: posts and a stepped curve over a passage of 1.6 m
            const auto arch = [](Soup& q) { Box(q, -1.0, 0, -0.1, -0.8, 2.6, 0.1); Box(q, 0.8, 0, -0.1, 1.0, 2.6, 0.1); for (int i = 0; i < 32; i++) { const double a = -0.8 + 0.05 * i, m = a + 0.025; Box(q, a, 1.4 + std::sqrt(0.64 - m * m), -0.1, a + 0.05, 2.6, 0.1); } };
            const size_t a1 = put(arch, 4.0, 2.0, 0, 0); put(arch, 6.0, 5.0, 1.5707963, 5);
            const auto round = [](double x, double y) { return y < 1.4 ? std::min({x - 3.2, 4.8 - x, y + 1.0}) : 0.8 - std::hypot(x - 4.0, y - 1.4); };
            shape("a round arch", inside, 2.3, 5.8, round, round, 0.1);
            int inner = 0; for (const Pick& k : g.picks) { float m[3]; MiddleOf(k.row, m); inner += std::fabs(m[0] - 6.0f - kLotAt[0]) < 0.2f; }
            Check(inner == 0, "an arch between two rooms takes no slot");
            // a bookcase that is a door stands in it
            things[a1].shown = false; put([](Soup& q) { Box(q, -0.95, 0, -0.15, 0.95, 2.3, 0.1); }, 4.0, 2.0, 0, 0); Game::lotGen++; settled(inside), Sleep(300);
            { const Picture with = settled(inside); const auto v = LightAt(inside, spots, with, Shot(inside, false)); float most = 0; for (size_t i = 0; i < v.size(); i++) if (spots[i].x < 5.8) most = std::max(most, v[i]); std::printf("%-14s most light behind it %.2f\n", "a hidden door", most); Check(most < 0.05f, "an arch that is filled in lets nothing in"); }
        }
        if (only.empty() || only == "curtain") {
            fresh(); rooms([](auto&) {});
            put(frame(-9, 0), 4.0, 2.0, 0, 0), put(pane, 4.0, 2.0, 0, 0, true); const size_t c1 = put([](Soup& q) { Box(q, -1.1, 0.5, 0.10, 0.0, 2.4, 0.13); }, 4.0, 2.0, 0, 0);
            const auto half = [&](double x, double y) { return std::max(-0.02 < 0 ? box(x, y, 4.05, 1.0, 4.9, 2.1) : 0.0, -9.0); };
            shape("half a curtain", inside, 2.3, 5.8, half); settled(front); Sleep(300);
            shape("and cut away", front, 2.3, 5.8, half);
            settled(inside); things[c1].shown = false; settled(inside), Sleep(300);
            shape("curtain sold", inside, 2.3, 5.8, [&](double x, double y) { return box(x, y, 3.1, 1.0, 4.9, 2.1); });
            // a cupboard in the same square as the window has the same matrix: it is no part of it, and stands in its light
            put([](Soup& q) { Box(q, -0.4, 0.0, 0.3, 0.4, 1.7, 0.5); }, 4.0, 2.0, 0, 0); settled(inside);
            shape("a cupboard", inside, 2.3, 5.8, [&](double x, double y) { // (x, y: where the sun's ray meets the wall; it goes on into the room, down and aside)
                const double open = box(x, y, 3.1, 1.0, 4.9, 2.1); double shut = 9.0, kx = -lightNow[0] / -lightNow[2], ky = lightNow[1] / -lightNow[2];
                for (double z = 0.3; z <= 0.5; z += 0.01) shut = std::min(shut, -box(x + kx * z, y - ky * z, 3.6, -1.0, 4.4, 1.7));
                return std::min(open, shut);
            });
            Check(WindowBars::Windows().size() == 1 && !WindowBars::Windows()[0].others.empty(), "what stands before a window is no part of it");
        }
#include "faults.inc"
#include "square.inc"
#include "houses.inc"
        things.resize(objects); Game::lot = own, Game::lotGen++; WindowBars::Forget(); bare(false); settled(inside);
    }
#ifdef DRAWS_DUST // (not a version of the pass from before it had motes)
#include "dust.inc"
#endif
    if (only.empty() || only == "rooms") { // the game's own sunbeam and this one: the rooms keep one of them, and are lit again once for a change
        const auto frames = [&](int ms, const std::function<void(float)>& each) { const int was = Rooms::solved; for (const ULONGLONG t0 = GetTickCount64(); GetTickCount64() - t0 < ULONGLONG(ms); Sleep(4)) { each(float(GetTickCount64() - t0) / float(ms)); Shot(inside, true); RelightForGlow(); } return Rooms::solved - was; };
        const auto still = [](float) {};
        const Params keep = g.p; g.p.intensity = 0.0f; frames(700, still);
        std::printf("rooms          brightness 0: the game's beam %.2f\n", Rooms::beam); Check(Rooms::beam == 1.0f, "with no sunlight drawn the rooms keep the game's");
        int n = frames(1500, [&](float t) { g.p.intensity = 5.15f * t; }); const int after = frames(700, still);
        std::printf("               dragged from 0 to the most in 1.5 s: lit again %d times on the way, %d after; the game's beam %.2f\n", n, after, Rooms::beam); Check(n + after <= 2 && Rooms::beam == 0.0f, "a drag lights the rooms again once it rests");
        n = frames(1500, [&](float t) { g.p.intensity = 0.05f + 0.15f * t; }); const float mid = (frames(700, still), Rooms::beam);
        std::printf("               dragged through the low end: lit again %d times on the way; the game's beam %.2f with the sunlight at %.2f\n", n, mid, g.p.intensity); Check(n == 0, "not once while the slider moves");
        g.p.intensity = 4.12f; frames(700, still); IDirect3DTexture9* const depth = Game::depth;
        n = frames(2500, [&](float t) { Game::depth = t < 0.8f ? nullptr : depth; }); std::printf("               no depth for 2 s (a new resolution): lit again %d times\n", n); Check(n == 0, "a short gap lights nothing again");
        n = frames(12000, [&](float) { Game::depth = nullptr; }); std::printf("               no depth for 12 s (the game's Edge Smoothing): lit again %d times, the game's beam %.2f, state %d\n", n, Rooms::beam, static_cast<int>(g.state)); Check(Rooms::beam == 1.0f && n == 1, "with nothing drawn the rooms get the game's sunbeam back, once");
        Game::depth = depth; n = frames(900, still); std::printf("               the depth back: lit again %d times, the game's beam %.2f\n", n, Rooms::beam); Check(Rooms::beam == 0.0f && n == 1, "and lose it when the sunlight is drawn again");
        const auto lotWas = Game::lot; Game::lot = nullptr; n = frames(12000, still); std::printf("               no walls for 12 s (Lamp updates not Instant): lit again %d times, the game's beam %.2f\n", n, Rooms::beam); Check(Rooms::beam == 1.0f && n == 1, "the same without the lot's walls");
        Game::lot = lotWas; frames(900, still); SolveRoomsWith({}); std::printf("               turned off: the game's beam %.2f\n", Rooms::beam); Check(Rooms::beam == 1.0f, "turned off, the game's is back"); g.p = keep; settled(inside);
    }
    if (only.empty() || only == "state") {
        g.p.softGlow = g.p.lightShafts = g.p.dustAmount = 0.6f, compareState = true; for (const auto& v : views) settled(v.cam); compareState = false, g.p.softGlow = g.p.lightShafts = g.p.dustAmount = 0.0f;
        std::printf("%-14s compared %d times, %d values changed\n", "device state", statesCompared, statesChanged); Check(statesCompared > 0 && statesChanged == 0, "the device is left as the game had it");
    }
    if (only.empty() || only == "time") {
        IDirect3DQuery9 *q = nullptr; dev->CreateQuery(D3DQUERYTYPE_EVENT, &q);
        const auto run = [&](bool on) { effectOn = on; const Mat vp = View(inside); const auto t0 = std::chrono::steady_clock::now(); for (int i = 0; i < 300; i++) dev->BeginScene(), Look(inside, vp), dev->EndScene(); q->Issue(D3DISSUE_END); while (q->GetData(nullptr, 0, D3DGETDATA_FLUSH) == S_FALSE) {} return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 300; };
        for (const bool full : {false, true}) { g.p.softGlow = g.p.lightShafts = g.p.dustAmount = full ? 0.6f : 0.0f; settled(inside); run(true); const double off = run(false), on = run(true); std::printf("time %s: %.3f ms a frame without, %.3f with\n", full ? "all on " : "patches", off, on); }
        q->Release();
    }
