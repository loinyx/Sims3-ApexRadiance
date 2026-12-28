#pragma once
// for the script's cleanup crew: what the storm has done at home; and what the crew has put right again
static void CrewTalk() {
    int v;
    if (!g_box || !g_boxLive || !BoxRead(g_box + 284, &v, 4) || v != 2) return;
    int q[2];
    if (BoxRead(g_box + 288, q, 8) && q[0] != q[1]) {
        int a[3];
        if (BoxRead(g_box + 332, a, 12)) {
            if (a[0] == 1) {
                Log("the crew has done the roof");
                for (size_t i = 0; i < g_hurts.size();) {
                    bool home = false;
                    for (auto& o : g_homes) home |= fabsf(o.x - g_hurts[i].x) < .6f && fabsf(o.z - g_hurts[i].z) < .6f;
                    if (home) g_hurts.erase(g_hurts.begin() + i);
                    else
                        i++;
                }
                TilesClear();
                RoofDrop();
            } else if (a[0] == 2) {
                for (size_t i = 0; i < g_downs.size(); i++)
                    if (fabs(g_downs[i].x - a[1] * .001) < 1 && fabs(g_downs[i].z - a[2] * .001) < 1) {
                        Log("the crew has taken a tree away");
                        g_downs.erase(g_downs.begin() + i);
                        break;
                    }
            }
            DownSave();
            if (a[0] == 3) TownMend();
        }
        BoxWrite(g_box + 292, q, 4);
    }
    int s[8] = {};
    for (auto& t : g_downs)
        if (t.hit && !t.away) {
            if (!s[0]++) {
                s[1] = (int)(t.x * 1000);
                s[2] = (int)((t.ground != 0 ? t.ground : t.y) * 1000);
                s[3] = (int)(t.z * 1000);
                s[5] = (int)(t.yaw * 10000);
                s[6] = (int)(t.H * 1000);
                s[7] = (int)(t.on * 1000);
            }
        }
    for (auto& h : g_hurts)
        if (!h.blows.empty() || h.amount > .02f)
            for (auto& o : g_homes)
                if (fabsf(o.x - h.x) < .6f && fabsf(o.z - h.z) < .6f) {
                    s[4]++;
                    break;
                }
    BoxWrite(g_box + 296, s, sizeof s);
    {
        const float s = (float)(g_tw.t - TWLEAD) <= 0 ? -TWIN : (float)(g_tw.t - TWLEAD) - TWIN;
        int q[2] = {(int)((g_tw.qx + g_tw.dx * TWV * s) * 1000), (int)((g_tw.qz + g_tw.dz * TWV * s) * 1000)};
        BoxWrite(g_box + 352, q, 8);
    }
    v = TownCount();
    BoxWrite(g_box + 380, &v, 4);
    v = g_tw.phase;
    BoxWrite(g_box + 344, &v, 4);
}
