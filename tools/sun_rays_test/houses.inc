        // Houses made up at random, compared with where the light of the sky can get to, and the edges of what the pass can do. By name alone (-Only b-fuzz, b-slant, b-two: from
        // above; b-pix, b-pix2, b-pixp, b-pixm, b-pixo: every pixel from inside, two storeys, a player's settings, by moon, from outside; b-edge, b-hdr, b-many, b-time)
        if (only.rfind("b-", 0) == 0) {
            using RtLampProxy::Edge; using RtLampProxy::Story; using RtLampProxy::Lot;
            const std::string bout = out;
            const auto bug = [&](const char* n) { return only == n || only == "b-all"; };
            const auto wasWalls = walls; const Shape wasOutside = outside; Wall ground{}; for (const Wall& w : wasWalls) if (w.n[1] == -1.0) ground = w;
            const auto quadrant = [](double x, double z, int& ix, int& iz) { ix = int(std::floor(x)), iz = int(std::floor(z)); const double fx = x - ix, fz = z - iz; return std::fabs(fx - 0.5) <= std::fabs(fz - 0.5) ? (fz > 0.5 ? 2 : 0) : (fx > 0.5 ? 1 : 3); };
            const auto bit = [&](const std::vector<uint8_t>& v, const Story& s, double x, double z) { int ix, iz; const int q = quadrant(x, z, ix, iz); if (ix < 0 || iz < 0 || ix >= s.w || iz >= s.h || v.empty()) return false; return ((v[size_t(iz) * s.w + ix] >> q) & 1) != 0; };
            // only the ground and the floors of the storeys over it, nothing else; the game's own map holds the lot's roofs
            const auto house = [&](std::shared_ptr<Lot> l, bool roofs = true) {
                fresh(); parts.clear(); walls.assign(1, ground); simAt[0] = 40, simAt[2] = 40; Soup s; Box(s, -30, 0, -30, -29.9, 0.1, -29.9);
                for (const Story& st : l->stories) for (int z = 0; z < st.h; z++) for (int x = 0; x < st.w; x++) for (int q = 0; q < 4; q++) {
                    const size_t t = size_t(z) * st.w + x; float a[3], b[3], c[3]; const auto tri = [&](Soup& to, float y, bool up) { RtLampProxy::QuadrantCorners(x, z, q, y, a, b, c); for (const float* p : {a, b, c}) { Vert v{}; for (int k = 0; k < 3; k++) v.p[k] = p[k]; v.n[1] = up ? 1 : -1; to.v.push_back(v); } };
                    if (roofs && ((st.roofed[t] >> q) & 1)) tri(s, st.ceil[t] + 0.02f, true);
                    if (st.story > 0 && ((st.placed[t] >> q) & 1)) { static Soup f; f.v.clear(); tri(f, st.plane, true); Wall w = ground; w.shape = Make(f, false), w.cut = false; if (st.story <= Game::shownStory) walls.push_back(w); }
                }
                outside = Make(s, false); Game::lot = l, Game::lotGen++;
            };
            // whether the sun gets from a place through the lot's openings to the sky: -1 it does not, else the way to the last wall it passes (m)
            const auto truth = [&](const Lot& l, const double p[3], double floorAt, const double d[3], double half) { // half: m, half a wall's thickness
                double away = 0;
                for (const Story& s : l.stories) {
                    for (const Edge& e : s.edges) {
                        const double ex = e.x1 - e.x0, ez = e.z1 - e.z0, len = std::sqrt(ex * ex + ez * ez), nx = -ez / len, nz = ex / len, dn = d[0] * nx + d[2] * nz; if (std::fabs(dn) < 1e-9) continue;
                        for (const double off : {-half, half}) {
                            const double t = ((e.x0 - p[0]) * nx + (e.z0 - p[2]) * nz + off) / dn; if (t < 1e-6) continue;
                            const double x = p[0] + t * d[0], y = p[1] + t * d[1], z = p[2] + t * d[2], u = ((x - e.x0) * ex + (z - e.z0) * ez) / (len * len);
                            if (u < 0 || u > 1 || y < e.foot - 0.1 || y > RtLampProxy::EdgeTop(e, float(u))) continue;
                            if (e.open && u >= e.o.u0 && u <= e.o.u1 && y >= e.base + e.o.sill && y <= e.base + RtLampProxy::OpeningHead(e.o, float(u))) { away = std::max(away, t); continue; }
                            return -1.0;
                        }
                    }
                    const Story* over = nullptr; for (const Story& a : l.stories) if (a.story == s.story + 1) over = &a;
                    for (const bool top : {true, false}) { // its ceiling, and its floor
                        const double h = top ? s.plane + 3 : s.plane; if (std::fabs(h - floorAt) < 0.15 || (!top && s.story == 0)) continue;
                        const double t = (h - p[1]) / d[1]; if (t < 1e-6) continue;
                        const double x = p[0] + t * d[0], z = p[2] + t * d[2];
                        if (top ? bit(s.roofed, s, x, z) && !(over && bit(over->removed, *over, x, z)) : bit(s.placed, s, x, z)) return -1.0;
                    }
                }
                return away;
            };
            const Camera above{{6.0, 15.0, 5.9}, {6.0, 0.0, 6.0}};
            struct Tally { int lit = 0, dark = 0, wrongLit = 0, wrongDark = 0, outLit = 0, outside = 0, seen = 0; Spot a{}, b{}, c{}; float full = 0; bool ok = true; };
            // the floors of the whole lot against that truth. half: of the lit places, as many have less light than `full`
            const auto judge = [&](const Lot& l, const Camera& cam, const std::string& name, double tol = 0.10, float full = 0, bool print = true) {
                std::vector<Spot> fine; std::vector<int> want; std::vector<char> in;
                for (double z = 0.1; z < 12; z += 0.12) for (double x = 0.1; x < 12; x += 0.12) {
                    const Story* on = &l.stories[0]; for (const Story& s : l.stories) if (s.story > 0 && s.story <= Game::shownStory && bit(s.placed, s, x, z)) on = &s;
                    { bool under = false; for (const Story& s : l.stories) if (s.story > on->story && s.story <= Game::shownStory) { const double k = (s.plane - on->plane) / (cam.eye[1] - on->plane); if (k > 0 && k < 1) for (const double m : {-0.05, 0.0, 0.05}) under |= bit(s.placed, s, x + (cam.eye[0] - x) * k + m, z + (cam.eye[2] - z) * k) || bit(s.placed, s, x + (cam.eye[0] - x) * k, z + (cam.eye[2] - z) * k + m); } if (under) continue; }
                    bool nearWall = false; for (const Story& s : l.stories) for (const Edge& e : s.edges) { if (std::fabs(e.base - on->plane) > 0.5) continue; const double ex = e.x1 - e.x0, ez = e.z1 - e.z0, u = std::clamp(((x - e.x0) * ex + (z - e.z0) * ez) / (ex * ex + ez * ez), 0.0, 1.0); nearWall |= std::hypot(x - e.x0 - u * ex, z - e.z0 - u * ez) < 0.26; }
                    if (nearWall) continue;
                    const double hl = std::max(1e-6, std::hypot(lightNow[0], lightNow[2])), ax = -lightNow[2] / hl, az = lightNow[0] / hl, y = on->plane; int n = 0, k = 0; double away = 0;
                    for (const double m : {0.0, -1.0, 1.0}) for (const double v : {0.0, -1.0, 1.0}) { const double p[3] = {x + m * tol * ax, y + v * tol, z + m * tol * az}; for (const double half : {0.0, 0.075}) { const double t = truth(l, p, y, lightNow, half); n++, k += t >= 0, away = std::max(away, t); } }
                    const float P[3] = {float(x), 0, float(z)}; const bool room = RtLampProxy::RoofedRoomAt(l, on->story, P) > 0; if (k && k < n) continue; if (room && k && away > 0.7 * g.p.reach) continue;
                    fine.push_back({x, y, z}), want.push_back(k ? 1 : 0), in.push_back(room);
                }
                const Picture with = settled(cam), without = Shot(cam, false); const auto v = LightAt(cam, fine, with, without); Tally t; std::vector<float> lits;
                for (size_t i = 0; i < v.size(); i++) if (v[i] >= 0 && in[i] && want[i]) lits.push_back(v[i]);
                if (full > 0) t.full = full; else if (lits.size() > 5) std::nth_element(lits.begin(), lits.begin() + lits.size() * 8 / 10, lits.end()), t.full = lits[lits.size() * 8 / 10];
                const float most = std::max(t.full, 0.05f);
                for (size_t i = 0; i < v.size(); i++) { if (v[i] < 0) continue; t.seen++;
                    if (!in[i]) { t.outside++; if (v[i] > 0.2f * most) if (!t.outLit++) t.c = fine[i]; continue; }
                    if (want[i]) { t.lit++; if (v[i] < 0.6f * most) if (!t.wrongDark++) t.a = fine[i]; } else { t.dark++; if (v[i] > 0.2f * most) if (!t.wrongLit++) t.b = fine[i]; } }
                t.ok = t.wrongDark + t.wrongLit <= 0.02 * std::max(t.lit, 100) && t.outLit <= 2;
                if (print) std::printf("%-16s sun %5.1f up, from %4.0f | %4d lit, %4d not lit there (%.1f %.1f %.1f) | %5d dark, %4d lit there (%.1f %.1f %.1f) | outside %5d, %4d lit (%.1f %.1f) | full %.2f %s\n", name.c_str(), std::asin(lightNow[1]) * 57.2958, std::atan2(lightNow[2], lightNow[0]) * 57.2958,
                    t.lit, t.wrongDark, t.a.x, t.a.y, t.a.z, t.dark, t.wrongLit, t.b.x, t.b.y, t.b.z, t.outside, t.outLit, t.c.x, t.c.z, t.full, t.ok ? "" : "<<<");
                if (!bout.empty() && print) { // with the plan drawn over it
                    Picture q = with; const Mat vp = View(cam);
                    const auto dot = [&](double x, double y, double z, DWORD c) { double h[4] = {}; const double p[4] = {x + kLotAt[0], y + kLotAt[1], z + kLotAt[2], 1}; for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) h[i] += vp.m[i * 4 + j] * p[j]; const int px = int((h[0] / h[3] * 0.5 + 0.5) * kW), py = int((0.5 - h[1] / h[3] * 0.5) * kH); if (h[3] > 0 && px >= 0 && py >= 0 && px < int(kW) && py < int(kH)) q[size_t(py) * kW + px] = c; };
                    for (const Story& s : l.stories) for (const Edge& e : s.edges) for (int i = 0; i < 100; i++) { const double u = i / 100.0; const bool hole = e.open && u >= e.o.u0 && u <= e.o.u1; if (s.story && i % 4) continue; dot(e.x0 + u * (e.x1 - e.x0), s.plane, e.z0 + u * (e.z1 - e.z0), hole ? (e.glazed ? 0xFF40FF40 : 0xFF4080FF) : s.story ? 0xFFFFFF40 : 0xFFFF4040); }
                    Save(bout + "/" + name + ".bmp", q);
                }
                return t;
            };
            const auto sunAt = [&](double up, double from) { const double u = up / 57.2958, a = from / 57.2958; toSun[0] = std::cos(u) * std::cos(a), toSun[1] = std::sin(u), toSun[2] = std::cos(u) * std::sin(a); Game::Sky(toSun); GameClock(13.0f); };
            const auto wallOf = [](Story& s, double x0, double z0, double x1, double z1, int kind = 0, double u0 = 0.15, double u1 = 0.85, double sill = 0.9, double head = 2.2) { // walls come a square at a time
                Edge e; e.x0 = float(x0), e.z0 = float(z0), e.x1 = float(x1), e.z1 = float(z1), e.foot = e.base = s.plane, e.topL = e.topM = e.topR = s.plane + 3; e.kind = uint8_t(kind == 4 ? 0 : kind);
                if (kind) e.open = true, e.glazed = kind == RtLampProxy::kWindowCut, e.o.u0 = float(u0), e.o.u1 = float(u1), e.o.sill = float(sill); for (float& h : e.o.head) h = float(head); s.edges.push_back(e);
            };
            const auto storey = [](int n, float y) { Story s; s.story = n, s.w = s.h = 12, s.plane = y; s.floorY.assign(144, y), s.roofed.assign(144, 0), s.ceil.assign(144, 1e9f), s.room.assign(4 * 144, 0); if (n > 0) s.placed.assign(144, 0), s.removed.assign(144, 0); return s; };
            const auto lotOf = [&](std::vector<Story> st) { auto l = std::make_shared<RtLampProxy::Lot>(); for (int i = 0; i < 3; i++) l->worldToLot[3][i] = -kLotAt[i]; l->stories = std::move(st); return l; };
            unsigned rnd = 12345; const auto dice = [&](int n) { rnd = rnd * 1103515245u + 12345u; return int((rnd >> 16) % unsigned(n)); };
            using Plan = std::array<int, 4 * 144>; // the room of every quarter of a square, 0 outside
            const auto at = [](const Plan& p, int x, int z, int q) { return x < 0 || z < 0 || x > 11 || z > 11 ? 0 : p[4 * (z * 12 + x) + q]; };
            const auto fill = [](Plan& p, int x0, int z0, int x1, int z1, int id) { for (int z = z0; z < z1; z++) for (int x = x0; x < x1; x++) for (int q = 0; q < 4; q++) if (x >= 0 && z >= 0 && x < 12 && z < 12) p[4 * (z * 12 + x) + q] = id; };
            // a corner cut across: (sx, sz) the way from the corner into the house
            const auto cut = [&](Plan& p, int cx, int cz, int sx, int sz, int size) { for (int i = 0; i < size; i++) for (int j = 0; i + j < size; j++) { const int x = sx > 0 ? cx + i : cx - 1 - i, z = sz > 0 ? cz + j : cz - 1 - j; if (x < 0 || z < 0 || x > 11 || z > 11) continue; if (i + j < size - 1) for (int q = 0; q < 4; q++) p[4 * (z * 12 + x) + q] = 0; else p[4 * (z * 12 + x) + (sz > 0 ? 0 : 2)] = p[4 * (z * 12 + x) + (sx > 0 ? 3 : 1)] = 0; } };
            struct Mix { int window = 35, arch = 5, inner = 25, most = 36; };
            const auto build = [&](Story& s, const Plan& p, int& wins, const Mix& m) {
                for (int z = 0; z < 12; z++) for (int x = 0; x < 12; x++) for (int q = 0; q < 4; q++) if (const int id = at(p, x, z, q)) { const size_t t = size_t(z) * 12 + x; s.room[4 * t + q] = id, s.roofed[t] |= 1 << q, s.ceil[t] = s.plane + 3; if (s.story > 0 && !((s.removed[t] >> q) & 1)) s.placed[t] |= 1 << q; }
                const auto side = [&](int a, int b, double ax, double az, double bx, double bz) {
                    if (a == b) return; const bool outer = !a || !b; const int r = dice(100);
                    if (outer && r < m.window && wins < m.most) { static const double kSill[4] = {0.9, 0.2, 1.4, 0.9}, kHead[4] = {2.2, 2.4, 2.2, 2.7}; const int k = dice(4); const double w = dice(4) ? 0.0 : 0.15; wins++, wallOf(s, ax, az, bx, bz, RtLampProxy::kWindowCut, w, 1 - w, kSill[k], kHead[k]); }
                    else if (outer && r < m.window + m.arch && wins < m.most) wins++, wallOf(s, ax, az, bx, bz, RtLampProxy::kArchCut, 0.05, 0.95, 0, 2.3);
                    else if (!outer && r < m.inner) wallOf(s, ax, az, bx, bz, RtLampProxy::kArchCut, 0.05, 0.95, 0, 2.3);
                    else wallOf(s, ax, az, bx, bz);
                };
                for (int z = 0; z <= 12; z++) for (int x = 0; x <= 12; x++) {
                    if (x < 12) side(at(p, x, z - 1, 2), at(p, x, z, 0), x, z, x + 1, z);
                    if (z < 12) side(at(p, x - 1, z, 1), at(p, x, z, 3), x, z, x, z + 1);
                    if (x < 12 && z < 12) { if (at(p, x, z, 0) != at(p, x, z, 3)) continue; const int a = at(p, x, z, 0), c = at(p, x, z, 2); (void)a, (void)c; }
                }
                for (int z = 0; z < 12; z++) for (int x = 0; x < 12; x++) { // across the squares: quarters 0 1 | 2 3 part along (x, z)-(x+1, z+1), quarters 1 2 | 3 0 along (x+1, z)-(x, z+1)
                    const int q0 = at(p, x, z, 0), q1 = at(p, x, z, 1), q2 = at(p, x, z, 2), q3 = at(p, x, z, 3);
                    if (q0 == q1 && q2 == q3 && q0 != q2) side(q0, q2, x, z, x + 1, z + 1); else if (q1 == q2 && q3 == q0 && q1 != q3) side(q1, q3, x + 1, z, x, z + 1);
                }
            };
            const double sunWas[3] = {toSun[0], toSun[1], toSun[2]}; const Params wasP = g.p;
            const auto plain = [&] { g.p.softEdge = 0.03f, g.p.reach = 10.0f, g.p.softGlow = 0, g.p.lightShafts = 0, g.p.patchLength = 0, g.p.intensity = 0.9f, g.p.moonlight = 0, g.p.lampsOutside = 0; };
            plain();
            const auto random = [&](int round, bool slanted, bool two, const Mix& m = {}) {
                rnd = 777u + unsigned(round) * 7919u; for (int i = 0; i < 5; i++) dice(2);
                Story s = storey(0, 0); const int x0 = 1 + dice(3), z0 = 1 + dice(3), x1 = 8 + dice(4), z1 = 8 + dice(4), mx = x0 + 2 + dice(x1 - x0 - 3), mz = z0 + 2 + dice(z1 - z0 - 3), split = dice(3); Plan p{}; int wins = 0;
                for (int z = z0; z < z1; z++) for (int x = x0; x < x1; x++) fill(p, x, z, x + 1, z + 1, 1 + (split != 1 && x >= mx) + 2 * (split != 0 && z >= mz));
                if (dice(3) == 0) fill(p, mx, mz, x1, z1, 0); // an L
                if (slanted) { if (dice(2)) cut(p, x0, z0, 1, 1, 1 + dice(2)); if (dice(2)) cut(p, x1, z0, -1, 1, 1 + dice(2)); if (dice(2)) cut(p, x0, z1, 1, -1, 1 + dice(2)); }
                Mix half = m; if (two) half.most = m.most / 2;
                build(s, p, wins, half); std::vector<Story> all{s};
                if (two) {
                    Story u = storey(1, 3); Plan b{}; const int hole = dice(3), hx = x0 + 1 + dice(2), hz = z0 + 1 + dice(2);
                    for (int z = 0; z < 12; z++) for (int x = 0; x < 12; x++) for (int q = 0; q < 4; q++) if (p[4 * (z * 12 + x) + q] && (split == 0 || x < mx || dice(2) * 0)) b[4 * (z * 12 + x) + q] = 11 + (z >= mz && split == 2);
                    if (hole) for (int z = hz; z < hz + (hole == 2 ? 3 : 1); z++) for (int x = hx; x < hx + (hole == 2 ? 2 : 1); x++) if (x < 12 && z < 12 && b[4 * (z * 12 + x)] && b[4 * (z * 12 + x) + 2]) u.removed[z * 12 + x] = 15;
                    half.most = m.most; build(u, b, wins, half); all.push_back(u);
                }
                sunAt(10 + dice(70), dice(360)); return lotOf(all);
            };
            const auto fuzz = [&](const char* name, int rounds, bool slanted, bool two) { int bad = 0; for (int round = 0; round < rounds; round++) { const auto l = random(round, slanted, two); house(l); bad += !judge(*l, above, std::format("{}{:02d}", name, round)).ok; } std::printf("== %s: %d of %d houses have light where there is none, or none where there is\n", name, bad, rounds); Check(bad <= 3, "the light is where the openings let it through, and nowhere else"); };
            // every pixel of a picture against the same truth: the lot's walls stand as the game draws them, 0.15 m thick, with furniture in the rooms
            struct Block { double a[3], b[3]; };
            std::vector<Block> blocks;
            static IDirect3DTexture9* posTex = nullptr; static IDirect3DSurface9 *posS = nullptr, *posBack = nullptr, *posDepth = nullptr; static IDirect3DVertexShader9* posVs = nullptr; static IDirect3DPixelShader9 *posPs = nullptr, *nrmPs = nullptr;
            if (!posVs) {
                static const char src[] = "float4 A[4] : register(c0); struct O { float4 p : POSITION; float3 n : TEXCOORD0; float3 w : TEXCOORD1; }; O V(float3 v : POSITION, float3 n : NORMAL) { O o; float4 p = float4(v, 1); o.p = float4(dot(A[0], p), dot(A[1], p), dot(A[2], p), dot(A[3], p)); o.n = n; o.w = v; return o; } float4 P(float3 w : TEXCOORD1) : COLOR { return float4(w, 1); } float4 N(float3 n : TEXCOORD0) : COLOR { return float4(n, 1); }";
                const auto make = [&](const char* entry, const char* target) { ID3DBlob *code = nullptr, *err = nullptr; if (FAILED(D3DCompile(src, sizeof src - 1, "pos", nullptr, nullptr, entry, target, 0, 0, &code, &err))) std::printf("%s\n", static_cast<const char*>(err->GetBufferPointer())), std::exit(2); return code; };
                dev->CreateVertexShader(static_cast<const DWORD*>(make("V", "vs_3_0")->GetBufferPointer()), &posVs), dev->CreatePixelShader(static_cast<const DWORD*>(make("P", "ps_3_0")->GetBufferPointer()), &posPs), dev->CreatePixelShader(static_cast<const DWORD*>(make("N", "ps_3_0")->GetBufferPointer()), &nrmPs);
                dev->CreateTexture(kW, kH, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A32B32G32R32F, D3DPOOL_DEFAULT, &posTex, nullptr), posTex->GetSurfaceLevel(0, &posS), dev->CreateOffscreenPlainSurface(kW, kH, D3DFMT_A32B32G32R32F, D3DPOOL_SYSTEMMEM, &posBack, nullptr), dev->CreateDepthStencilSurface(kW, kH, D3DFMT_D24S8, D3DMULTISAMPLE_NONE, 0, TRUE, &posDepth, nullptr);
            }
            const auto places = [&](const Camera& cam, bool normals) { // where each pixel is (lot space, x 1e9: the sky), or which way it faces
                std::vector<float> r(size_t(kW) * kH * 4); dev->BeginScene(); dev->SetRenderTarget(0, posS), dev->SetDepthStencilSurface(posDepth), dev->Clear(0, nullptr, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0, 1, 0);
                dev->SetRenderState(D3DRS_ZENABLE, TRUE), dev->SetRenderState(D3DRS_ZWRITEENABLE, TRUE), dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE), dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE), dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
                const Mat m = Mul(View(cam), Place(0, 0, 0)); float f[16]; for (int i = 0; i < 16; i++) f[i] = float(m.m[i]); dev->SetVertexShader(posVs), dev->SetPixelShader(normals ? nrmPs : posPs), dev->SetVertexShaderConstantF(0, f, 4);
                const auto draw = [&](const Shape& s) { dev->SetVertexDeclaration(s.decl), dev->SetStreamSource(0, s.vb, 0, s.stride), dev->SetIndices(s.ib), dev->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, s.verts, 0, s.tris); };
                for (const Wall& w : walls) draw(w.shape);
                if (!blocks.empty()) { Soup s; for (const Block& k : blocks) Box(s, k.a[0], k.a[1], k.a[2], k.b[0], k.b[1], k.b[2]); static Shape was{}; if (was.vb) was.vb->Release(), was.ib->Release(), was.decl->Release(); was = Make(s, false); draw(was); }
                dev->EndScene(); dev->GetRenderTargetData(posS, posBack); D3DLOCKED_RECT lr{}; posBack->LockRect(&lr, nullptr, D3DLOCK_READONLY); for (UINT y = 0; y < kH; y++) std::memcpy(&r[size_t(y) * kW * 4], static_cast<const char*>(lr.pBits) + size_t(y) * lr.Pitch, kW * 16); posBack->UnlockRect(); dev->SetRenderTarget(0, scene), dev->SetDepthStencilSurface(sceneDepthS); return r;
            };
            // the walls as things to see. height: of the walls that the camera cuts low (0 none), `low`: which
            const auto wallsUp = [&](const Lot& l, const std::function<double(const Edge&)>& height) {
                for (const Story& st : l.stories) for (const Edge& e : st.edges) {
                    if (st.story > Game::shownStory) continue; Soup s; const double dx = e.x1 - e.x0, dz = e.z1 - e.z0, len = std::hypot(dx, dz), nx = -dz / len * 0.075, nz = dx / len * 0.075, up = std::min(3.0, height(e));
                    const auto piece = [&](double a, double b, double y0, double y1) { y1 = std::min(y1, up); if (b - a < 1e-3 || y1 - y0 < 1e-3) return;
                        const double A[3] = {e.x0 + a * dx - nx, e.base + y0, e.z0 + a * dz - nz}, U[3] = {(b - a) * dx, 0, (b - a) * dz}, V[3] = {0, y1 - y0, 0}, N[3] = {2 * nx, 0, 2 * nz}, B[3] = {A[0] + N[0], A[1], A[2] + N[2]}, C[3] = {A[0], A[1] + V[1], A[2]}, D[3] = {A[0] + U[0], A[1], A[2] + U[2]};
                        Quad(s, A, V, U), Quad(s, B, U, V), Quad(s, A, N, V), Quad(s, D, V, N), Quad(s, C, N, U), Quad(s, A, U, N); };
                    if (e.open) piece(0, e.o.u0, 0, 3), piece(e.o.u1, 1, 0, 3), piece(e.o.u0, e.o.u1, 0, e.o.sill), piece(e.o.u0, e.o.u1, e.o.head[0], 3); else piece(0, 1, 0, 3);
                    if (s.v.empty()) continue; Wall w{Make(s, false), {0, 0, 0}, {0, 0, 1}, {0.85f, 0.83f, 0.78f, 1}}; w.cut = false; walls.push_back(w);
                }
            };
            const auto furnish = [&](double x, double z, double w, double d, double y0, double y1) { Soup q; Box(q, -w / 2, y0, -d / 2, w / 2, y1, d / 2); things.push_back({Make(q, true), Place(x, 0, z, 0), {0.5f, 0.35f, 0.2f, 1}}); blocks.push_back({{x - w / 2, y0, z - d / 2}, {x + w / 2, y1, z + d / 2}}); };
            struct Pixels { int lit = 0, dark = 0, wrongDark = 0, wrongLit = 0, rim = 0, rimLit = 0; float strong = 0; double a[3] = {}, b[3] = {}, c[3] = {}; };
            bool moonNow = false; const double moonWas[3] = {toMoon[0], toMoon[1], toMoon[2]};
            const auto why = [&](const Lot& l, const char* what, const double p[3]) { // every wall and floor a place's way to the sun crosses
                std::printf("    %s %.2f %.2f %.2f, sun %.3f %.3f %.3f:", what, p[0], p[1], p[2], lightNow[0], lightNow[1], lightNow[2]);
                for (const Story& s : l.stories) { for (const Edge& e : s.edges) { const double ex = e.x1 - e.x0, ez = e.z1 - e.z0, det = lightNow[0] * ez - lightNow[2] * ex; if (std::fabs(det) < 1e-9) continue; const double qx = e.x0 - p[0], qz = e.z0 - p[2], t = (qx * ez - qz * ex) / det, u = (qx * lightNow[2] - qz * lightNow[0]) / det; const double y = p[1] + t * lightNow[1]; if (t < 0 || u < 0 || u > 1 || y < e.base || y > e.base + 3) continue;
                        std::printf(" [wall %.0f,%.0f-%.0f,%.0f storey %d at %.2f m, u %.2f y %.2f%s", e.x0, e.z0, e.x1, e.z1, s.story, t, u, y - e.base, e.open ? "" : "]"); if (e.open) std::printf(" kind %d opening %.2f-%.2f, %.2f-%.2f]", e.kind, e.o.u0, e.o.u1, e.o.sill, e.o.head[0]); }
                    const double t = (s.plane - p[1]) / lightNow[1]; const float in[3] = {float(p[0] + t * lightNow[0]), 0, float(p[2] + t * lightNow[2])}; if (t > 0 && s.story > 0 && in[0] > 0 && in[2] > 0 && in[0] < 12 && in[2] < 12) std::printf(" [floor %d at %.2f m, placed %d]", s.story, t, int(bit(s.placed, s, in[0], in[2]))); }
                std::printf("\n"); };
            const auto pixels = [&](const Lot& l, const Camera& cam, const std::string& name, int step = 3, float full = 0, bool settle = true) {
                const auto P = places(cam, false), N = places(cam, true); if (settle) settled(cam); const Picture with = settled(cam), without = Shot(cam, false); Pixels t; const double tol = 0.08;
                const auto level = [&](size_t i) { const float u = float((without[i] >> 8) & 255), v = float((with[i] >> 8) & 255); if (moonNow) return (v - u) / 255.0f / (u / 255.0f * 0.06f / (0.06f + u / 255.0f) + 0.005f); return u < 4 ? 0.0f : (v / u - 1.0f) / (1.0f + 31.0f / u); }; // the light itself (LightPS adds a share of it that does not hang on the surface)
                struct Seen { int x, y; int want; float ndl, got; bool rim; }; std::vector<Seen> all; std::vector<float> lits;
                for (int y = 2; y < int(kH) - 2; y += step) for (int x = 2; x < int(kW) - 2; x += step) {
                    const size_t i = size_t(y) * kW + x; const float *p = &P[4 * i], *n0 = &N[4 * i]; if (p[3] < 0.5f || std::hypot(p[0] - 6, p[2] - 6) > 14) continue; double n[3] = {n0[0], n0[1], n0[2]}; Unit(n);
                    if (n[0] * (cam.eye[0] - p[0]) + n[1] * (cam.eye[1] - p[1]) + n[2] * (cam.eye[2] - p[2]) < 0) for (double& c : n) c = -c;
                    bool rim = false; for (const int o : {-1, 1, -int(kW), int(kW), -2, 2, -2 * int(kW), 2 * int(kW)}) { const float *q = &P[4 * (i + o)], *m = &N[4 * (i + o)]; rim |= q[3] < 0.5f || std::fabs(m[0] - n0[0]) + std::fabs(m[1] - n0[1]) + std::fabs(m[2] - n0[2]) > 0.1f || std::fabs((q[0] - p[0]) * n[0] + (q[1] - p[1]) * n[1] + (q[2] - p[2]) * n[2]) > 0.01; }
                    bool reveal = false; for (const Story& s : l.stories) for (const Edge& e : s.edges) { if (!e.open) continue; const double ex = e.x1 - e.x0, ez = e.z1 - e.z0, len = std::hypot(ex, ez), u = ((p[0] - e.x0) * ex + (p[2] - e.z0) * ez) / (len * len), d = ((p[0] - e.x0) * -ez + (p[2] - e.z0) * ex) / len; reveal |= std::fabs(d) < 0.074 && u > e.o.u0 - 0.03 && u < e.o.u1 + 0.03 && p[1] > e.base + e.o.sill - 0.03 && p[1] < e.base + e.o.head[0] + 0.03; }
                    if (reveal) continue; // (inside the wall, where the opening is)
                    const double ndl = n[0] * lightNow[0] + n[1] * lightNow[1] + n[2] * lightNow[2]; int want = 0;
                    const float in[3] = {float(p[0] + 0.1 * n[0]), 0, float(p[2] + 0.1 * n[2])}; bool room = false; for (const Story& s : l.stories) room |= p[1] + 0.1 * n[1] > s.plane - 0.05 && p[1] < s.plane + 3 && RtLampProxy::RoofedRoomAt(l, s.story, in) > 0;
                    if (ndl > 0) {
                        double a[3], b[3]; const double e[3] = {std::fabs(n[1]) > 0.5 ? 1.0 : 0.0, std::fabs(n[1]) > 0.5 ? 0.0 : 1.0, 0}; Cross(n, e, a), Unit(a), Cross(n, a, b); int k = 0, m = 0; double away = 0;
                        for (const double u : {0.0, -1.0, 1.0}) for (const double v : {0.0, -1.0, 1.0}) for (const double half : {0.0, 0.07}) { double q[3]; for (int j = 0; j < 3; j++) q[j] = p[j] + 0.012 * n[j] + tol * (u * a[j] + v * b[j]);
                            double tt = truth(l, q, std::fabs(n[1]) > 0.5 ? p[1] : -99, lightNow, half);
                            for (const Block& c : blocks) { double t0 = 0, t1 = 1e9; for (int j = 0; j < 3; j++) { const double lo = (c.a[j] - q[j]) / lightNow[j], hi = (c.b[j] - q[j]) / lightNow[j]; t0 = std::max(t0, std::min(lo, hi)), t1 = std::min(t1, std::max(lo, hi)); } if (t1 > t0 + 1e-4) tt = -1; }
                            m++, k += tt >= 0, away = std::max(away, tt); }
                        want = k == 0 ? 0 : k == m && room ? 1 : -1; if (want == 1 && (away > 0.7 * g.p.reach || ndl < 0.2)) want = -1; if (want == 1 && away < 0.4) want = -1; if (!room) want = 0;
                    }
                    all.push_back({x, y, want, float(std::max(ndl, 0.0)), level(i), rim}); if (want == 1 && !rim) lits.push_back(level(i) / float(ndl));
                }
                if (full > 0) t.strong = full; else if (lits.size() > 20) std::nth_element(lits.begin(), lits.begin() + lits.size() / 2, lits.end()), t.strong = lits[lits.size() / 2];
                Picture q = with; const float most = std::max(t.strong, 0.3f);
                for (const Seen& s : all) { if (s.want < 0) continue; const size_t i = size_t(s.y) * kW + s.x; const bool bad = s.want ? s.got < 0.6f * most * s.ndl : s.got > 0.12f * most;
                    if (s.rim) { t.rim++; if (bad && !s.want && s.got > 0.3f * most) { if (!t.rimLit++) for (int j = 0; j < 3; j++) t.c[j] = P[4 * i + j]; } continue; }
                    (s.want ? t.lit : t.dark)++; if (bad) { if (!(s.want ? t.wrongDark : t.wrongLit)++) for (int j = 0; j < 3; j++) (s.want ? t.a : t.b)[j] = P[4 * i + j]; for (int k = 0; k < step * step; k++) q[i + (k % step) + size_t(k / step) * kW] = s.want ? 0xFF0040FF : 0xFFFF0000; } }
                std::printf("%-14s %6d px lit, %5d of them not (%.2f %.2f %.2f) | %6d dark, %5d of them lit (%.2f %.2f %.2f) | edges: %5d, %4d lit (%.2f %.2f %.2f) | full %.2f %s\n", name.c_str(), t.lit, t.wrongDark, t.a[0], t.a[1], t.a[2], t.dark, t.wrongLit, t.b[0], t.b[1], t.b[2], t.rim, t.rimLit, t.c[0], t.c[1], t.c[2], t.strong, t.wrongDark + t.wrongLit > std::max(20, t.lit / 100) ? "<<<" : "");
                if (t.wrongDark > 20) why(l, "not lit", t.a); if (t.wrongLit > 20) why(l, "lit", t.b);
                if (!bout.empty()) Save(bout + "/" + name + ".bmp", q), Save(bout + "/" + name + "-as-is.bmp", with);
                return t;
            };
            if (bug("b-pix") || bug("b-pix2") || bug("b-pixp") || bug("b-pixm") || bug("b-pixo")) { const bool two = only != "b-pix", his = only == "b-pixp", moon = only == "b-pixm", outer = only == "b-pixo"; int bad = 0, n = 0; g.p.intensity = 0.55f;
                if (his) g.p.intensity = 0.639f, g.p.patchLength = 0.384f, g.p.softEdge = 0.0439f;
                for (int round = 0; round < 24; round++) {
                    const auto l = random(100 + round, round % 3 == 1, two); house(l); blocks.clear(); wallsUp(*l, [&](const Edge&) { return outer && round % 2 ? 0.35 : 3.0; });
                    if (his) lightNow[1] *= 1.0 - 0.7 * 0.384, Unit(lightNow);
                    if (moon) { std::copy(toSun, toSun + 3, toMoon); g.p.moonlight = 1.0f, moonNow = true; toSun[0] = -toSun[0], toSun[2] = -toSun[2]; GameClock(23.0f); }
                    std::vector<std::array<double, 2>> in; for (int z = 0; z < 12; z++) for (int x = 0; x < 12; x++) if (l->stories[0].roofed[z * 12 + x] == 15) in.push_back({x + 0.5, z + 0.5});
                    for (int i = 0; i < 5; i++) { const auto& c = in[dice(int(in.size()))]; const double h = 0.4 + 0.1 * dice(14); furnish(c[0], c[1], 0.4 + 0.1 * dice(5), 0.4 + 0.1 * dice(5), i == 4 ? h - 0.06 : 0.0, h); }
                    for (int c = 0; c < 2; c++) { const auto& e = in[dice(int(in.size()))]; const double a = dice(360) / 57.2958; const Camera cam{{e[0] + 0.01, 0.7 + 0.1 * dice(20), e[1] + 0.02}, {e[0] + 3 * std::cos(a), 0.1 * dice(15), e[1] + 3 * std::sin(a)}}; const double far0 = 8 + 0.5 * dice(8), high = round % 2 ? 7 + dice(5) : 0.5 + 0.5 * dice(9); const Camera away{{6 + far0 * std::cos(a), high, 6 + far0 * std::sin(a)}, {6, round % 2 ? 0.0 : 1.2, 6}}; const Camera& eye = outer ? away : cam;
                        if (!round && !c) { settled(eye), Sleep(300); } const Pixels t = pixels(*l, eye, std::format("{}{:02d}{}", his ? "pixp" : moon ? "pixm" : outer ? "pixo" : two ? "pixb" : "pix", round, c ? "b" : "a")); n++, bad += t.wrongDark + t.wrongLit > std::max(20, t.lit / 100); }
                }
                std::printf("== %s: %d of %d views have light where there is none, or none where there is\n", only.c_str(), bad, n); Check(bad <= 5, "the light is where the openings let it through, and nowhere else"); blocks.clear(); std::copy(moonWas, moonWas + 3, toMoon), moonNow = false; plain(); GameClock(13.0f);
            }
            if (bug("b-many")) { // a great room with a window on every square of its walls, lit by night, seen from a camera that goes round above it
                Plan p; fill(p, 0, 0, 12, 12, 1); std::vector<std::array<double, 2>> at0; auto st = storey(0, 0.0f); for (int t = 0; t < 144; t++) st.roofed[t] = 15, st.ceil[t] = 3.0f; for (int q = 0; q < 4 * 144; q++) st.room[q] = 1;
                for (int i = 0; i < 12; i++) { wallOf(st, i, 0, i + 1, 0, 2, 0.25, 0.75), wallOf(st, 12, i, 12, i + 1, 2, 0.25, 0.75), wallOf(st, i + 1, 12, i, 12, 2, 0.25, 0.75), wallOf(st, 0, i + 1, 0, i, 2, 0.25, 0.75); at0.push_back({i + 0.5, -0.9}), at0.push_back({12.9, i + 0.5}), at0.push_back({i + 0.5, 12.9}), at0.push_back({-0.9, i + 0.5}); }
                sunAt(50, 200); const auto l = lotOf({st}); house(l); g.p.lampsOutside = 1.0f, g.p.moonlight = 0; Game::lampOn = true, Game::lampRoom = 1, Game::lampPower = 600.0f; const float at[3] = {6.0f, 2.2f, 6.0f}; for (int k = 0; k < 3; k++) Game::lampAt[k] = at[k] + float(kLotAt[k]); GameClock(21.0f);
                std::vector<Spot> spots0; for (const auto& a : at0) { const double wx = std::clamp(a[0], 0.0, 12.0), wz = std::clamp(a[1], 0.0, 12.0); spots0.push_back({6 + (wx - 6) * 1.75, 0, 6 + (wz - 6) * 1.75}); } std::vector<char> was; int swaps = 0, least = 99, frames = 0; const auto from = [&](double a, double r, double h) { return Camera{{6 + r * std::cos(a), h, 6 + r * std::sin(a)}, {6, 0, 6}}; };
                settled(from(0, 17, 27)), Sleep(700), settled(from(0, 17, 27));
                for (int f = 0; f < 180; f++) { const Camera cam = from(f * 2 / 57.2958, 17, 27); const Picture with = Shot(cam, true); const auto v = LightAt(cam, spots0, with, Shot(cam, false)); std::vector<char> on; int lit = 0, in = 0; for (size_t i = 0; i < v.size(); i++) on.push_back(v[i] < 0 ? 2 : v[i] > 0.02f), lit += v[i] > 0.02f, in += v[i] >= 0;
                    if (!was.empty()) for (size_t i = 0; i < on.size(); i++) swaps += on[i] != 2 && was[i] != 2 && on[i] != was[i]; was = on; least = std::min(least, lit), frames++; if (f % 45 == 0) { std::printf("many: at %3d deg %d of %d patches in view are lit, %zu windows known, %d placed\n", f * 2, lit, in, g.picks.size(), g.rowCount); if (!bout.empty()) Save(bout + std::format("/many{}.bmp", f), with); } }
                std::printf("== b-many: least lit %d; %d times in %d frames a window's light goes on or off\n", least, swaps, frames); Check(least == 48 && swaps == 0, "48 lit windows give light, wherever the camera stands"); Game::lampOn = false, Game::lampRoom = 0, Game::lampPower = 4.0f, plain(), GameClock(13.0f);
            }
            if (bug("b-time")) { // what the pass costs, with its pictures standing and with every one of them made again in each frame
                IDirect3DQuery9* q = nullptr; dev->CreateQuery(D3DQUERYTYPE_EVENT, &q);
                const auto cost = [&](const char* what, const Camera& cam, bool again) { settled(cam); const Mat vp = View(cam); std::vector<double> took[2];
                    for (int r = 0; r < 40; r++) for (int on = 0; on < 2; on++) { effectOn = on != 0; const auto t0 = std::chrono::steady_clock::now(); for (int i = 0; i < 30; i++) { if (again) for (Slot& sl : g.slots) sl.shadowOk = false; dev->BeginScene(), Look(cam, vp), dev->EndScene(); } q->Issue(D3DISSUE_END); while (q->GetData(nullptr, 0, D3DGETDATA_FLUSH) == S_FALSE) {} took[on].push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 30); }
                    for (auto& t : took) std::sort(t.begin(), t.end()); std::printf("== b-time %-34s %s: least %.3f ms, middle %.3f ms (%d windows)\n", what, again ? "all made again" : "standing      ", took[1][0] - took[0][0], took[1][20] - took[0][20], g.rowCount); };
                for (const int round : {109, 113}) { const auto l = random(round, true, true); house(l); g.p.softGlow = 0.3f; GameClock(13.0f); for (const bool again : {false, true}) cost("a furnished house by day", {{6, 9, 13}, {6, 0, 6}}, again), cost("the same, from inside", {{5.5, 2.4, 6.4}, {4.0, 0.5, 3.0}}, again); plain(); }
                auto st = storey(0, 0.0f); for (int t = 0; t < 144; t++) st.roofed[t] = 15, st.ceil[t] = 3.0f; for (int k = 0; k < 4 * 144; k++) st.room[k] = 1; for (int i = 0; i < 10; i++) { wallOf(st, i, 0, i + 1, 0, 2, 0.25, 0.75), wallOf(st, 12, i, 12, i + 1, 2, 0.25, 0.75), wallOf(st, i + 1, 12, i, 12, 2, 0.25, 0.75), wallOf(st, 0, i + 1, 0, i, 2, 0.25, 0.75); }
                for (int i = 10; i < 12; i++) { wallOf(st, i, 0, i + 1, 0), wallOf(st, 12, i, 12, i + 1), wallOf(st, i + 1, 12, i, 12), wallOf(st, 0, i + 1, 0, i); }
                sunAt(50, 200); const auto l = lotOf({st}); house(l); g.p.lampsOutside = 1.0f; Game::lampOn = true, Game::lampRoom = 1, Game::lampPower = 600.0f; const float at[3] = {6.0f, 2.2f, 6.0f}; for (int k = 0; k < 3; k++) Game::lampAt[k] = at[k] + float(kLotAt[k]); GameClock(21.0f); settled(above), Sleep(500);
                for (const bool again : {false, true}) cost("40 lit windows by night", {{23, 27, 6}, {6, 0, 6}}, again); Game::lampOn = false, Game::lampRoom = 0, Game::lampPower = 4.0f, plain(), GameClock(13.0f); q->Release();
            }
            if (bug("b-edge") || bug("b-hdr")) { // the outermost rows and columns of the picture; and a scene of 16 bits with places over 1
                auto st = storey(0, 0.0f); for (int t = 0; t < 144; t++) st.roofed[t] = 15, st.ceil[t] = 3.0f; for (int q = 0; q < 4 * 144; q++) st.room[q] = 1;
                for (int i = 0; i < 12; i++) wallOf(st, i, 0, i + 1, 0, i > 2 && i < 9 ? 2 : 0, 0.0, 1.0, 0.1, 2.9), wallOf(st, 12, i, 12, i + 1), wallOf(st, i + 1, 12, i, 12), wallOf(st, 0, i + 1, 0, i);
                sunAt(35, 270); const auto l = lotOf({st}); house(l); GameClock(13.0f); g.p.intensity = 0.55f;
                if (bug("b-edge")) { int off = 0, n = 0, usual = 0; float most = 0; // usual: as many pairs of rows and columns well inside the picture, for what the patches' own edges give
                    for (int c = 0; c < 24; c++) { const double a = c * 15 / 57.2958; const Camera cam{{6.0, 1.1 + 0.05 * c, 2.2}, {6.0 + 0.6 * std::cos(a), 0, 2.2 + 0.6 * std::sin(a)}}; settled(cam); const Picture with = settled(cam), without = Shot(cam, false); const auto P = places(cam, false);
                        const auto lv = [&](int x, int y) { const size_t i = size_t(y) * kW + x; if (P[4 * i + 3] < 0.5f || std::fabs(P[4 * i + 1]) > 0.01f) return -1.0f; const float u = float((without[i] >> 8) & 255), v = float((with[i] >> 8) & 255); return u < 4 ? -1.0f : v / u - 1.0f; };
                        const auto look = [&](int x, int y, int xi, int yi) { const float e = lv(x, y), in = lv(xi, yi); if (e < 0 || in < 0.3f) return; // (next to it)
                            const float d = std::fabs(e - in) / in; if (std::min({x, y, int(kW) - 1 - x, int(kH) - 1 - y}) > 0) { usual += d > 0.08f; return; } n++; if (d > 0.08f) off++; most = std::max(most, d); };
                        for (int y = 12; y < int(kH) - 12; y++) look(0, y, 2, y), look(kW - 1, y, kW - 3, y), look(8, y, 10, y), look(kW - 9, y, kW - 11, y); for (int x = 12; x < int(kW) - 12; x++) look(x, 0, x, 2), look(x, kH - 1, x, kH - 3), look(x, 8, x, 10), look(x, kH - 9, x, kH - 11);
                        if (c == 3 && !bout.empty()) Save(bout + "/edge.bmp", with); }
                    std::printf("== b-edge: %d of %d pixels of the outermost rows and columns differ from the ones 2 further in by over 8 %%, at most %.0f %%; well inside the picture %d do\n", off, n, 100 * most, usual); Check(n > 10000 && off < usual + n / 100, "the light runs on to the border of the picture"); }
                if (bug("b-hdr")) { g.p.softGlow = 0.3f; Soup q; Box(q, -0.5, 0, -0.5, 0.5, 0.6, 0.5); things.push_back({Make(q, true), Place(6.0, 0, 5.6, 0), {3.2f, 3.0f, 2.6f, 1}}); things.push_back({Make(q, true), Place(3.5, 0, 3.0, 0), {3.2f, 3.0f, 2.6f, 1}});
                    static IDirect3DTexture9* t16 = nullptr; static IDirect3DSurface9 *s16 = nullptr, *b16 = nullptr; if (!t16) dev->CreateTexture(kW, kH, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A16B16G16R16F, D3DPOOL_DEFAULT, &t16, nullptr), t16->GetSurfaceLevel(0, &s16), dev->CreateOffscreenPlainSurface(kW, kH, D3DFMT_A16B16G16R16F, D3DPOOL_SYSTEMMEM, &b16, nullptr);
                    const auto shot16 = [&](const Camera& cam, bool on) { IDirect3DSurface9* keep = scene; scene = s16; effectOn = on; dev->BeginScene(); Look(cam, View(cam)); dev->EndScene(); dev->GetRenderTargetData(s16, b16); scene = keep; std::vector<float> r(size_t(kW) * kH * 3); D3DLOCKED_RECT lr{}; b16->LockRect(&lr, nullptr, D3DLOCK_READONLY);
                        for (UINT y = 0; y < kH; y++) for (UINT x = 0; x < kW; x++) for (int k = 0; k < 3; k++) { const uint16_t h = reinterpret_cast<const uint16_t*>(static_cast<const char*>(lr.pBits) + size_t(y) * lr.Pitch)[4 * x + k]; const int e = (h >> 10) & 31; r[(size_t(y) * kW + x) * 3 + k] = (h & 0x8000 ? -1.0f : 1.0f) * (e ? std::ldexp(1.0f + (h & 1023) / 1024.0f, e - 15) : std::ldexp((h & 1023) / 1024.0f, -14)); } b16->UnlockRect(); return r; };
                    const Camera cam{{6.2, 2.4, 9.0}, {5.2, 0.2, 4.0}}; OnPreReset(dev); for (int i = 0; i < 60; i++) shot16(cam, true); const auto with = shot16(cam, true), without = shot16(cam, false); int over = 0, less = 0; float worst = 0, top = 0; for (size_t i = 0; i < with.size(); i++) { top = std::max(top, without[i]); if (without[i] > 1.0f) { over++; if (with[i] < without[i] - 0.01f) less++, worst = std::max(worst, without[i] - with[i]); } }
                    std::printf("== b-hdr: %d values over 1 (to %.2f), %d of them made darker by the sunlight, by up to %.2f\n", over, top, less, worst); Check(over > 1000 && less == 0, "the sunlight makes nothing darker"); OnPreReset(dev); plain(); }
            }
            if (bug("b-fuzz")) fuzz("fuzz", 40, false, false);
            if (bug("b-slant")) fuzz("slant", 40, true, false);
            if (bug("b-two")) fuzz("two", 40, true, true);
            std::copy(sunWas, sunWas + 3, toSun), Game::Sky(toSun), GameClock(13.0f); g.p = wasP; walls = wasWalls, outside = wasOutside; fresh(); Game::lot = own, Game::lotGen++; settled(inside);
        }
