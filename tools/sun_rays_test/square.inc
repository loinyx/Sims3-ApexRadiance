        // what shares a window's place in the world: a model's origin is the middle of its square, half a metre off the wall, so a curtain on that wall and a chair or a table
        // in that square have the very matrix of the window. Each of these was wrong once
        if (of({"long", "table", "cutaway", "pleat", "blind", "same", "afar", "late", "hidden", "cupboard", "cupboard2", "address", "coarse", "copies", "inset", "faces", "flowers", "bay"})) {
            const auto start = [&](const std::function<void(RtLampProxy::Story&)>& r) { fresh(), rooms(r), bare(true); };
            const auto in = [&](const std::function<void(Soup&)>& f, int wall = 0, bool glass = false) {
                Soup q; f(q); for (Vert& e : q.v) e.p[2] -= 0.5;
                Thing t{Make(q, true), Mul(Place(4.0, 0, 2.0, 0), Mat{{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0.5, 0, 0, 0, 1}}), {0.5f, 0.35f, 0.2f, 1}}; t.glass = glass, t.wall = wall, things.push_back(t); return things.size() - 1; };
            const auto two = [&](const std::function<void(Soup&)>& nearer, const std::function<void(Soup&)>& farther, int wall = 0, bool glass = false) { const size_t a = in(nearer, wall, glass), b = in(farther, wall, glass); things[a].to = things[b].from = 9.0; return a; };
            const auto later = [&](ULONGLONG ms) { // as if that much time had gone by
                auto& w = WindowBars::g; w.sitesAt -= ms; for (auto& k : w.windows) k.seen -= ms; for (auto& [place, t] : w.things) { if (t.paneless) t.paneless -= ms; if (t.lacking) t.lacking -= ms; t.since -= ms; } };
            const auto rest = [&](const Camera& cam) { settled(cam), Sleep(300), settled(cam); };
            const auto dark = [&](const char* what, const Camera& cam, float faint = 0.12f) { std::vector<Spot> fine; for (double z = 2.4; z < 5.4; z += 0.06) for (double x = 2.3; x < 5.8; x += 0.06) fine.push_back({x, 0.0, z});
                const float s = share(cam, fine, faint); std::printf("%-14s %.4f of the floor lit\n", what, s); Check(s >= 0 && s < 0.002f, what); };
            const auto whole = [&](double x, double y) { return box(x, y, 3.1, 1.0, 4.9, 2.1); };
            const auto half = [&](double x, double y) { return box(x, y, 4.05, 1.0, 4.9, 2.1); };
            const auto arched = [](RtLampProxy::Story& t) { t.edges[0].glazed = false, t.edges[0].kind = RtLampProxy::kArchCut, t.edges[0].o.sill = 0.0f; };
            const auto arch = [](Soup& q) { Box(q, -1.0, 0, -0.1, -0.8, 2.6, 0.1); Box(q, 0.8, 0, -0.1, 1.0, 2.6, 0.1); for (int i = 0; i < 32; i++) { const double x = -0.8 + 0.05 * i, m = x + 0.025; Box(q, x, 1.4 + std::sqrt(0.64 - m * m), -0.1, x + 0.05, 2.6, 0.1); } };
            const auto archOpen = [](double x, double y) { return y < 1.4 ? std::min({x - 3.2, 4.8 - x, y + 1.0}) : 0.8 - std::hypot(x - 4.0, y - 1.4); };
            const auto filled = [](Soup& q) { Box(q, -0.95, 0, -0.15, 0.95, 2.3, 0.1); };
            const auto thing = [&](double x0, double x1, double y1, double z0, double z1) { return std::pair{std::function<void(Soup&)>([=](Soup& q) { Box(q, x0, 0.0, z0, x1, y1, z1); }), std::function<double(double, double)>([=](double x, double y) { // the open window less its shadow
                double shut = 9.0; const double kx = lightNow[0] / lightNow[2], ky = -lightNow[1] / lightNow[2]; for (double z = z0; z <= z1; z += 0.01) shut = std::min(shut, -box(x + kx * z, y - ky * z, 4 + x0, -1.0, 4 + x1, y1)); return std::min(whole(x, y), shut); })}; };
            const auto none = [](auto&) {};
            if (of({"long"})) {
                start(none); in(frame(-9, 0)), in(pane, 0, true); shape("a window", inside, 2.3, 5.8, whole);
                in([](Soup& q) { Box(q, -1.15, 0.02, 0.03, -0.75, 2.4, 0.13); Box(q, 0.75, 0.02, 0.03, 1.15, 2.4, 0.13); Box(q, -1.15, 2.2, 0.03, 1.15, 2.5, 0.13); }); rest(inside);
                shape("curtains down to the floor", inside, 2.3, 5.8, [&](double x, double y) { return box(x, y, 3.25, 1.0, 4.75, 2.1); });
            }
            if (of({"table"})) {
                start(none); in(frame(0.0, 1.55)), in(pane, 0, true); shape("a cross before a table", inside, 2.3, 5.8, crossed);
                const size_t t = in([](Soup& q) { Box(q, -0.4, 0.40, 0.15, 0.4, 0.42, 0.85); }, -1, true); things[t].og = true; rest(inside); shape("a glass table", inside, 2.3, 5.8, crossed);
                rest(front); shape("a glass table, wall cut away", front, 2.3, 5.8, crossed); things[t].shown = false; rest(inside); shape("the table sold", inside, 2.3, 5.8, crossed);
            }
            if (of({"cutaway"})) {
                start(none); in(frame(0.0, 1.55)), in(pane, 0, true), in([](Soup& q) { Box(q, -0.2, 0, 0.25, 0.2, 0.45, 0.6); }, -1); shape("a chair in the square", inside, 2.3, 5.8, crossed); later(5300);
                rest(front); Game::lotGen++; rest(front), rest(front); shape("the lot read, wall cut away", front, 2.3, 5.8, crossed); later(6000); rest(front); shape("and later", front, 2.3, 5.8, crossed);
            }
            if (of({"pleat", "blind"})) {
                for (const bool folds : {true, false}) {
                    if (!of({folds ? "pleat" : "blind"})) continue;
                    start(none); in(frame(0.0, 1.55)), in(pane, 0, true); shape("before it is shut", inside, 2.3, 5.8, crossed);
                    const size_t c = in([&](Soup& q) { if (folds) for (int i = 0; i < 27; i++) Box(q, -1.08 + 0.08 * i, 0.85, i & 1 ? 0.04 : 0.06, -0.995 + 0.08 * i, 2.3, i & 1 ? 0.06 : 0.08); else Box(q, -1.05, 0.9, 0.03, 1.05, 2.25, 0.07); });
                    rest(inside); dark(folds ? "a shut curtain" : "a shut blind", inside, 0.2f); // (it hangs 3 cm inside of the wall, and a thin line of the sun, a tenth as bright, gets in under it)
                     things[c].shown = false; rest(inside), rest(inside); shape(folds ? "the curtain sold" : "the blind sold", inside, 2.3, 5.8, crossed);
                }
            }
            if (of({"same"})) {
                start(none); const size_t f = in(frame(0.0, 1.55)); in(pane, 0, true); rest(inside), later(5300), settled(inside); things[f].shown = false; in(frame(-9, 0)); rest(inside); shape("a window for another", inside, 2.3, 5.8, whole);
            }
            if (of({"afar"})) { // near and far models
                Camera away = high; away.eye[0] = 7.5, away.eye[1] = 7.5, away.eye[2] = 11;
                const auto go = [&](const Camera& a, const Camera& b) { for (int i = 0; i <= 40; i++) { Camera c = a; for (int k = 0; k < 3; k++) c.eye[k] += (b.eye[k] - a.eye[k]) * i / 40, c.at[k] += (b.at[k] - a.at[k]) * i / 40; Shot(c, true); } Sleep(300); };
                const auto curtain = [](Soup& q) { Box(q, -1.1, 0.5, 0.03, 0.0, 2.4, 0.13); };
                start(none); two([&](Soup& q) { frame(-9, 0)(q); for (int i = 0; i < 6; i++) Box(q, -1.0, 0.9, -0.09, -0.92, 2.2, 0.09); }, frame(-9, 0)), two(pane, pane, 0, true);
                shape("near", inside, 2.3, 5.8, whole); later(5300), go(inside, away); shape("far", away, 2.3, 5.8, whole);
                const size_t c = two([&](Soup& q) { curtain(q), curtain(q); }, curtain); rest(away); shape("a curtain put up from afar", away, 2.3, 5.8, half); go(away, inside); shape("seen from near", inside, 2.3, 5.8, half);
                go(inside, away); things[c].shown = things[c + 1].shown = false; rest(away), rest(away); shape("sold from afar", away, 2.3, 5.8, whole); go(away, inside); shape("near again", inside, 2.3, 5.8, whole);
                // a far model that is some of the near one's own meshes
                start(none); in(frame(-9, 0)), in(pane, 0, true); const size_t b = in([](Soup& q) { Box(q, -0.11, 1.0, -0.05, 0.11, 2.1, 0.05); Box(q, -0.9, 1.44, -0.05, 0.9, 1.66, 0.05); }); things[b].to = 9.0;
                shape("bars, near", inside, 2.3, 5.8, crossed); later(5300), go(inside, away); shape("not drawn from afar", away, 2.3, 5.8, crossed); rest(away), later(5300), rest(away); shape("and 5 s later", away, 2.3, 5.8, crossed);
                things[b].to = 1e9, rest(away), rest(away); things[b].shown = false, rest(away), rest(away); shape("bars sold from afar", away, 2.3, 5.8, whole);
            }
            if (of({"flowers"})) { // flowers before the house reach through its wall; the window is not drawn while that is cut away
                start(none); in(frame(0.0, 1.55)), in(pane, 0, true); put([](Soup& q) { Box(q, -1.15, 0.0, -0.3, -1.13, 0.05, -0.28); Box(q, 0.73, 2.15, 0.28, 0.75, 2.17, 0.3); }, 4.2, 2.0, 0, -1);
                rest(inside); shape("flowers before it", inside, 2.3, 5.8, crossed); later(5300), rest(front), rest(front); shape("its wall cut away", front, 2.3, 5.8, crossed); Game::lotGen++; rest(front), rest(front); shape("and the lot read", front, 2.3, 5.8, crossed);
            }
            if (of({"late"})) {
                start(arched); const size_t a = in(arch); shape("an arch", inside, 2.3, 5.8, archOpen, archOpen, 0.1); settled(front); things[a].shown = false; in(filled);
                rooms([](auto& t) { RtLampProxy::Edge d = t.edges[0], l = d, r = d; l.x1 = d.x0 = 3.0f, d.x1 = r.x0 = 5.0f, l.open = r.open = d.open = false, l.kind = r.kind = 0, d.glazed = 0, d.kind = RtLampProxy::kDoorCut, t.edges[0] = d, t.edges.push_back(l), t.edges.push_back(r); });
                rest(front), later(5500), rest(inside); dark("a solid door", inside);
            }
            if (of({"hidden"})) {
                start(arched); in(filled); rest(inside); dark("an arch filled in", inside); rest(front); Game::lotGen++; rest(front); dark("the lot read again", front);
            }
            if (of({"cupboard"})) {
                const auto [cup, want] = thing(-0.4, 0.4, 1.7, 0.3, 0.5);
                start(none); in(frame(-9, 0)), in(pane, 0, true); rest(inside), rest(front); in(cup, -1); rest(front); shape("a cupboard, wall cut away", front, 2.3, 5.8, want); rest(inside); shape("with the wall back", inside, 2.3, 5.8, want);
            }
            if (of({"cupboard2"})) {
                const auto [cup, want] = thing(-0.4, 0.4, 1.7, 0.6, 0.8); Camera off = front; for (int k = 0; k < 3; k++) off.eye[k] += 1.4 * (front.eye[k] - front.at[k]);
                start(none); in(frame(-9, 0)), in(pane, 0, true); const size_t a = two([&](Soup& q) { cup(q), cup(q); }, cup, -1); things[a].to = things[a + 1].from = 8.0;
                rest(inside), rest(front); shape("a cupboard", front, 2.3, 5.8, want); rest(off); shape("its far model", off, 2.3, 5.8, want);
            }
            if (of({"address"})) { // a window's buffers go, and another's get their place in memory
                const auto posted = [&](double at) { return [=](double x, double y) { return std::max(box(x, y, 3.1, 1.0, 4.0 + at - 0.11, 2.1), box(x, y, 4.0 + at + 0.11, 1.0, 4.9, 2.1)); }; };
                start(none); const size_t f = in(frame(0.0, 0)), p = in(pane, 0, true); shape("a post in the middle", inside, 2.3, 5.8, posted(0.0));
                const Shape old = things[f].shape; things[f].shown = things[p].shown = false; rest(inside); ObjectShadows::Release();
                for (int i = 0; i < 16; i++) dev->SetStreamSource(i, nullptr, 0, 0); dev->SetIndices(nullptr); const ULONG left = old.vb->Release(); old.ib->Release();
                size_t n = in(frame(0.45, 0)); for (int i = 0; i < 400 && things[n].shape.vb != old.vb; i++) things[n].shown = false, n = in(frame(0.45, 0));
                std::printf("%-14s the old buffer has %lu users left, the new one is %s\n", "address", left, things[n].shape.vb == old.vb ? "at its address" : "somewhere else");
                things[p].shown = true; Game::lotGen++; rest(inside), rest(inside); shape("a post at the side", inside, 2.3, 5.8, posted(0.45)); things[f].shape = things[n].shape, things.erase(things.begin() + f);
            }
            if (of({"coarse"})) { // a far model without glass, its pane painted on
                Camera away = high; away.eye[0] = 7.5, away.eye[1] = 7.5, away.eye[2] = 11;
                start(none); two([&](Soup& q) { frame(0.0, 1.55)(q); for (int i = 0; i < 6; i++) Box(q, -1.0, 0.9, -0.09, -0.92, 2.2, 0.09); }, [&](Soup& q) { frame(0.0, 1.55)(q); Box(q, -0.95, 0.95, -0.01, 0.95, 2.15, 0.01); });
                things[in(pane, 0, true)].to = 9.0; shape("its near model", inside, 2.3, 5.8, crossed); later(1500), settled(inside); rest(away); shape("its far one, no glass", away, 2.3, 5.8, crossed); later(5300), rest(away); shape("5 s later", away, 2.3, 5.8, crossed);
                rest(inside); Game::lotGen++; rest(inside), later(5300), rest(away), rest(away); shape("the lot read meanwhile", away, 2.3, 5.8, crossed);
                start(none); two(frame(0.0, 1.55), [](Soup& q) { Box(q, -1, 0, -0.1, -0.9, 2.2, 0.1); Box(q, 0.9, 0, -0.1, 1, 2.2, 0.1); Box(q, -1, 0, -0.1, 1, 1.0, 0.1); Box(q, -1, 2.1, -0.1, 1, 2.2, 0.1); }); in(pane, 0, true);
                shape("near, with glass", inside, 2.3, 5.8, crossed); later(1500), settled(inside); rest(away); shape("its far one, no bars", away, 2.3, 5.8, crossed);
                later(5300), rest(away); Game::lotGen++; rest(away), later(1500), rest(away), rest(away); shape("an edit from afar", away, 2.3, 5.8, crossed);
                Camera off = away; for (int k = 0; k < 3; k++) off.at[k] = 2 * away.eye[k] - away.at[k]; // the camera looks elsewhere for longer than an object is remembered
                const std::vector<Thing> were = things; for (Thing& t : things) t.shown = false;
                for (auto& [place, t] : WindowBars::g.things) t.frame -= 600, t.born -= 600;
                for (int i = 0; i < 130; i++) Shot(off, true);
                later(5300); Game::lotGen++; settled(off); things = were;
                rest(away), later(1500), rest(away), rest(away); shape("an edit while out of sight", away, 2.3, 5.8, crossed);
                start(none); in(frame(0.0, 0)), in(pane, 0, true); const float light = g.p.intensity; g.p.intensity = 0.0f; settled(inside); // no pass, no camera: as a world comes in
                Check(!WindowBars::g.windows.empty() && std::all_of(WindowBars::g.windows.begin(), WindowBars::g.windows.end(), [](const auto& w) { return w.farSeen == 0.0f; }), "no camera, no distance");
                g.p.intensity = light;
            }
            if (of({"copies"})) { // the game lets go of a near model's buffers and makes them again: one window is read twice, and a third time from its far model
                Camera away = high, off = high; away.eye[0] = 7.5, away.eye[1] = 7.5, away.eye[2] = 11, off.eye[0] = 10.2, off.eye[1] = 11, off.eye[2] = 17;
                const auto go = [&](const Camera& a, const Camera& b) { for (int i = 0; i <= 40; i++) { Camera c = a; for (int k = 0; k < 3; k++) c.eye[k] += (b.eye[k] - a.eye[k]) * i / 40, c.at[k] += (b.at[k] - a.at[k]) * i / 40; Shot(c, true); } Sleep(300); };
                const auto narrow = [&] { // (the lot says no more of a window in a diagonal wall than a pane 0.3 m wide)
                    start(none); auto l = std::make_shared<RtLampProxy::Lot>(*Game::lot); RtLampProxy::GlassPane q; q.c[0] = 4.0f, q.c[1] = 1.55f, q.c[2] = 2.0f, q.a1[0] = 1, q.a2[1] = 1, q.h1 = 0.15f, q.h2 = 0.65f; l->panes.push_back(q), Game::lot = l, Game::lotGen++; };
                size_t f = 0, p = 0; const auto made = [&](double to) { if (f) things[f].shown = things[p].shown = false; f = in([&](Soup& q) { frame(0.0, 1.55)(q); for (int i = 0; i < 6; i++) Box(q, -1.0, 0.9, -0.09, -0.92, 2.2, 0.09); }), p = in(pane, 0, true), things[f].to = things[p].to = to; };
                const auto coarse = [&](const std::function<void(Soup&)>& m) { const size_t a = in(m), b = in(pane, 0, true); things[a].from = things[b].from = 9.0; };
                narrow(), made(1e9); rest(off); shape("drawn fine from afar", off, 2.3, 5.8, crossed); later(5300), go(off, inside);
                coarse(frame(0.0, 1.55)), made(9.0); go(inside, away), go(away, inside), later(5300), rest(inside); shape("its buffers made again", inside, 2.3, 5.8, crossed);
                go(inside, away); shape("read three times", away, 2.3, 5.8, crossed); go(away, inside); shape("read three times, near", inside, 2.3, 5.8, crossed);
                // made again while the camera stands still, after its far model, which has no bars, was seen from farther off
                narrow(), f = 0, made(9.0), coarse([](Soup& q) { Box(q, -1, 0, -0.1, -0.9, 2.2, 0.1); Box(q, 0.9, 0, -0.1, 1, 2.2, 0.1); Box(q, -1, 0, -0.1, 1, 1.0, 0.1); Box(q, -1, 2.1, -0.1, 1, 2.2, 0.1); });
                rest(off), later(5300), go(off, inside), rest(inside); made(9.0); rest(inside), go(inside, away), later(5300), rest(away); shape("made again near, then afar", away, 2.3, 5.8, crossed);
                Check(std::any_of(g.picks.begin(), g.picks.end(), [](const Pick& k) { return k.win >= 0 && WindowBars::MeshOf(WindowBars::g.windows[k.win]).openShare < 0.9f; }), "the model with the bars stands");
            }
            if (of({"inset"})) { // a window with bars set into another object's bare frame, which has the more triangles
                start(none); in([&](Soup& q) { frame(-9, 0)(q); for (int i = 0; i < 20; i++) Box(q, -1.0, 0.9, -0.09, -0.92, 2.2, 0.09); }), in(pane, 0, true); put(frame(0.0, 1.55), 4.0, 2.0, 0, 0), put(pane, 4.0, 2.0, 0, 0, true); rest(inside);
                Check(std::any_of(g.picks.begin(), g.picks.end(), [](const Pick& k) { return k.win >= 0 && WindowBars::MeshOf(WindowBars::g.windows[k.win]).openShare < 0.9f; }), "bars set into a finer frame stand");
            }
            if (of({"bay"})) { // a window that stands out from its wall (here a box with a glass front): its glass is 0.38 m before the wall's own opening, and its seat catches the light
                const auto stands = [&](double out, double seat) { return std::function<void(Soup&)>([=](Soup& q) {
                    Box(q, -0.95, seat - 0.09, -out - 0.05, 0.95, seat, 0.1), Box(q, -0.95, 2.14, -out - 0.05, 0.95, 2.2, 0.1); // its seat and its roof
                    for (const double x : {-0.95, 0.9}) Box(q, x, seat, -out - 0.05, x + 0.05, 2.14, 0.1); // its sides
                    Box(q, -0.9, seat, -out - 0.05, 0.9, 1.0, -out + 0.05), Box(q, -0.9, 2.1, -out - 0.05, 0.9, 2.14, -out + 0.05); }); }; // its front's rails
                const auto front2 = [](double out) { return std::function<void(Soup&)>([=](Soup& q) { const double a[3] = {-0.9, 1.0, -out}, u[3] = {1.8, 0, 0}, v[3] = {0, 1.1, 0}; Quad(q, a, u, v); }); };
                struct Bay { const char* name; double out, seat, to; }; // to: how far along the wall its own opening goes (the third's is narrower than the bay)
                for (const Bay& one : {Bay{"a bay", 0.38, 0.94, 5.0}, Bay{"a deep bay", 0.8, 0.94, 5.0}, Bay{"a low bay", 0.38, 0.72, 4.6}}) {
                    const double out = one.out, seat = one.seat, to = one.to; const std::string name = one.name;
                    // from a place where the light meets the wall's own plane: the front, the box behind it, and the opening in the wall
                    const auto lets = [=](double x, double y, double from) { const double kx = lightNow[0] / lightNow[2], ky = -lightNow[1] / lightNow[2]; double d = 9.0;
                        const auto in2 = [&](double z, double x0, double y0, double x1, double y1) { if (z <= from) d = std::min(d, std::min({x + kx * z - x0, x1 - x - kx * z, y - ky * z - y0, y1 - y + ky * z})); };
                        in2(-out - 0.05, 3.1, 1.0, 4.9, 2.1), in2(-out + 0.05, 3.1, 1.0, 4.9, 2.1), in2(0.1, 3.1, seat, 4.9, 2.14), in2(-0.075, 3.0, seat, to, 2.2), in2(0.075, 3.0, seat, to, 2.2); return d; };
                    start([&](RtLampProxy::Story& t) { t.edges[0].o.sill = float(seat - 0.02), t.edges[0].o.u1 = float((to - 2.0) / 4.0); for (float& h : t.edges[0].o.head) h = 2.2f; }); const size_t box2 = in(stands(out, seat)); in(front2(out), 0, true);
                    rest(inside); if (out < 0.5) shape(name.c_str(), inside, 2.3, 5.8, [&](double x, double y) { return lets(x, y, 9.0); }, [](double, double) { return 9.0; }); else dark(name.c_str(), inside); // (at this hour the light in it gets no farther than its seat)
                    const Camera on{{4.4, 2.6, 2.9}, {4.0, seat, 1.9 - 0.5 * out}}; std::vector<Spot> spots; std::vector<double> want;
                    for (double z = -out + 0.08; z < 0.08; z += 0.03) for (double x = 3.2; x < 4.8; x += 0.05) { // (the light on the seat, traced back to the wall's plane and out)
                        const double kx = lightNow[0] / lightNow[2], ky = -lightNow[1] / lightNow[2]; spots.push_back({x, seat, 2.0 + z}), want.push_back(lets(x - kx * z, seat + ky * z, z)); }
                    for (int k = 0; k < 3; k++) things[box2].colour[k] = 0.55f; // (as the floor: LightAt reads the light off that colour)
                    rest(on); const Picture with = Shot(on, true); Save(file("glass-seat of " + name), with); const auto v = LightAt(on, spots, with, Shot(on, false)); int lit = 0, dark = 0, wrong = 0;
                    for (size_t i = 0; i < v.size(); i++) if (v[i] >= 0 && std::fabs(want[i]) > 0.06) (want[i] > 0 ? lit : dark)++, wrong += want[i] > 0 ? v[i] < 0.4f : v[i] > 0.15f;
                    std::printf("%-14s its seat: %d places in the light, %d out of it, %d wrong\n", name.c_str(), lit, dark, wrong); Check(lit + dark > 100 && (lit > 40 || seat < 0.9) && wrong <= (lit + dark) / 50, "the light on a bay's seat");
                    const Camera before{{5.6, 1.2, -1.6}, {4.2, 0.2, 1.7}}; std::vector<Spot> under; for (double z = 1.95 - out; z < 1.9; z += 0.03) for (double x = 2.6; x < 5.4; x += 0.05) under.push_back({x, 0.0, z}); // (what falls on the seat goes no farther: not to the ground under it, nor to the wall)
                    const double was[3] = {toSun[0], toSun[1], toSun[2]}; toSun[0] = 0, toSun[1] = std::sin(1.4), toSun[2] = -std::cos(1.4), GameClock(13.0f); rest(before); const Picture yard = Shot(before, true); Save(file("glass-under " + name), yard); const auto low = LightAt(before, under, yard, Shot(before, false)); int seen = 0, bright = 0; for (const float v : low) seen += v >= 0, bright += v > 0.05f;
                    std::printf("%-14s the ground under it: %d places, %d of them lit\n", name.c_str(), seen, bright); Check(seen > 200 && bright == 0, "no light under a bay"); std::memcpy(toSun, was, sizeof was), GameClock(13.0f);
                }
                { // a curtain drawn shut in the wall of a deep bay: it hangs 0.7 m from the glass, and stops the light with the wall cut away too, both the sun's and the lamps'
                    const double out = 0.6, seat = 0.3; start([&](RtLampProxy::Story& t) { t.edges[0].o.sill = float(seat - 0.02), t.edges[0].o.u1 = 0.75f; for (float& h : t.edges[0].o.head) h = 2.2f; }); in(stands(out, seat)), in(front2(out), 0, true);
                    std::vector<Spot> floor; for (double z = 2.4; z < 5.4; z += 0.06) for (double x = 2.3; x < 5.8; x += 0.06) floor.push_back({x, 0.0, z});
                    const Camera yard{{4.0, 2.5, -2.9}, {4.0, 0.0, -2.6}}; std::vector<Spot> ground; for (double z = -3.0; z < 1.0; z += 0.1) for (double x = 2.5; x < 5.6; x += 0.1) ground.push_back({x, 0.0, z});
                    const float at[3] = {4.0f, 2.2f, 3.6f}; for (int k = 0; k < 3; k++) Game::lampAt[k] = at[k] + float(kLotAt[k]);
                    const auto spill = [&] { Game::lampOn = true, g.p.lampsOutside = 1.0f, GameClock(20.5f), g.roofTick = 0; settled(yard), Sleep(520); const Picture with = settled(yard); float most = 0; for (const float v : LightAt(yard, ground, with, Shot(yard, false))) most = std::max(most, v);
                        Game::lampOn = false, g.p.lampsOutside = 0.0f, GameClock(13.0f); return most; };
                    rest(inside); const float open = share(inside, floor, 0.12f), openOut = spill();
                    // the glow: none beside the bay, in the open between its glass and the wall
                    const float glow = g.p.softGlow; g.p.softGlow = 0.6f; rest(inside); int cells = 0, beside = 0;
                    for (int i = 0; i < g.rowCount; i++) if (g.slots[i].used && g.slots[i].reachOk && std::fabs(g.toWall[i]) > 0.3f) for (int y = 0; y < WindowReach::kH; y++) for (int x = 0; x < WindowReach::kW; x++) {
                        const double deep = (y + 0.5) * WindowReach::kCell, along = std::fabs((x + 0.5 - 0.5 * WindowReach::kW) * WindowReach::kCell); if (deep > out - 0.1 || along < 1.2) continue;
                        cells++, beside += (g.reachPixels[(size_t(i / kSlotsX) * WindowReach::kH + y) * WindowReach::kW * kSlotsX + size_t(i % kSlotsX) * WindowReach::kW + x] >> 16 & 255) > 12; } // (a trace of it comes round by the other window)
                    std::printf("%-14s its glow: %d of %d places beside it\n", "a bay", beside, cells); Check(cells > 0 && beside == 0, "a bay's glow stays inside of it"); g.p.softGlow = glow;
                    in([](Soup& q) { Box(q, -1.2, 0.1, 0.10, 1.2, 2.5, 0.13); }); rest(inside); const float shut = share(inside, floor, 0.12f), shutOut = spill();
                    rest(front); for (int k = 0; k < 40; k++) Shot(front, true), Sleep(10); later(6000); rest(front); const float cut = share(front, floor, 0.12f); Save(file("glass-curtain in a bay"), Shot(front, true));
                    std::printf("%-14s of the floor lit %.3f, behind a shut curtain %.4f, with its wall cut away %.4f; lamps on the yard %.3f, behind the curtain %.3f\n", "a bay", open, shut, cut, openOut, shutOut);
                    Check(open > 0.02f && shut >= 0 && shut < 0.002f && cut >= 0 && cut < 0.002f, "a bay's curtain stops the sun, its wall cut away or not"); Check(openOut > 0.05f && shutOut < 0.012f, "a bay's curtain keeps the lamps' light in");
                }
            }
            if (of({"faces"})) { // the two faces of one window, 0.1 m apart, each its own mesh and drawn by itself: the light keeps to one of them however the camera moves
                Camera away = high, off = high; away.eye[0] = 7.5, away.eye[1] = 7.5, away.eye[2] = 11, off.eye[0] = 10.2, off.eye[1] = 11, off.eye[2] = 17; Camera nearer = away; for (int k = 0; k < 3; k++) nearer.eye[k] = away.at[k] + 0.6 * (away.eye[k] - away.at[k]);
                const auto go = [&](const Camera& a, const Camera& b) { for (int i = 0; i <= 40; i++) { Camera c = a; for (int k = 0; k < 3; k++) c.eye[k] += (b.eye[k] - a.eye[k]) * i / 40; Shot(c, true); } Sleep(300); rest(b); };
                const auto face = [&](double z, int more) { return [=](Soup& q) { Soup s; frame(-9, 0)(s); for (int i = 0; i < more; i++) Box(s, -1.0, 0.9, -0.09, -0.92, 2.2, 0.09); for (Vert& e : s.v) e.p[2] = float(e.p[2] * 0.3 + z); q.v.insert(q.v.end(), s.v.begin(), s.v.end()); }; };
                const auto sheet = [](double z) { return [=](Soup& q) { const double a[3] = {-0.95, 0.95, z}, u[3] = {1.9, 0, 0}, v[3] = {0, 1.2, 0}; Quad(q, a, u, v); }; };
                const auto plane = [&] { float z = -1.0f; for (const Pick& k : g.picks) { float m[3]; MiddleOf(k.row, m); if (k.win >= 0 && m[0] - kLotAt[0] < 6) z = m[2] - kLotAt[2]; } return z; };
                start(none); const size_t a1 = in(face(-0.05, 3)), a2 = in(sheet(-0.05), 0, true), b1 = in(face(0.05, 0)), b2 = in(sheet(0.05), 0, true);
                things[b1].shown = things[b2].shown = false; rest(away); const float first = plane(); things[a1].shown = things[a2].shown = false; Shot(off, true), Shot(off, true); later(5300);
                things[b1].shown = things[b2].shown = true; go(away, nearer); const float near2 = plane(); go(nearer, away); const float out = plane(); go(away, nearer); const float back = plane();
                std::printf("%-14s the window's plane at z %.3f, near %.3f, zoomed out %.3f, near again %.3f\n", "faces", first, near2, out, back);
                Check(first > 0 && std::fabs(near2 - first) < 0.01f && std::fabs(out - first) < 0.01f && std::fabs(back - first) < 0.01f, "the light keeps to one face of a window as the camera moves");
            }
        }
