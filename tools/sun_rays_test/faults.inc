        // faults that were found once: each scene fails on the code before its fix
        std::vector<Spot> near1; for (double z = 2.6; z < 5.4; z += 0.08) for (double x = 2.6; x < 5.8; x += 0.08) near1.push_back({x, 0.0, z});
        const auto share = [&](const Camera& cam, const std::vector<Spot>& at, float over) { // of the places on the screen, how many are lit
            const Picture with = Shot(cam, true); int lit = 0, n = 0; for (const float v : LightAt(cam, at, with, Shot(cam, false))) n += v >= 0, lit += v > over; return n ? float(lit) / n : -1.0f; };
        const auto cloth = [](Soup& q) { Box(q, -1.2, 0.4, 0.10, 1.2, 2.5, 0.13); }; // both halves of a curtain drawn shut
        const Camera down{{4.2, 2.9, 4.6}, {4.2, 0.0, 4.5}}; // the floor before the window, which is off the screen
        if (of({"swap"})) {
            // an arch put where a window stood has its very matrix
            fresh(); rooms([](auto&) {}); const size_t f = put(frame(0.0, 0), 4.0, 2.0, 0, 0), p = put(pane, 4.0, 2.0, 0, 0, true); settled(inside), Sleep(300), settled(inside);
            things[f].shown = things[p].shown = false;
            const size_t a = put([](Soup& q) { Box(q, -1.0, 0, -0.1, -0.8, 2.6, 0.1); Box(q, 0.8, 0, -0.1, 1.0, 2.6, 0.1); for (int i = 0; i < 32; i++) { const double x = -0.8 + 0.05 * i, m = x + 0.025; Box(q, x, 1.4 + std::sqrt(0.64 - m * m), -0.1, x + 0.05, 2.6, 0.1); } }, 4.0, 2.0, 0, 0);
            rooms([](auto& t) { t.edges[0].glazed = false, t.edges[0].kind = RtLampProxy::kArchCut, t.edges[0].o.sill = 0.0f; }); settled(inside), Sleep(300), settled(inside), Sleep(300);
            const auto round = [](double x, double y) { return y < 1.4 ? std::min({x - 3.2, 4.8 - x, y + 1.0}) : 0.8 - std::hypot(x - 4.0, y - 1.4); };
            shape("an arch where a window was", inside, 2.3, 5.8, round, round, 0.1);
            things[a].shown = false; put([](Soup& q) { Box(q, -0.95, 0, -0.15, 0.95, 2.3, 0.1); }, 4.0, 2.0, 0, 0); Game::lotGen++; settled(inside), Sleep(300), settled(inside);
            Check(share(inside, near1, 0.05f) == 0.0f, "a door that fills an arch where a window was lets nothing in");
        }
        if (of({"moved"})) {
            // a window dragged along its wall in Build mode, and held over the floor: each picture has the light of the place it is in, and of no other
            const auto cells = [&](int at, int n = 1) { // the wall z = 2, a square at a time, with the window in the n from x = at (0: in none)
                rooms([&](auto& t) { const RtLampProxy::Edge e = t.edges[0]; t.edges[1].open = false, t.edges[1].kind = 0;
                    for (int x = 2; x < 6; x++) { RtLampProxy::Edge c = e; c.x0 = float(x), c.x1 = x + 1.0f, c.o.u0 = 0.0f, c.o.u1 = 1.0f; if (!at || x < at || x >= at + n) c.open = false, c.glazed = 0, c.kind = 0; if (x == 2) t.edges[0] = c; else t.edges.push_back(c); } });
                if (!at) return;
                auto l = std::make_shared<RtLampProxy::Lot>(*Game::lot); RtLampProxy::GlassPane q; q.c[0] = at + 0.5f * n, q.c[1] = 1.55f, q.c[2] = 2.0f, q.a1[0] = q.a2[1] = 1, q.h1 = 0.5f * n - 0.1f, q.h2 = 0.55f; l->panes.assign(1, q), Game::lot = l;
            };
            fresh(); cells(4);
            const size_t f = put([](Soup& q) { Box(q, -0.5, 0.9, -0.09, -0.4, 2.2, 0.09); Box(q, 0.4, 0.9, -0.09, 0.5, 2.2, 0.09); Box(q, -0.4, 0.9, -0.09, 0.4, 1.0, 0.09); Box(q, -0.4, 2.1, -0.09, 0.4, 2.2, 0.09); Box(q, -0.4, 1.5, -0.05, 0.4, 1.6, 0.05); }, 4.5, 2.0, 0, 0);
            const size_t p = put([](Soup& q) { const double a[3] = {-0.42, 0.95, 0}, u[3] = {0.84, 0, 0}, v[3] = {0, 1.2, 0}; Quad(q, a, u, v); }, 4.5, 2.0, 0, 0, true);
            settled(inside), Sleep(300);
            const auto look = [&](const Picture& with) { return LightAt(inside, near1, with, Shot(inside, false)); };
            const auto carry = [&](double x, double z) { things[f].at = things[p].at = Place(x, 0, z, 0); };
            const auto off = [&](const std::vector<float>& a, const std::vector<float>& b) { int n = 0; for (size_t i = 0; i < a.size(); i++) n += a[i] >= 0 && b[i] >= 0 && std::fabs(a[i] - b[i]) > 0.25f; return n; };
            const auto lit = [](const std::vector<float>& a) { return int(std::count_if(a.begin(), a.end(), [](float v) { return v > 0.25f; })); };
            const auto was = look(settled(inside)); Game::moving = true; int worst = 0, plain = 0, ghost = 0; std::vector<float> then = was;
            for (const int x : {3, 4, 5, 3, 5, 4}) { // each step: the first pictures there, against the one of the window at rest
                std::vector<std::vector<float>> first; carry(x + 0.5, 2.0), cells(x);
                for (int i = 0; i < 6; i++) first.push_back(look(Shot(inside, true)));
                Sleep(300); const auto rest = look(settled(inside)); Save(file("moved-" + std::to_string(x)), Shot(inside, true)); Check(g.picks.size() == 1, "one window gives light");
                for (const auto& v : first) { (&v == &first[0] ? plain : worst) = std::max(&v == &first[0] ? plain : worst, off(v, rest)); int old = 0; for (size_t i = 0; i < v.size(); i++) old += v[i] > 0.1f && rest[i] >= 0 && rest[i] < 0.03f && then[i] > 0.25f; ghost = std::max(ghost, old); }
                std::printf("%-14s to x = %d: %d places lit at rest; %d off in the first picture, %d after it, %d by the place it left\n", "moved", x, lit(rest), plain, worst, ghost); then = rest;
                Check(lit(rest) > 60, "a window moved along its wall lets the sun in there");
            }
            carry(4.5, 2.0), cells(4), settled(inside), Sleep(300); Check(off(look(settled(inside)), was) == 0, "back where it was, it has the light it had"); Check(ghost == 0, "no light stays where a moved window was"); Check(plain <= lit(was) * 2 / 5 && worst <= lit(was) / 12, "its light is there in the first picture, and has its bars in the next");
            carry(4.0, 5.0), cells(0); int held = 0; for (int i = 0; i < 80; i++) { const Picture with = Shot(inside, true); if (i % 8 == 0) held = std::max(held, lit(look(with))); Sleep(10); }
            carry(4.6, 5.2); for (int i = 0; i < 80; i++) { const Picture with = Shot(inside, true); if (i % 8 == 0) held = std::max(held, lit(look(with))); Sleep(10); }
            Check(held == 0, "a window held over the floor lets nothing in");
            carry(4.5, 2.0), cells(4); Shot(inside, true); const auto back = look(Shot(inside, true)); Game::moving = false; settled(inside), Sleep(300); const auto rest = look(settled(inside));
            std::printf("%-14s held: %d places lit; put back: %d off at once, %d a moment later\n", "moved", held, off(back, was), off(rest, was)); Check(off(rest, was) <= lit(was) / 12 && off(back, was) <= lit(was) / 12, "and put back, it has the light it had");
            // carried about and sold there, then a new one from the catalogue: nobody tells at first that it is in the hand
            const auto dark = [&](int n) { int most = 0; for (int i = 0; i < n; i++) { const Picture with = Shot(inside, true); if (i % 4 == 0) most = std::max(most, lit(look(with))); Sleep(10); } return most; };
            Game::moving = true, cells(0); for (int i = 0; i < 12; i++) carry(3.0 + 0.2 * i, 4.0 + 0.1 * i), Shot(inside, true), Shot(inside, true);
            things[f].shown = things[p].shown = false; Shot(inside, true); Game::moving = false; const int sold = dark(90); const size_t kept = WindowBars::Windows().size();
            things[f].shown = things[p].shown = true, carry(3.4, 5.4); int fresh1 = dark(12); Game::moving = true; carry(3.6, 5.4), fresh1 = std::max(fresh1, dark(60)); carry(4.5, 2.0), cells(4); Shot(inside, true); const auto bought = look(Shot(inside, true)); Game::moving = false;
            std::printf("%-14s sold in the hand: %d places lit after it, %zu windows known; bought: %d lit in the hand, %d off once set in\n", "moved", sold, kept, fresh1, off(bought, was));
            Check(sold == 0 && kept == 0, "a window sold while it was held off the walls leaves no light where it was carried");
            Check(fresh1 == 0 && off(bought, was) <= lit(was) / 12, "a new one lights nothing before it stands in a wall, and then all of its place");
            // the walls told again (a cell further on): the windows that stay keep what they saw of the lamps until each line is looked at again
            { settled(inside); int some = 12, none = 0; const float from[3] = {float(4.5 + kLotAt[0]), float(1.5 + kLotAt[1]), float(2.2 + kLotAt[2])}, at[3] = {float(4.0 + kLotAt[0]), float(2.0 + kLotAt[1]), float(4.5 + kLotAt[2])};
                const auto lot = g.lot; const SunWindows::Row r = g.picks[0].row; const float saw = LampInSight(*lot, r, from, at, 0.25f, some); RefreshMesh(*lot, g.meshGen + 1000); const float says = LampInSight(*lot, r, from, at, 0.25f, none);
                Check(saw != 0.25f && says == saw, "new walls do not make a lit window forget its lamps"); }
            // two squares wide, on by one and back: its middle is in an opening of the lot in both places
            fresh(); cells(3, 2);
            const size_t wf = put([](Soup& q) { Box(q, -1.0, 0.9, -0.09, -0.9, 2.2, 0.09); Box(q, 0.9, 0.9, -0.09, 1.0, 2.2, 0.09); Box(q, -0.9, 0.9, -0.09, 0.9, 1.0, 0.09); Box(q, -0.9, 2.1, -0.09, 0.9, 2.2, 0.09); Box(q, -0.05, 1.0, -0.05, 0.05, 2.1, 0.05); }, 4.0, 2.0, 0, 0);
            const size_t wp = put([](Soup& q) { const double a[3] = {-0.92, 0.95, 0}, u[3] = {1.84, 0, 0}, v[3] = {0, 1.2, 0}; Quad(q, a, u, v); }, 4.0, 2.0, 0, 0, true);
            settled(inside), Sleep(300); const auto wide = look(settled(inside)); Game::moving = true; int stray = 0; size_t most = 0;
            for (const int x : {4, 3, 4, 2, 3}) {
                things[wf].at = things[wp].at = Place(x + 1.0, 0, 2.0, 0), cells(x, 2); std::vector<std::vector<float>> seen; Shot(inside, true); for (int i = 0; i < 4; i++) seen.push_back(look(Shot(inside, true))), most = std::max(most, g.picks.size());
                const auto rest = look(settled(inside)); for (const auto& v : seen) { int n = 0; for (size_t i = 0; i < v.size(); i++) n += rest[i] >= 0 && rest[i] < 0.03f && v[i] > 0.1f; stray = std::max(stray, n); }
            }
            Game::moving = false; settled(inside), Sleep(300); const auto again = look(settled(inside));
            std::printf("%-14s two squares wide: %d places lit where it is not, at most %zu windows give light; back in its place %d of %d off\n", "moved", stray, most, off(again, wide), lit(wide));
            Check(lit(wide) > 60 && stray == 0 && most == 1 && off(again, wide) == 0, "a window two squares wide leaves nothing behind when it moves by one");
        }
        if (of({"night"})) {
            fresh(); rooms([](auto&) {}); put(frame(-9, 0), 4.0, 2.0, 0, 0), put(pane, 4.0, 2.0, 0, 0, true); const size_t c = put(cloth, 4.0, 2.0, 0, 0);
            settled(inside), Sleep(300), settled(inside), things[c].shown = false, settled(down); const float day = share(down, near1, 0.2f);
            GameClock(23.0f); for (int i = 0; i < 130; i++) Shot(down, true);
            GameClock(13.0f); const float first = share(down, near1, 0.2f); for (int i = 0; i < 60; i++) Shot(down, true); const float later = share(down, near1, 0.2f);
            // and one that is seen for the first time at night, then left
            GameClock(23.0f); things[c].shown = true; ObjectShadows::Release(); for (int i = 0; i < 40; i++) Shot(inside, true); things[c].shown = false; for (int i = 0; i < 40; i++) Shot(down, true); GameClock(13.0f); settled(down); const float met = share(down, near1, 0.2f);
            GameClock(23.0f); for (int i = 0; i < 40; i++) Shot(inside, true); GameClock(13.0f); settled(down); const float sold = share(down, near1, 0.2f); // (the camera sees that it is gone)
            std::printf("%-14s lit behind a shut curtain: by day %.2f, after the night %.2f and %.2f, met at night %.2f | sold at night %.2f\n", "night", day, first, later, met, sold);
            Check(day == 0 && first == 0 && later == 0 && met == 0, "a curtain that is out of sight goes on shutting the light out after a night");
            Check(sold > 0.1f, "one that was sold at night does not");
            things[c].shown = true; GameClock(13.0f); settled(inside), Sleep(300), settled(inside); GameClock(23.0f); for (int i = 0; i < 105; i++) Shot(inside, true);
            GameClock(13.0f); float worst = 0; for (int i = 0; i < 6; i++) worst = std::max(worst, share(inside, near1, 0.2f)); Check(worst == 0.0f, "from night to day at once, a shut curtain on the screen lets no light in");
        }
        if (of({"neighbour"})) {
            fresh(); rooms([](auto&) {}); { auto l = std::make_shared<RtLampProxy::Lot>(*Game::lot); l->worldToLot[3][0] += 60.0f; Game::lot = l, Game::lotGen++; } // (the lot the lamps run on is another one)
            put(frame(-9, 0), 4.0, 2.0, 0, -1), put(pane, 4.0, 2.0, 0, -1, true); settled(inside), Sleep(300), settled(inside);
            const float rest = share(inside, near1, 0.2f); Game::lotGen++; const float read = share(inside, near1, 0.2f);
            Check(rest > 0.1f && std::fabs(read - rest) < 0.02f, "a neighbour's window stays lit while the active lot is read again");
            fresh(); rooms([](auto&) {}); const size_t f = put(frame(-9, 0), 4.0, 2.0, 0, 0); put(pane, 4.0, 2.0, 0, 0, true); settled(inside), Sleep(300), settled(inside); const float open = share(inside, near1, 0.2f);
            things[f].shown = things[f + 1].shown = false; Shot(inside, true); rooms([](RtLampProxy::Story& t) { t.edges[0].open = false, t.edges[0].kind = 0; }); Shot(inside, true); const float gone = share(inside, near1, 0.2f);
            Check(open > 0.1f && gone == 0.0f, "a window that is sold takes its light with it at once");
        }
        if (of({"basement"})) {
            // the camera is down in a basement under the first room; nothing of the ground storey is drawn
            fresh(); rooms([](auto&) {}); const auto all = walls; walls.clear(); const double was[3] = {toSun[0], toSun[1], toSun[2]};
            { Soup s; const double a[3] = {2, -3, 2}, u[3] = {0, 0, 6}, v[3] = {7, 0, 0}; Quad(s, a, u, v); Wall w{Make(s, false), {0, 0, 0}, {0, -1, 0}, {0.55f, 0.55f, 0.55f, 1}}; w.cut = false; walls.push_back(w); }
            const Camera cam{{4.0, 2.5, 9.0}, {4.0, -3.0, 4.0}}; std::vector<Spot> under; for (double z = 2.2; z < 7.8; z += 0.1) for (double x = 2.2; x < 5.8; x += 0.1) under.push_back({x, -3.0, z});
            float most = 0; g.p.reach = 10.0f;
            for (const double up : {40.0, 55.0, 70.0}) { const double e = up * 3.14159265 / 180; toSun[0] = 0, toSun[1] = std::sin(e), toSun[2] = -std::cos(e), GameClock(13.0f), settled(cam), most = std::max(most, share(cam, under, 0.05f)); }
            g.p.reach = 6.0f, walls = all, std::memcpy(toSun, was, sizeof was), GameClock(13.0f);
            Check(most == 0.0f, "the sun does not go on through the floor into a basement");
        }
        if (of({"cellar"})) {
            // the same room under the ground: its walls come apart from the others, and stop the light as theirs do
            for (const bool wall : {false, true}) {
                fresh(); rooms([&](RtLampProxy::Story& t) { t.story = -1; if (wall) { RtLampProxy::Edge e = t.edges[2]; e.x0 = 2, e.x1 = 6, e.z0 = e.z1 = 3.2f, t.edges.push_back(e); } });
                { auto l = std::make_shared<RtLampProxy::Lot>(*Game::lot); RtLampProxy::Story over; over.w = l->stories[0].w, over.h = l->stories[0].h, over.plane = 3.0f; const size_t n = size_t(over.w) * over.h; over.floorY.assign(n, RtLampProxy::kNoFloor), over.ceil.assign(n, RtLampProxy::kNoFloor), over.roofed.assign(n, 0), over.room.assign(4 * n, 0);
                    l->basements = std::move(l->stories), l->stories = {over}; Game::lot = l, Game::lotGen++; }
                put(frame(0.0, 1.55), 4.0, 2.0, 0, 0), put(pane, 4.0, 2.0, 0, 0, true); settled(inside), Sleep(300);
                if (!wall) { shape("a cellar's window", inside, 2.3, 5.8, crossed); Check(g.rowCount > 0 && g.slots[0].story == -1 && g.slots[0].room > 0, "its room is known"); continue; }
                std::vector<Spot> before, behind; for (double x = 2.3; x < 5.8; x += 0.06) { for (double z = 2.3; z < 3.05; z += 0.06) before.push_back({x, 0.0, z}); for (double z = 3.4; z < 5.4; z += 0.06) behind.push_back({x, 0.0, z}); }
                settled(inside); const float lit = share(inside, before, 0.1f), past = share(inside, behind, 0.1f); std::printf("%-14s lit: %.3f of the floor before a wall, %.3f behind it\n", "cellar", lit, past); Check(lit > 0.02f && past >= 0 && past == 0.0f, "a cellar's inner wall stops the light");
            }
            // a lamp down there lights its window as one upstairs does
            const auto window = [&]() -> const Slot& { int at = 0; for (int k = 0; k < g.rowCount; k++) { float m[3]; MiddleOf(g.rows[k], m); if (g.slots[k].used && std::fabs(m[0] - 4.0f - kLotAt[0]) < 0.3f) at = k; } return g.slots[at]; };
            g.p.lampsOutside = 0.49f, GameClock(21.0f); const float at[3] = {4.2f, 2.2f, 2.8f}; for (int k = 0; k < 3; k++) Game::lampAt[k] = at[k] + float(kLotAt[k]);
            Game::lampRoom = 1, Game::lampStory = -1, Game::lampOn = true; settled(inside), Sleep(500), settled(inside); const float on = window().roomLight, out = window().lampNow.Most(); Game::lampOn = false; Sleep(200), settled(inside); const float off = window().roomLight;
            std::printf("%-14s its lamp: %.2f in the room and %.2f out of the window, %.2f when it is off\n", "cellar", on, out, off); Check(on > 0.1f && out > 0.05f && off < 0.01f, "a cellar's lamp counts");
            Game::lampRoom = Game::lampStory = 0, g.p.lampsOutside = 0.0f, GameClock(13.0f);
        }
        if (of({"porch"})) {
            // a roofed porch before the window: behind half walls it is a room to the game, and the light still comes in under its roof; behind whole walls it is one
            const double was[3] = {toSun[0], toSun[1], toSun[2]}; toSun[0] = 0.1, toSun[1] = std::sin(0.5), toSun[2] = -std::cos(0.5), GameClock(13.0f); // (low enough to come in under the roof)
            for (const int kind : {0, 1, 2}) {
                fresh(); rooms([&](RtLampProxy::Story& t) {
                    if (!kind) return;
                    for (int z = 0; z < 2; z++) for (int x = 2; x < 6; x++) { t.roofed[z * t.w + x] = 15, t.ceil[z * t.w + x] = 3.0f, t.floorY[z * t.w + x] = 0.0f; for (int q = 0; q < 4; q++) t.room[4 * (z * t.w + x) + q] = 3; }
                    const auto wall = [&](float x0, float z0, float x1, float z1) { RtLampProxy::Edge e; e.x0 = x0, e.z0 = z0, e.x1 = x1, e.z1 = z1, e.base = 0, e.foot = 0, e.topL = e.topM = e.topR = kind == 1 ? 0.9f : 3.0f; t.edges.push_back(e); };
                    for (int x = 2; x < 6; x++) wall(float(x), 0, float(x + 1), 0);
                    for (int z = 0; z < 2; z++) wall(2, float(z), 2, float(z + 1)), wall(6, float(z), 6, float(z + 1));
                });
                put(frame(0.0, 1.55), 4.0, 2.0, 0, 0), put(pane, 4.0, 2.0, 0, 0, true); settled(inside), Sleep(300), settled(inside);
                std::vector<Spot> floor; for (double x = 2.3; x < 5.8; x += 0.06) for (double z = 2.4; z < 5.8; z += 0.06) floor.push_back({x, 0.0, z});
                const float lit = share(inside, floor, 0.1f); std::printf("%-14s %s: %.3f of the floor lit, %d windows, %zu rooms open to the air\n", "porch", kind == 0 ? "none" : kind == 1 ? "half walls" : "whole walls", lit, g.rowCount, g.airRooms.size());
                static float open = 0; if (kind == 0) open = lit;
                Check(kind == 0 ? lit > 0.03f && g.airRooms.empty() : kind == 1 ? lit > 0.2f * open && g.airRooms.size() == 1 : lit <= 0.0f && g.airRooms.empty(), "a window onto a porch");
            }
            std::memcpy(toSun, was, sizeof was), GameClock(13.0f);
        }
        if (of({"cutwall"})) {
            // a wall across the light, which the camera cuts 0.3 m over the floor: the sun lights its face, never the cut
            fresh(); rooms([](RtLampProxy::Story& t) { RtLampProxy::Edge e = t.edges[2]; e.x0 = 2, e.x1 = 6, e.z0 = e.z1 = 3.2f, t.edges.push_back(e); });
            put(frame(-9, 0), 4.0, 2.0, 0, 0); put(pane, 4.0, 2.0, 0, 0, true); put([](Soup& q) { Box(q, -2.0, 0, -0.075, 2.0, 0.3, 0.075); }, 4.0, 3.2, 0, -1); std::memcpy(things.back().colour, walls[6].colour, sizeof walls[6].colour);
            settled(high), Sleep(300), settled(high); std::vector<Spot> cut, before, behind;
            for (double x = 2.4; x < 5.7; x += 0.05) { for (const double z : {3.17, 3.2, 3.24}) cut.push_back({x, 0.3, z}); before.push_back({x, 0.0, 3.0}); for (double z = 3.4; z < 4.6; z += 0.1) behind.push_back({x, 0.0, z}); }
            const float on = share(high, cut, 0.1f), face = share(front, before, 0.4f), past = share(high, behind, 0.1f); Save(file("cutwall"), Shot(high, true));
            std::printf("%-14s lit: %.3f of the cut, %.3f of the floor before the wall, %.3f behind it\n", "cutwall", on, face, past); Check(on == 0.0f && face > 0.2f && past == 0.0f, "a wall the camera cuts low takes no sun on the cut");
        }
        if (of({"upstairs"})) {
            // a house on a low foundation while the camera shows only the foundation: nothing of the windows over it is drawn, and neither is their light, in the air or below
            fresh(); rooms([](auto&) {}); put(frame(-9, 0), 4.0, 2.0, 0, 0); put(pane, 4.0, 2.0, 0, 0, true); g.p.lightShafts = 0.6f;
            const auto storey = [&](bool hole) { auto l = std::make_shared<RtLampProxy::Lot>(*Game::lot); if (l->stories.size() == 1) { RtLampProxy::Story f = l->stories[0]; l->stories[0].story = 1; for (auto& e : f.edges) e.open = false, e.kind = 0, e.foot = e.base = -0.75f, e.topL = e.topM = e.topR = 0.0f; for (float& y : f.floorY) y = -0.75f; l->stories.insert(l->stories.begin(), f); }
                l->stories[1].removed.assign(144, hole ? 15 : 0); Game::lot = l, Game::lotGen++; };
            const auto changed = [&] { settled(front), Sleep(300); const Picture with = settled(front), without = Shot(front, false); int n = 0; for (size_t i = 0; i < with.size(); i++) n += std::abs(int(with[i] >> 8 & 255) - int(without[i] >> 8 & 255)) > 2; return n; };
            storey(false); Game::shownStory = 1; settled(inside), Sleep(300), settled(inside); const int seen = changed(); Game::shownStory = 0; const int hidden = changed(); storey(true); g.p.lightShafts = 0.0f; const int through = changed(); g.p.lightShafts = 0.6f; Game::shownStory = 9; const int back = changed(); g.p.lightShafts = 0.0f;
            std::printf("%-14s pixels lit: %d, %d with its storey hidden, %d through a hole in its floor, %d shown again\n", "upstairs", seen, hidden, through, back); Check(seen > 5000 && hidden == 0 && through > 0 && back > 5000, "a window on a storey the camera hides gives no light where no window is");
            // a storey over another, its floor open somewhere else: what comes in low over the floor stays on it (the first 0.2 m of it were not looked at, and let a line of light down)
            fresh(); rooms([](auto& t) { t.edges[0].o.sill = 0.0f; }); const auto all = walls; walls.clear();
            { Soup s; const double a[3] = {-6, -3, -6}, u[3] = {0, 0, 24}, v[3] = {24, 0, 0}; Quad(s, a, u, v); Wall w{Make(s, false), {0, 0, 0}, {0, -1, 0}, {0.55f, 0.55f, 0.55f, 1}}; w.cut = false; walls.push_back(w); }
            put([](Soup& q) { Box(q, -1.0, 0, -0.09, -0.9, 2.2, 0.09); Box(q, 0.9, 0, -0.09, 1.0, 2.2, 0.09); Box(q, -0.9, 2.1, -0.09, 0.9, 2.2, 0.09); }, 4.0, 2.0, 0, -1);
            put([](Soup& q) { const double a[3] = {-0.95, 0.01, 0}, u[3] = {1.9, 0, 0}, v[3] = {0, 2.14, 0}; Quad(q, a, u, v); }, 4.0, 2.0, 0, -1, true);
            const auto below = [&](int from, int to, bool cellar) { // (cellar: the two are a basement and the ground floor. from, to: the squares of the row before the window whose floor is taken out)
                auto l = std::make_shared<RtLampProxy::Lot>(*own); l->stories = Game::lot->stories; RtLampProxy::Story f = l->stories.back(); l->stories.assign(2, f); l->stories[1].story = 1, l->stories[1].removed.assign(144, 0);
                for (auto& e : l->stories[0].edges) e.open = false, e.kind = 0, e.foot = e.base = -3.0f, e.topL = e.topM = e.topR = 0.0f;
                for (float& y : l->stories[0].floorY) y = -3.0f;
                l->stories[0].story = 0, l->stories[0].plane = -3.0f, l->stories[0].removed.assign(144, 0); for (int x = from; x < to; x++) l->stories[1].removed[2 * 12 + x] = 15;
                l->stories[1].removed[6 * 12 + 7] = 15; if (cellar) { l->stories[0].story = -1, l->stories[1].story = 0, l->groundRemoved.swap(l->stories[1].removed), l->basements.assign(1, l->stories[0]), l->stories.erase(l->stories.begin()); }
                const int low = cellar ? -1 : 0; Game::lot = l, Game::lotGen++; Game::shownStory = low;
                const Camera cam{{4.2, 1.2, 8.2}, {4.0, -3.0, 4.6}}; std::vector<Spot> at; for (double z = 2.1; z < 7.6; z += 0.04) for (double x = 2.1; x < 5.8; x += 0.04) at.push_back({x, -3.0, z});
                Game::shownStory = low + 1, settled(cam), Game::shownStory = low; // (seen once: a window that was never drawn sends nothing down)
                settled(cam), Sleep(300); const Picture with = settled(cam); Save(file(from == to ? "below-shut" : "below-open"), with); int lit = 0; for (const float v : LightAt(cam, at, with, Shot(cam, false))) lit += v > 0.05f; return lit; };
            const int line = below(0, 0, false), open = below(3, 5, false), shut = below(0, 0, true), stairs = below(3, 5, true); Game::shownStory = 9; walls = all;
            std::printf("%-14s places lit on a cellar's floor: %d under a whole floor, %d under the hole over its stairs\n", "upstairs", shut, stairs); Check(shut == 0 && stairs > 100, "the light falls down the stairs to a cellar");
            std::printf("%-14s places lit on the floor below: %d with a hole elsewhere, %d with one before the window\n", "upstairs", line, open); Check(line == 0 && open > 100, "a floor with a hole elsewhere lets no light down beside the window");
        }
        if (of({"awning"})) {
            // a roof 2.4 m up and 2.6 m deep over a glass door, which only the game's shadow map has: at 60 degrees all of the glass is in its shade
            fresh(); rooms([](auto&) {}); const Shape old = outside; const double was[3] = {toSun[0], toSun[1], toSun[2]};
            { Soup s; Box(s, 2, 3, 2, 9, 3.1, 8); Box(s, 5.5, 2.4, -0.6, 10.5, 2.5, 2); outside = Make(s, false); }
            put([](Soup& q) { Box(q, -0.75, 0, -0.09, -0.65, 2.2, 0.09); Box(q, 0.65, 0, -0.09, 0.75, 2.2, 0.09); Box(q, -0.65, 0, -0.09, 0.65, 0.2, 0.09); Box(q, -0.65, 2.1, -0.09, 0.65, 2.2, 0.09); }, 7.65, 2.0, 0, -1);
            put([](Soup& q) { const double a[3] = {-0.7, 0.15, 0}, u[3] = {1.4, 0, 0}, v[3] = {0, 2.0, 0}; Quad(q, a, u, v); }, 7.65, 2.0, 0, -1, true);
            std::vector<Spot> in; for (double z = 2.2; z < 6.0; z += 0.1) for (double x = 6.2; x < 8.8; x += 0.1) in.push_back({x, 0.0, z});
            toSun[0] = 0, toSun[1] = std::sin(1.047), toSun[2] = -std::cos(1.047), GameClock(13.0f); settled(second), Sleep(300), settled(second);
            for (auto& w : WindowBars::g.windows) w.door = true; WindowBars::g.version++; for (Slot& s : g.slots) s.roofCover = -1.0f; settled(second); Save(file("awning"), Shot(second, true));
            const float covered = share(second, in, 0.2f); outside = old, std::memcpy(toSun, was, sizeof was), GameClock(13.0f);
            std::printf("%-14s %.3f of the floor lit under it\n", "awning", covered); Check(covered < 0.05f, "an awning over a glass door keeps the sun out");
        }
        if (of({"stairwell"})) {
            // a window upstairs, a hole in the floor before it with a railing at its side, and the floor below, looked at from upstairs: what falls through the hole
            // keeps its shape whichever storey the camera shows, and the stairs that stand in the hole stop it
            constexpr double low = -3.0; const auto all = walls; walls.clear(); const float reach = g.p.reach; g.p.reach = 14.0f;
            { Soup s; const double a[3] = {-6, low, -6}, u[3] = {0, 0, 24}, v[3] = {24, 0, 0}; Quad(s, a, u, v); Wall w{Make(s, false), {0, 0, 0}, {0, -1, 0}, {0.55f, 0.55f, 0.55f, 1}}; w.cut = false; walls.push_back(w); }
            size_t first = 0;
            const auto house = [&](int shown) {
                fresh(); parts.clear(); rooms([](auto& t) { t.edges[0].o.u0 = 0.45f, t.edges[0].o.u1 = 0.55f, t.edges[0].o.sill = 0.0f; }); // (the lot tells of a slit where the window is 1.8 m wide)
                auto l = std::make_shared<RtLampProxy::Lot>(*Game::lot); RtLampProxy::Story f = l->stories[0]; l->stories[0].story = 1, l->stories[0].removed.assign(144, 0);
                for (int z = 2; z < 4; z++) for (int x = 2; x < 4; x++) l->stories[0].removed[z * 12 + x] = 15;
                for (auto& e : f.edges) e.open = false, e.kind = 0, e.foot = e.base = -3.0f, e.topL = e.topM = e.topR = 0.0f;
                for (float& y : f.floorY) y = -3.0f; for (float& y : f.ceil) y = std::min(y, 0.0f);
                f.plane = -3.0f; l->stories.insert(l->stories.begin(), f); Game::lot = l, Game::lotGen++;
                first = things.size();
                put([](Soup& q) { Box(q, -1.0, 0, -0.09, -0.9, 2.2, 0.09); Box(q, 0.9, 0, -0.09, 1.0, 2.2, 0.09); Box(q, -0.9, 2.1, -0.09, 0.9, 2.2, 0.09); }, 4.0, 2.0, 0, -1);
                put([](Soup& q) { const double a[3] = {-0.95, 0.01, 0}, u[3] = {1.9, 0, 0}, v[3] = {0, 2.14, 0}; Quad(q, a, u, v); }, 4.0, 2.0, 0, -1, true);
                put([](Soup& q) { Box(q, -0.03, 0, -1.0, 0.03, 1.0, 1.0); }, 4.0, 3.0, 0, -1); // (the railing)
                Game::shownStory = shown; for (size_t i = first; i < things.size(); i++) things[i].shown = shown > 0;
            };
            const auto show = [&](bool up) { Game::shownStory = up; for (size_t i = first; i < things.size(); i++) things[i].shown = up; };
            const Camera down{{4.2, 5.0, 10.0}, {3.4, -1.5, 4.0}}; std::vector<Spot> at; for (double z = 4.2; z < 6.4; z += 0.05) for (double x = 0.6; x < 4.6; x += 0.05) at.push_back({x, low, z});
            const auto seen = [&](const char* name) { settled(down), Sleep(300), settled(down); const Picture with = settled(down); Save(file(name), with); return LightAt(down, at, with, Shot(down, false)); };
            // the sun's way back up from each place: past what stands in the hole, through it, past the railing, to the window. m to the nearest edge, below 0 where something shuts it
            const double kx = lightNow[0] / lightNow[1], kz = -lightNow[2] / lightNow[1];
            const auto open = [&](const Spot& p, const std::function<double(double, double, double)>& below) {
                const auto on = [&](double y, double& x, double& z) { x = p.x + (y - low) * kx, z = p.z - (y - low) * kz; };
                double x, z, d = p.x - 2.08; on(0, x, z); d = std::min(d, box(x, z, 2, 2, 4, 4)); on(-0.2, x, z); d = std::min(d, box(x, z, 2, 2, 4, 4)); // (the wall below, and the floor 0.2 m thick)
                const double wy = low + (p.z - 2) / kz; on(wy, x, z); d = std::min(d, box(x, wy, 3.1, 0.0, 4.9, 2.1));
                const double ry = low + (4 - p.x) / kx; on(ry, x, z); d = std::min(d, -box(z, ry, 2, 0, 4, 1));
                for (double y = low + 0.02; y < 0; y += 0.02) on(y, x, z), d = std::min(d, below(x, y, z));
                return d;
            };
            const auto like = [&](const char* what, const std::vector<float>& v, const std::function<double(double, double, double)>& below) {
                int lit = 0, wrong = 0, dark = 0; Spot bad{}; float got = 0;
                for (size_t i = 0; i < v.size(); i++) { if (v[i] < 0) continue; const double d = open(at[i], below); if (std::fabs(d) < 0.1) continue; (d > 0 ? lit : dark)++; if (d > 0 ? v[i] < 0.5f : v[i] > 0.12f) if (!wrong++) bad = at[i], got = v[i]; }
                std::printf("%-14s %s: %d places in the light, %d out of it, %d wrong", "stairwell", what, lit, dark, wrong); if (wrong) std::printf(" (first at %.2f %.2f: %.2f)", bad.x, bad.z, got); std::printf("\n");
                Check(dark > 200 && wrong <= (lit + dark) / 200, what);
            };
            const auto apart = [&](const std::vector<float>& a, const std::vector<float>& b) { int n = 0; for (size_t i = 0; i < a.size(); i++) n += a[i] >= 0 && b[i] >= 0 && std::fabs(a[i] - b[i]) > 0.1f; return n; };
            const auto nothing = [](double, double, double) { return 9.0; };
            // the lot as it comes in, with the storey hidden: nothing of it was drawn yet
            house(0); int guessed = 0; for (const float v : seen("stairwell-never-shown")) guessed += v > 0.05f;
            std::printf("%-14s places lit from a storey that was never shown: %d\n", "stairwell", guessed); Check(guessed == 0, "a storey that was never shown sends no light down");
            // shown while the camera looks elsewhere: its window is no more known than before
            { const Camera away{{4.2, 1.6, 7.5}, {4.2, 1.2, 14.0}}; show(true); settled(away), Sleep(300), settled(away); show(false); int n = 0; for (const float v : seen("stairwell-away")) n += v > 0.05f;
              std::printf("%-14s places lit after the storey was shown with its window out of sight: %d\n", "stairwell", n); Check(n == 0, "a window that was not drawn yet sends no light down, whatever was shown"); }
            // shown, and hidden again
            show(true); const auto up = seen("stairwell-shown"); like("the storey shown", up, nothing);
            show(false); const auto hid = seen("stairwell-hidden"); like("the storey hidden again", hid, nothing); std::printf("%-14s places that changed with the storey: %d\n", "stairwell", apart(up, hid)); Check(apart(up, hid) < 8, "the light below is the same whichever storey is shown");
            // the railing is sold while the storey shows, and does not come back with the storey hidden
            show(true); things[first + 2].shown = false; settled(down); things.pop_back(); const auto sold = seen("stairwell-sold"); show(false); const auto after = seen("stairwell-sold-hidden");
            std::printf("%-14s without the railing: %d places changed, %d more with the storey hidden\n", "stairwell", apart(up, sold), apart(sold, after)); Check(apart(up, sold) > 100 && apart(sold, after) < 8, "what is sold upstairs takes its shadow with it");
            // stairs in the hole: 16 steps up toward the far side, with the storey shown and hidden
            house(1); { Soup q; Box(q, -1.0, -0.19, -0.0625, 1.0, 0, 0.0625); Parts p{Make(q, true), {}, {0.4f, 0.3f, 0.2f, 1}}; for (int i = 0; i < 16; i++) p.at.push_back({3.0f + kLotAt[0], -0.1875f * i + kLotAt[1], 3.9375f - 0.125f * i + kLotAt[2], 1, 0, 0}); parts.push_back(p); }
            const auto steps = [](double x, double y, double z) { return -std::min({x - 2, 4 - x, z - 2, 4 - z, (z - 4) * 1.5 - y}); }; // (shut to the ground: no light gets between them)
            const auto stairs = seen("stairwell-steps"); like("stairs", stairs, steps); show(false); const auto below = seen("stairwell-steps-hidden"); like("stairs, the storey hidden", below, steps);
            { const size_t n = ObjectShadows::Count(); const uint32_t v = ObjectShadows::s.version; for (int i = 0; i < 96; i++) Shot(down, true); std::printf("%-14s %zu objects noted, %u changes of the notes in 96 frames\n", "stairwell", n, ObjectShadows::s.version - v); Check(ObjectShadows::s.version == v, "stairs stay noted however the game deals them out"); }
            { // another model of them, as the camera goes away or comes back: the one goes only when the other is noted
              show(true); settled(down); const Parts was = parts[0]; size_t least = 99;
              for (int turn = 0; turn < 8; turn++) { Soup q; Box(q, -1.0, -0.19, -0.0625, 1.0, 0, 0.0625); parts[0].shape = Make(q, true); for (int i = 0; i < 40 + turn; i++) Shot(down, true), least = std::min(least, ObjectShadows::Count()); }
              std::printf("%-14s another model of the stairs, 8 times: %zu objects noted at the least\n", "stairwell", least); parts[0] = was; Check(least >= 19, "stairs keep their shadow while the game takes another model of them"); }
            parts.clear(); const auto gone = seen("stairwell-steps-gone"); like("the stairs taken away", gone, nothing);
            // a panel that goes down along the middle of the hole: one mesh, turned a quarter and sheared
            house(1); { Soup q; Box(q, 0, 0, -0.04, 2.0, 1.0, 0.04); parts.push_back({Make(q, true), {{3.0f + kLotAt[0], kLotAt[1], 2.0f + kLotAt[2], 0, -1.5f, 1}}, {0.4f, 0.3f, 0.2f, 1}}); }
            like("a panel on a slope", seen("stairwell-panel"), [](double x, double y, double z) { const double foot = (2 - z) * 1.5; return -std::min({z - 2, 4 - z, y - foot, foot + 1 - y, 9.0 * (0.05 - std::fabs(x - 3))}); });
            parts.clear(), walls = all, Game::shownStory = 9, g.p.reach = reach;
        }
        if (of({"raised"})) {
            // the soft glow of a house on a foundation, whose sides stand on the same lines as the walls: a shut inner wall stops it
            fresh(); const double was[3] = {toSun[0], toSun[1], toSun[2]}; toSun[0] = -0.75, toSun[1] = 0.8, toSun[2] = -0.6, GameClock(13.0f);
            const auto shut = [](RtLampProxy::Story& t) { t.edges[5].open = false, t.edges[1].open = false, t.edges[1].kind = 0; };
            std::vector<Spot> next; for (double z = 2.2; z < 6.0; z += 0.1) for (double x = 6.2; x < 8.0; x += 0.1) next.push_back({x, 0.0, z});
            const auto glow = [&] { g.p.softGlow = 1.0f, settled(second), Sleep(200); const Picture with = settled(second); g.p.softGlow = 0.0f; double sum = 0; int n = 0; for (const float v : LightAt(second, next, with, settled(second))) if (v >= 0) sum += v, n++; return sum / std::max(n, 1); };
            rooms(shut); const double ground = glow(); rooms(shut);
            { auto l = std::make_shared<RtLampProxy::Lot>(*Game::lot); RtLampProxy::Story f = l->stories[0]; l->stories[0].story = 1, f.plane = -1.0f; for (float& y : f.floorY) y = -1.0f; f.edges.resize(5);
              for (auto& e : f.edges) e.open = false, e.kind = 0, e.foot = e.base = -1.0f, e.topL = e.topM = e.topR = 0.0f; l->stories.insert(l->stories.begin(), f), Game::lot = l, Game::lotGen++; }
            const double raised = glow(); std::memcpy(toSun, was, sizeof was), GameClock(13.0f);
            std::printf("%-14s glow behind a shut wall: %.4f on the ground, %.4f on a foundation\n", "raised", ground, raised); Check(ground < 0.01 && raised < 0.01, "a shut wall stops the glow in a house on a foundation too");
            int wrong = 0;
            for (int k = 0; k < 400; k++) { // an arch upstairs, from the floor up, on lots at some heights of a world
                RtLampProxy::Lot l; l.worldToLot[3][1] = -(20.0f + 0.173f * k); RtLampProxy::Story a; a.w = a.h = 12; RtLampProxy::Edge e; e.x0 = 2, e.z0 = 2, e.x1 = 6, e.z1 = 2, a.edges.push_back(e);
                RtLampProxy::Story b = a; b.story = 1, b.edges[0].base = b.edges[0].foot = 3.0f, b.edges[0].topL = b.edges[0].topM = b.edges[0].topR = 6.0f, l.stories = {a, b};
                const float at[3] = {4, 3.0f - l.worldToLot[3][1], 2}; float mid[3], y = -1; RtLampProxy::ToLot(l, at, mid); wrong += WindowReach::StoryOf(l, mid, mid[1], y) != &l.stories[1];
            }
            Check(wrong == 0, "an arch upstairs stands on its own storey");
        }
        if (of({"lamps"})) {
            // dusk: a lit room throws its lamp light on the yard, whether or not a window's sunlight is on the screen too
            fresh(); rooms([](auto&) {}); Game::lampOn = true; const float at[3] = {4.0f, 2.2f, 3.6f}; for (int i = 0; i < 3; i++) Game::lampAt[i] = at[i] + float(kLotAt[i]);
            g.p.lampsOutside = 1.0f; const Camera yard{{4.0, 2.5, -2.9}, {4.0, 0.0, -2.6}}; std::vector<Spot> ground; for (double z = -3.0; z < 1.6; z += 0.1) for (double x = 2.5; x < 5.6; x += 0.1) ground.push_back({x, 0.0, z});
            const auto spill = [&](float hour) { GameClock(hour), g.roofTick = 0, settled(yard), Sleep(520); const Picture with = settled(yard); float most = 0; for (const float v : LightAt(yard, ground, with, Shot(yard, false))) most = std::max(most, v); return most; };
            const float dusk = spill(19.15f), night = spill(20.5f); std::printf("%-14s on the yard at dusk %.2f, at night %.2f\n", "lamps", dusk, night);
            Check(night > 0.1f && dusk > 0.02f && dusk < night, "lamp light falls on the yard from dusk on");
            // where it falls: on every place that sees the lamps' middle through the opening, on no other
            fresh(); rooms([](auto&) {}); put(frame(-9, 0), 4.0, 2.0, 0, 0), put(pane, 4.0, 2.0, 0, 0, true); settled(inside), Sleep(300), settled(inside);
            std::vector<Spot> fine; for (double z = -4.0; z < 1.7; z += 0.08) for (double x = 1.0; x < 7.0; x += 0.08) fine.push_back({x, 0.0, z});
            const Camera over{{4.0, 7.0, -3.5}, {4.0, 0.0, -1.0}};
            const auto falls = [&](const char* what, const std::function<double(const double*, const Spot&)>& clear) { // clear: m from a place to the shadow of what stands in the way, below 0 in it
                settled(over), Sleep(200); const Picture with = settled(over); Save(file(what), with); const auto v = LightAt(over, fine, with, Shot(over, false));
                double at[3] = {}, size = 0; for (int i = 0; i < g.rowCount; i++) { float m[3]; MiddleOf(g.rows[i], m); if (g.slots[i].used && std::fabs(m[0] - 4.0f - kLotAt[0]) < 0.3f && std::fabs(m[2] - 2.0f - kLotAt[2]) < 0.3f) { size = g.slots[i].lamp.size; for (int k = 0; k < 3; k++) at[k] = m[k] + g.slots[i].lamp.at[k] - kLotAt[k]; } }
                int lit = 0, dark = 0, wrong = 0; Spot bad{}; float got = 0, most = 0;
                for (size_t i = 0; i < fine.size(); i++) {
                    if (v[i] < 0) continue;
                    const double f = (2.0 - fine[i].z) / (at[2] - fine[i].z), x = fine[i].x + (at[0] - fine[i].x) * f, y = at[1] * f, d = std::min(box(x, y, 3.1, 1.0, 4.9, 2.1), clear(at, fine[i]));
                    if (std::fabs(d) < 0.06 + size * f) continue; // (the soft edge)
                    (d > 0 ? lit : dark)++; if (d > 0) most = std::max(most, v[i]);
                    const double far2 = std::pow(at[0] - fine[i].x, 2) + at[1] * at[1] + std::pow(at[2] - fine[i].z, 2); if (d > 0 ? far2 < 40 && v[i] < 0.02f : v[i] > 0.012f) if (!wrong++) bad = fine[i], got = v[i];
                }
                std::printf("%-14s %d places in the light, %d out of it, %d wrong, most %.2f, from (%.2f %.2f %.2f), %.2f wide", what, lit, dark, wrong, most, at[0], at[1], at[2], size); if (wrong) std::printf(" (first at %.2f %.2f: %.3f)", bad.x, bad.z, got); std::printf("\n");
                Check(lit > 100 && dark > 300 && wrong <= (lit + dark) / 200, what);
            };
            falls("lamp outside", [](const double*, const Spot&) { return 9.0; });
            // a post in the yard has its own shadow; a cloth before the window takes all of the light
            const size_t post = put([](Soup& q) { Box(q, -0.2, 0, -0.1, 0.2, 2.6, 0.1); }, 4.3, 0.5, 0, -1); settled(over);
            falls("a post in it", [](const double* at, const Spot& s) { double d = 9.0; for (double z = 0.4; z <= 0.6; z += 0.05) if (s.z < z) { const double f = (z - s.z) / (at[2] - s.z), x = s.x + (at[0] - s.x) * f; d = std::min(d, std::fabs(x - 4.3) - 0.2); } return s.z > 0.3 && s.z < 0.7 && std::fabs(s.x - 4.3) < 0.4 ? 0.0 : d; });
            things[post].shown = false; put([](Soup& q) { Box(q, -1.2, 0.4, 0.3, 1.2, 2.5, 0.33); }, 4.0, 2.0, 0, 0); settled(inside), Sleep(300);
            { settled(over); const Picture with = settled(over); float most = 0; for (const float v : LightAt(over, fine, with, Shot(over, false))) most = std::max(most, v); std::printf("%-14s %.3f outside behind a closed curtain\n", "lamps", most); Check(most < 0.012f, "a closed curtain keeps the lamps' light in"); }
            // a wall with a window across the yard: with a room behind it the light stays out, with none it goes on
            const auto across = [&](bool room) {
                fresh(); rooms([&](auto& t) { RtLampProxy::Edge e = t.edges[0]; e.z0 = e.z1 = 1.0f, e.kind = RtLampProxy::kWindowCut; t.edges.push_back(e); for (int x = 2; x < 6; x++) { t.roofed[x] = room ? 15 : 0; for (int q = 0; q < 4; q++) t.room[4 * x + q] = room ? 3 : 0; } });
                settled(over), Sleep(300); const Picture with = settled(over); float most = 0; for (const float v : LightAt(over, fine, with, Shot(over, false))) most = std::max(most, v); return most;
            };
            const float into = across(true), through = across(false); std::printf("%-14s behind a second window: %.3f in a room, %.3f in the open\n", "lamps", into, through);
            Check(into < 0.012f && through > 0.04f, "the lamps' light goes out, and does not come in again");
            // its cost, over most of the picture
            fresh(); rooms([](auto&) {}); settled(over), Sleep(300), settled(over);
            const auto cost = [&](bool on) { effectOn = on; const Mat vp = View(over); IDirect3DQuery9* end = nullptr; dev->CreateQuery(D3DQUERYTYPE_EVENT, &end); const auto t0 = std::chrono::steady_clock::now(); for (int i = 0; i < 600; i++) dev->BeginScene(), Look(over, vp), dev->EndScene(); end->Issue(D3DISSUE_END); while (end->GetData(nullptr, 0, D3DGETDATA_FLUSH) == S_FALSE) {} end->Release(); return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 600; };
            cost(true); const double none = cost(false), some = cost(true); std::printf("time lamps  : %.3f ms a frame without, %.3f with\n", none, some);
            g.p.lampsOutside = 0.0f, Game::lampOn = false, GameClock(13.0f);
        }
        if (of({"moon"})) {
            // the moon's light: from the moon's place, while the game's own night light and its shadow map come from nearly overhead
            fresh(); rooms([](auto&) {}); put(frame(0.0, 1.55), 4.0, 2.0, 0, 0), put(pane, 4.0, 2.0, 0, 0, true); settled(inside), Sleep(300), settled(inside);
            const Shape old = outside; double own[3] = {0.15, 0.97, -0.1}; Unit(own); std::memcpy(Game::nightLight, own, sizeof own); g.p.moonlight = 1.0f; GameClock(23.0f);
            std::vector<Spot> fine; for (double z = 2.4; z < 5.0; z += 0.06) for (double x = 2.3; x < 5.8; x += 0.06) fine.push_back({x, 0.0, z});
            const auto cover = [&](const std::function<void(Soup&)>& f) { Soup q; Box(q, 2, 3, 2, 9, 3.1, 8); f(q); outside = Make(q, false); for (Slot& w : g.slots) w.roofCover = -1.0f; };
            const auto lightOf = [&](const char* what) { settled(inside); Sleep(200); const Picture with = settled(inside); if (what) Save(file(what), with); return LightAt(inside, fine, with, Shot(inside, false)); };
            float full = 0;
            const auto lands = [&](const char* what, const std::function<double(double, double)>& open) {
                const auto v = lightOf(what); int lit = 0, dark = 0, wrong = 0; Spot at{}; float got = 0; if (full == 0) for (const float x : v) full = std::max(full, x);
                for (size_t k = 0; k < fine.size(); k++) {
                    if (v[k] < 0 && v[k] == -1.0f) continue;
                    const double t = (fine[k].z - 2.0) / -toMoon[2], d = open(fine[k].x + toMoon[0] * t, toMoon[1] * t); if (std::fabs(d) < 0.1) continue;
                    (d > 0 ? lit : dark)++; if (d > 0 ? v[k] < 0.55f * full : v[k] > 0.15f * full) if (!wrong++) at = fine[k], got = v[k];
                }
                std::printf("%-14s %d places in the light, %d out of it, %d wrong, peak %.2f", what, lit, dark, wrong, full); if (wrong) std::printf(" (first at %.2f %.2f: %.2f)", at.x, at.z, got); std::printf("\n");
                Check(lit > 30 && dark > 100 && wrong <= (lit + dark) / 100, what);
            };
            lands("moonlight", crossed);
            cover([](Soup& q) { Box(q, 0, 2.5, 0.8, 8, 2.6, 2); }); lands("moon and eave", [&](double x, double y) { return std::min(crossed(x, y), 1.45 - y); });
            {   // a window's first look at a map drawn before the window was known, without the eave (UnseenDraws): the next frame's look is a full one too
                const Shape eave = outside; const auto want = lightOf(nullptr); cover([](Soup&) {}); Shot(inside, true); outside = eave; const Picture next = Shot(inside, true); const auto got = LightAt(inside, fine, next, Shot(inside, false));
                float off = 0; for (size_t k = 0; k < fine.size(); k++) if (want[k] >= 0 && got[k] >= 0) off = std::max(off, std::fabs(got[k] - want[k]));
                std::printf("%-14s a frame after a look without the eave: off by %.2f of the moonlight\n", "moon and eave", off / full); Check(off < 0.05f * full, "one look at a map that lacks the roof is made good in the next frame");
            }
            cover([](Soup& q) { Box(q, -4, 0, -3, 8, 5, -2); }); lands("moon and house", [&](double x, double y) { return std::min(crossed(x, y), y - 1.5); });
            cover([](Soup&) {});
            const auto peak = [&] { lightOf(nullptr), lightOf(nullptr); float most = 0; for (const float x : lightOf(nullptr)) most = std::max(most, x); return most; };
            const auto lamp = [&](float x, float z, int room) { const float at[3] = {x, 2.2f, z}; for (int k = 0; k < 3; k++) Game::lampAt[k] = at[k] + float(kLotAt[k]); Game::lampRoom = room, Game::lampOn = true; };
            lamp(4.2f, 4.5f, 1); const float lit = peak(); lamp(6.6f, 3.4f, 2); const float next = peak(); Game::lampOn = false; const float off = peak();
            std::printf("%-14s the moon in a lit room %.2f, beside a lit one %.2f, the lamp out %.2f\n", "moon and lamps", lit, next, off);
            Check(lit < 0.08f * full && next > 0.8f * full && off > 0.8f * full, "a lamp takes the moon's light out of its own room alone");
            // the lamp goes on and off again: the moon's light and the lamp's change over one after the other, in about a second
            g.p.lampsOutside = 0.49f; bool both = false; const auto slot = [&]() -> const Slot& { int at = 0; for (int k = 0; k < g.rowCount; k++) { float m[3]; MiddleOf(g.rows[k], m); if (g.slots[k].used && std::fabs(m[0] - 4.0f - kLotAt[0]) < 0.3f) at = k; } return g.slots[at]; };
            const auto change = [&](bool on) { lamp(4.2f, 4.5f, 1), Game::lampOn = on; const ULONGLONG t0 = GetTickCount64(); while (GetTickCount64() - t0 < 2500) { Shot(inside, true); const Slot& w = slot(); both |= w.moon > kMoonGone && w.lamp.Most() > 0.05f; if (on ? w.lamp.Most() > 0.9f * w.lampNow.Most() && w.moon <= kMoonGone && w.lampNow.Most() > 0.0f : w.moon > 0.9f && w.lamp.Most() < 0.05f) break; } return static_cast<int>(GetTickCount64() - t0); };
            const int gone = change(true), back = change(false); std::printf("%-14s lamp on after %d ms, the moon back after %d ms%s\n", "moon and lamps", gone, back, both ? ", both at once" : "");
            Check(gone < 1500 && back < 1500 && !both, "a window changes from the moon's light to its room's and back"); g.p.lampsOutside = 0.0f;
            std::memset(Game::nightLight, 0, sizeof own); Game::lampRoom = 0, g.p.moonlight = 0.0f, outside = old; GameClock(13.0f); settled(inside);
        }
        if (of({"claimed"})) {
            // Night Lighting makes the draws of furniture, curtains, plants and glass itself and skips the game's: what stands in the light casts its shadow all the same
            const bool was = nightLighting; const auto under = [&](double x, double y, double z) { const double k = y / lightNow[1]; return Spot{x - lightNow[0] * k, 0.0, z - lightNow[2] * k}; }; // (where the light through a place meets the floor)
            const std::vector<Spot> at{under(3.8, 0.5, 2.6), under(3.8, 1.2, 2.6), under(3.25, 1.5, 2.1), under(3.65, 1.4, 2.0)}; std::vector<float> spot[2], all[2];
            for (const bool night : {false, true}) {
                nightLighting = night; fresh(); rooms([](auto&) {}); put(frame(-9, 0), 4.0, 2.0, 0, 0), put(pane, 4.0, 2.0, 0, 0, true); put([](Soup& q) { Box(q, -1.2, 0, 0.10, -0.6, 2.5, 0.13); }, 4.0, 2.0, 0, 0); // a curtain drawn back
                put([](Soup& q) { Box(q, -0.25, 0, -0.25, 0.25, 0.85, 0.25); }, 3.8, 2.6, 0, -1), put([](Soup& q) { Box(q, -0.15, 0.85, -0.15, 0.15, 1.6, 0.15); }, 3.8, 2.6, 0, -1); // a statue on its pedestal
                things[put([](Soup& q) { for (int i = 0; i < 3; i++) { const double t = i * 1.047, a[3] = {-0.3 * std::cos(t), 0.3, -0.3 * std::sin(t)}, u[3] = {0.6 * std::cos(t), 0, 0.6 * std::sin(t)}, v[3] = {0, 0.9, 0}; Quad(q, a, u, v); } }, 4.45, 2.6, 0, -1)].leaf = true;
                settled(inside), Sleep(300); const Picture with = settled(inside), without = Shot(inside, false); Save(file(night ? "claimed-night" : "claimed-game"), with);
                spot[night] = LightAt(inside, at, with, without), all[night] = LightAt(inside, near1, with, without);
                std::printf("%-14s %s: behind the pedestal %.2f, the statue %.2f, the curtain %.2f, beside them %.2f, %d objects noted\n", "claimed", night ? "drawn by Night Lighting" : "drawn by the game", spot[night][0], spot[night][1], spot[night][2], spot[night][3], int(ObjectShadows::Count()));
                const auto dark = [&](int i) { return spot[night][i] >= 0 && spot[night][i] < 0.05f; }; Check(dark(0) && dark(1) && dark(2) && spot[night][3] > 0.6f, night ? "what Night Lighting draws casts its shadow" : "what the game draws casts its shadow");
            }
            int n = 0, off = 0; for (size_t i = 0; i < near1.size(); i++) if (all[0][i] >= 0 && all[1][i] >= 0) n++, off += std::fabs(all[0][i] - all[1][i]) > 0.03f;
            std::printf("%-14s %d of %d places differ\n", "claimed", off, n); Check(n > 300 && off == 0, "the light is the same whoever makes the draws, through the leaves of a plant too"); nightLighting = was;
        }
        if (of({"lampshade"})) { // a table lamp near the window, its own shade round it: its light goes on through the window, but not through a shut curtain
            const bool was = nightLighting; nightLighting = true;
            for (const double back : {0.45, 0.9}) {
                fresh(); rooms([](auto&) {}); put(frame(-9, 0), 4.0, 2.0, 0, 0), put(pane, 4.0, 2.0, 0, 0, true); settled(inside), Sleep(300), settled(inside);
                Game::lampOn = true; const float at[3] = {4.0f, 1.5f, float(2.0 + back)}; for (int i = 0; i < 3; i++) Game::lampAt[i] = at[i] + float(kLotAt[i]);
                g.p.lampsOutside = 1.0f; GameClock(20.5f); const Camera over{{4.0, 7.0, -3.5}, {4.0, 0.0, -1.0}}; std::vector<Spot> fine; for (double z = -4.0; z < 1.7; z += 0.08) for (double x = 1.0; x < 7.0; x += 0.08) fine.push_back({x, 0.0, z});
                const auto sum = [&] { settled(inside), Sleep(300), settled(over), Sleep(300); const Picture with = settled(over); double s = 0; for (const float v : LightAt(over, fine, with, Shot(over, false))) if (v > 0.012f) s += v; return s; };
                const double bare1 = sum();
                put([](Soup& q) { Box(q, -0.18, 1.36, -0.18, -0.17, 1.64, 0.18); Box(q, 0.17, 1.36, -0.18, 0.18, 1.64, 0.18); Box(q, -0.17, 1.36, -0.18, 0.17, 1.64, -0.17); Box(q, -0.17, 1.36, 0.17, 0.17, 1.64, 0.18); Box(q, -0.03, 0.8, -0.03, 0.03, 1.36, 0.03); }, 4.0, 2.0 + back, back * 2.0, -1);
                const double shaded = sum(); put([](Soup& q) { Box(q, -1.2, 0.4, 0.2, 1.2, 2.5, 0.23); }, 4.0, 2.0, 0, 0); const double shut = sum();
                std::printf("%-14s the lamp %.2f m from the glass: light outside %.1f, with its shade %.1f, behind a shut curtain %.2f\n", "lampshade", back, bare1, shaded, shut);
                Check(bare1 > 1 && shaded > 0.9 * bare1, "a lamp's own shade does not stop its light"); Check(shut == 0, "a shut curtain beside a lamp does");
                g.p.lampsOutside = 0.0f, Game::lampOn = false, GameClock(13.0f);
            }
            nightLighting = was;
        }
        if (of({"walker"})) { // the hair of a Sim (bones, no morph stream: noted as any object) walks through the light and out of the picture; the floor stays in it
            const Camera look{{4.0, 2.9, 5.6}, {4.0, 0.0, 3.9}}; fresh(); rooms([](auto&) {}); { const size_t any = put([](Soup& q) { Box(q, -0.1, 0, -0.1, 0.1, 0.1, 0.1); }, 4.0, 5.0, 0, -1); settled(look); things[any].shown = false; settled(look); }
            auto& info = WindowBars::g.shaders[objVs].info; const auto was = info; info.skinned = true; ObjectShadows::Release();
            const auto light = [&] { settled(look), Sleep(300); const Picture with = settled(look); return LightAt(look, near1, with, Shot(look, false)); }; const auto before = light(); int wrong = 0, most = 0;
            for (const double z : {2.7, 3.0, 3.3}) for (const int way : {1, -1}) {
                const size_t head = put([](Soup& q) { Box(q, -0.15, 1.3, -0.15, 0.15, 1.6, 0.15); }, 4.0, z, 0, -1);
                for (int i = 0; i < 300; i++) { // 1.4 m a second at 60 frames
                    things[head].at = Place(4.0 + way * 0.0233 * i, 0, z); const Mat all = Mul(View(look), things[head].at); double lo = 9;
                    for (int c = 0; c < 8; c++) { const double p[3] = {c & 1 ? .15 : -.15, c & 2 ? 1.6 : 1.3, c & 4 ? .15 : -.15}; double h[4]; for (int r = 0; r < 4; r++) h[r] = all.m[r * 4] * p[0] + all.m[r * 4 + 1] * p[1] + all.m[r * 4 + 2] * p[2] + all.m[r * 4 + 3]; lo = std::min(lo, std::max(std::fabs(h[0]), std::fabs(h[1])) / std::max(h[3], 1e-3)); }
                    if (lo > 1.0) break;
                    Shot(look, true);
                }
                things[head].shown = false; const auto after = light(); most = std::max(most, int(ObjectShadows::Count())); for (size_t i = 0; i < before.size(); i++) wrong += before[i] >= 0 && after[i] >= 0 && std::fabs(before[i] - after[i]) > 0.15f; ObjectShadows::Release();
            }
            std::printf("%-14s six walks: %d places of the floor left wrong, %d objects noted at most\n", "walker", wrong, most); Check(wrong == 0, "what walked out of the picture leaves no shadow behind"); info = was;
        }
        if (of({"models"})) { // many things change to their far model in one frame, more than are read in one: the shadow of each stays until its other model is read
            fresh(); rooms([](RtLampProxy::Story& t) { t.edges[0].o.u0 = 0.03f, t.edges[0].o.u1 = 0.97f, t.edges[0].o.sill = 0.05f; for (float& h : t.edges[0].o.head) h = 2.95f; });
            for (int i = 0; i < 48; i++) for (int away = 0; away < 2; away++) { const size_t k = put([&](Soup& q) { Box(q, -0.03, 0, -0.01 - 0.0001 * i, 0.03, 3.0, 0.01 + 0.0002 * i + (away ? 0.001 : 0.0)); }, 2.8 + 0.05 * i, 2.35, 0, -1); (away ? things[k].from : things[k].to) = 6.0; }
            const Camera close{{4.3, 2.2, 6.4}, {4.3, 0.15, 3.6}}, afar{{4.3, 4.6, 9.6}, {4.3, 0.15, 3.6}};
            const auto lit = [&](const Picture& with) { int n = 0; const auto v = LightAt(afar, spots, with, Shot(afar, false)); for (size_t i = 0; i < v.size(); i++) n += spots[i].x < 5.8 && v[i] > 0.3f; return n; };
            settled(close), Sleep(300), settled(close); int most = 0; for (int f = 0; f < 10; f++) most = std::max(most, lit(Shot(afar, true))); const int rest1 = lit(settled(afar));
            std::printf("%-14s %d places lit while the models are read, %d after\n", "models", most, rest1); Check(most <= rest1 + 4, "no light flashes through while many things change their model");
        }
        if (of({"crowd"})) {
            // more things in the next room than are kept: what stands before the window still counts
            fresh(); rooms([](auto&) {}); put(frame(-9, 0), 4.0, 2.0, 0, 0), put(pane, 4.0, 2.0, 0, 0, true); settled(inside), Sleep(300), settled(inside); const size_t first = things.size();
            { Soup q; Box(q, -0.01, 0, -0.01, 0.01, 0.02, 0.01); const Shape s = Make(q, true); for (int i = 0; i < int(ObjectShadows::kMaxCasters) + 20; i++) things.push_back({s, Place(6.9 + 0.045 * (i % 40), 0, 2.4 + 0.05 * (i / 40), 0), {0.5f, 0.35f, 0.2f, 1}}); }
            for (int i = 0; i < 6; i++) Shot(second, true); for (size_t i = first; i < things.size(); i++) things[i].shown = false;
            const Camera floor{{4.0, 1.9, 3.9}, {4.0, 0.0, 3.85}}; for (int i = 0; i < 10; i++) Shot(floor, true); const float open = share(floor, near1, 0.2f);
            put([](Soup& q) { Box(q, -1.2, 0.4, 0.4, 1.2, 2.5, 0.43); }, 4.0, 2.0, 0, -1); settled(floor); const float shut = share(floor, near1, 0.2f);
            std::printf("%-14s %.2f of the floor lit, %.2f with a screen before the window\n", "crowd", open, shut); Check(open > 0.1f && shut == 0.0f, "a full list makes room for what stands in the light");
            // the curtain in a wall that is cut away was drawn longest ago of all
            fresh(); rooms([](auto&) {}); put(frame(-9, 0), 4.0, 2.0, 0, 0), put(pane, 4.0, 2.0, 0, 0, true); const size_t c = put(cloth, 4.0, 2.0, 0, 0); settled(inside), Sleep(300), settled(inside); settled(front); const size_t next = things.size();
            { Soup q; Box(q, -0.01, 0, -0.01, 0.01, 0.02, 0.01); const Shape s = Make(q, true); for (int i = 0; i < int(ObjectShadows::kMaxCasters) + 20; i++) things.push_back({s, Place(6.9 + 0.045 * (i % 40), 0, 2.4 + 0.05 * (i / 40), 0), {0.5f, 0.35f, 0.2f, 1}}); }
            things[c].shown = false; for (int i = 0; i < 6; i++) Shot(second, true); for (size_t i = next; i < things.size(); i++) things[i].shown = false; things[c].shown = true; settled(floor);
            Check(share(floor, near1, 0.2f) == 0.0f, "a full list keeps the curtain of a window that is cut away");
        }
