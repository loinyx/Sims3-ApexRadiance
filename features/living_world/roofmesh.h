// The shape of a roof as the game draws it, in the metres of its lot: the slopes seen from above, and where a falling trunk meets them.
#pragma once
struct RoofV {
    float x, y, z, nx, ny, nz, u, v, key;
};
static bool RoofBuild(const BYTE* vb, size_t nv, const WORD* ib, UINT tris, std::vector<RoofV>& out) {
    out.clear();
    if (!nv || !tris) return false;
    struct F {
        int d, s;
        double a, n[3];
    };
    std::vector<F> fam;
    std::vector<int> of;
    for (UINT t = 0; t < tris; t++) {
        float p[3][3];
        const BYTE* q[3];
        for (int k = 0; k < 3; k++) {
            const WORD i = ib[t * 3 + k];
            if (i >= nv) return false;
            q[k] = vb + i * 20;
            const short* h = (const short*)q[k];
            if (h[3] == 0) return false;
            for (int c = 0; c < 3; c++) p[k][c] = (float)h[c] / h[3];
        }
        if (q[0][9] < 150) continue;
        float a[3], b[3], n[3];
        for (int c = 0; c < 3; c++) {
            a[c] = p[1][c] - p[0][c];
            b[c] = p[2][c] - p[0][c];
        }
        n[0] = a[1] * b[2] - a[2] * b[1];
        n[1] = a[2] * b[0] - a[0] * b[2];
        n[2] = a[0] * b[1] - a[1] * b[0];
        if (n[1] < 0)
            for (float& e : n) e = -e;
        const float l = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (l < 1e-6f || n[1] / l < .22f) continue;
        const float flat = sqrtf(n[0] * n[0] + n[2] * n[2]) / l;
        int d = flat < .06f ? 16 : ((int)floorf(atan2f(n[2], n[0]) / .3926991f + .5f) + 16) % 16, s = (int)floorf(n[1] / l * 14 + .5f);
        int at = -1;
        for (size_t i = 0; i < fam.size(); i++)
            if (fam[i].d == d && abs(fam[i].s - s) <= 1) at = (int)i;
        if (at < 0) {
            at = (int)fam.size();
            fam.push_back({d, s, 0, {0, 0, 0}});
        }
        fam[at].a += l;
        for (int c = 0; c < 3; c++) fam[at].n[c] += n[c];
        of.push_back(at);
        for (int k = 0; k < 3; k++) {
            const float* w = (const float*)(q[k] + 12);
            out.push_back({p[k][0], p[k][1], p[k][2], 0, 1, 0, w[0], w[1], (float)d});
        }
    }
    // every slope gets one exact direction, so that the rows of shingles run through without a step
    for (auto& f : fam) {
        const double l = sqrt(f.n[0] * f.n[0] + f.n[1] * f.n[1] + f.n[2] * f.n[2]);
        for (double& e : f.n) e /= l;
        const double h = sqrt(f.n[0] * f.n[0] + f.n[2] * f.n[2]);
        if (f.d < 16 && h > 1e-6) {
            double w = atan2(f.n[2], f.n[0]);
            const double q = floor(w / .78539816 + .5) * .78539816;
            if (fabs(w - q) < .04) w = q;
            f.n[0] = cos(w) * h;
            f.n[2] = sin(w) * h;
        }
        static std::vector<F> known;
        bool had = false;
        for (auto& o : known)
            if (o.d == f.d && fabs(o.n[0] - f.n[0]) + fabs(o.n[1] - f.n[1]) + fabs(o.n[2] - f.n[2]) < .02) {
                memcpy(f.n, o.n, sizeof f.n);
                had = true;
                break;
            }
        if (!had && known.size() < 200) known.push_back(f);
    } // pieces that lie in one plane agree on it to the last digit
    for (size_t i = 0; i < of.size(); i++)
        for (int k = 0; k < 3; k++) {
            auto& o = out[i * 3 + k];
            o.nx = (float)fam[of[i]].n[0];
            o.ny = (float)fam[of[i]].n[1];
            o.nz = (float)fam[of[i]].n[2];
        }
    return !out.empty();
}
// the highest roof over a place, or -1000
static float RoofOver(const std::vector<const std::vector<RoofV>*>& all, float x, float z) {
    float top = -1000;
    for (auto* m : all)
        for (size_t i = 0; i + 2 < m->size(); i += 3) {
            const RoofV &a = (*m)[i], &b = (*m)[i + 1], &c = (*m)[i + 2];
            if ((x < a.x && x < b.x && x < c.x) || (x > a.x && x > b.x && x > c.x) || (z < a.z && z < b.z && z < c.z) || (z > a.z && z > b.z && z > c.z))
                continue;
            const float D = (b.z - c.z) * (a.x - c.x) + (c.x - b.x) * (a.z - c.z);
            if (fabsf(D) < 1e-7f) continue;
            const float u = ((b.z - c.z) * (x - c.x) + (c.x - b.x) * (z - c.z)) / D, v = ((c.z - a.z) * (x - c.x) + (a.x - c.x) * (z - c.z)) / D;
            if (u < -.001f || v < -.001f || u + v > 1.001f) continue;
            top = std::max(top, u * a.y + v * b.y + (1 - u - v) * c.y);
        }
    return top;
}
struct Blow {
    float x, z, dx, dz, H, A, p[2][4];
};
// where the trunk of a tree at x,z that falls towards dx,dz comes down: the hole a step up from the edge it strikes, a smaller one where the crown lands
static bool RoofSolve(const std::vector<const std::vector<RoofV>*>& all, Blow& b, float low) {
    for (float A = 1; A < b.H * .99f; A += .1f) {
        if (RoofOver(all, b.x + b.dx * A, b.z + b.dz * A) < low) continue;
        if (b.A > 0 && A >= b.A - .05f) return false;
        const float R = std::max(1.05f, std::min(1.75f, b.H * .115f));
        auto put = [&](int i, float a, float s, float r) {
            if (a > b.H * 1.04f) return false;
            const float x = b.x + b.dx * a - b.dz * s, z = b.z + b.dz * a + b.dx * s, y = RoofOver(all, x, z);
            if (y < low) return false;
            b.p[i][0] = x;
            b.p[i][1] = y;
            b.p[i][2] = z;
            b.p[i][3] = r;
            return true;
        };
        b.p[0][3] = b.p[1][3] = 0;
        bool ok = false;
        for (float k = 1.25f; k >= 0 && !ok; k -= .25f) ok = put(0, A + R * k, 0, R);
        if (!ok) return false;
        const float s = b.H * 7 - floorf(b.H * 7) < .5f ? -.75f : .75f;
        put(1, A + R * 1.25f + 3.1f, s, .62f);
        b.A = A;
        return true;
    }
    return false;
}
