// While the roof of the home is torn open, rain comes through it: a few spots in the rooms right below drip, and the puddles there grow. Sims mop them up as
// they do any other puddle.
using System;
using System.Collections.Generic;
using Sims3.SimIFace;
using Sims3.SimIFace.Enums;
using Sims3.Gameplay;
using Sims3.Gameplay.Abstracts;
using Sims3.Gameplay.Actors;
using Sims3.Gameplay.Core;
using Sims3.Gameplay.Controllers;
using Sims3.Gameplay.Seasons;
using Sims3.Gameplay.Utilities;
using Sims3.UI;
namespace LoneCorp.StormDamage {
public static class Drips {
    const int kSpots = 8;
    static List<Vector3> sSpots = new List<Vector3>();
    static ulong sLot;
    static int sNot, sTried, sFell;
    static bool sTold;
    public static void Reset() {
        sSpots = new List<Vector3>();
        sLot = 0;
        sNot = 0;
        sTried = 0;
        sFell = 0;
        sTold = false;
    }
    static bool Raining() {
        PrecipitationIntensity i;
        return SeasonsManager.Enabled && (SeasonsManager.CurrentWeather == Weather.Hail || SeasonsManager.IsRaining(out i));
    }
    static int Room(ulong lot, Vector3 p) { return World.GetRoomId(lot, p, eRoomDefinition.LightBlocking); }
    // spots on the floors of the rooms that lie right under the roof: beside things that stand there, so the height of the floor is known for certain
    static void Find(Lot l) {
        sSpots.Clear();
        sLot = l.LotId;
        List<GameObject> all = new List<GameObject>();
        int top = 0;
        foreach (GameObject o in l.GetObjects<GameObject>())
            if (o != null && o.InWorld && !o.InInventory && !(o is Sim) && !o.IsOutside && o.RoomId > 0 && o.Level >= 0) {
                all.Add(o);
                if (o.Level > top) top = o.Level;
            }
        Dictionary<int, int> each = new Dictionary<int, int>();
        for (int most = 1; most <= 3 && sSpots.Count < kSpots; most++)
            for (int n = 0; n < 160 && all.Count > 0 && sSpots.Count < kSpots; n++) {
                GameObject o = all[RandomUtil.GetInt(all.Count - 1)];
                Vector3 a = o.Position;
                float x = a.x + RandomUtil.GetFloat(-1.7f, 1.7f), z = a.z + RandomUtil.GetFloat(-1.7f, 1.7f);
                Vector3 p = new Vector3(x, World.GetLevelHeight(x, z, o.Level) + .1f, z),
                        under = new Vector3(a.x, World.GetLevelHeight(a.x, a.z, o.Level) + .1f, a.z);
                int room = Room(sLot, p);
                if (room <= 0 || room != Room(sLot, under)) continue;
                if (o.Level < top && Room(sLot, new Vector3(x, World.GetLevelHeight(x, z, o.Level + 1) + .1f, z)) > 0)
                    continue; // another storey keeps this one dry
                LotLocation at = LotLocation.Invalid;
                if (World.GetLotLocation(p, ref at) != sLot || !PuddleManager.IsValidPuddleLocation(sLot, at)) continue;
                int had;
                each.TryGetValue(room, out had);
                if (had >= most) continue;
                bool near = false;
                foreach (Vector3 q in sSpots)
                    if ((q.x - x) * (q.x - x) + (q.z - z) * (q.z - z) < 2f) near = true;
                if (near) continue;
                each[room] = had + 1;
                sSpots.Add(p);
            }
    }
    static bool Fall() {
        if (sSpots.Count == 0) return false;
        Vector3 p = sSpots[RandomUtil.GetInt(sSpots.Count - 1)];
        sTried++;
        if (PuddleManager.AddPuddle(p) == LotLocation.Invalid) return false;
        sFell++;
        return true;
    }
    public static void Tick(int pulse, int[] b) {
        if (pulse % 60 != 37) return;
        if (sNot > 0) {
            sNot--;
            return;
        }
        if (b[86] == 1) return; // the siren only: the roof is still whole, more or less
        Lot l = Crew.Home;
        if (l == null || !Crew.Roof) {
            if (sSpots.Count > 0) Reset();
            return;
        }
        if (!Raining()) return;
        if (sLot != l.LotId || sSpots.Count == 0) {
            Find(l);
            if (sSpots.Count == 0) {
                sNot = 20;
                return;
            }
            for (int i = 0; i < 3; i++) Fall();
        } else if (RandomUtil.GetFloat(1f) < .4f)
            Fall();
        if (sFell > 0 && !sTold) {
            sTold = true;
            Crew.Say("The roof is torn open! Rain is dripping into the house.", false);
        }
    }
    // the crew has closed the roof: the floors are dry again, and what still falls stays outside
    public static void Dry() {
        for (int i = 0; i < sSpots.Count; i++)
            for (int x = -3; x <= 3; x++)
                for (int z = -3; z <= 3; z++) try {
                        Vector3 p = sSpots[i];
                        PuddleManager.RemovePuddle(new Vector3(p.x + x, p.y, p.z + z));
                    } catch (Exception) {}
        Reset();
        sNot = 15;
    }
}
}
