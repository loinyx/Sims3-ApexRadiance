// Lightning that strikes close by makes the lights flicker and the TV go off, now and then the power fails for a while; a tornado cuts it for good, until the
// crew has been or some hours have passed.
using System;
using System.Collections.Generic;
using Sims3.SimIFace;
using Sims3.SimIFace.Enums;
using Sims3.Gameplay;
using Sims3.Gameplay.Abstracts;
using Sims3.Gameplay.Actors;
using Sims3.Gameplay.Core;
using Sims3.Gameplay.Objects.Electronics;
using Sims3.Gameplay.Seasons;
using Sims3.Gameplay.Utilities;
namespace LoneCorp.StormDamage {
public static class Power {
    static readonly int[] kFlicker = { 0, 0, 5, 1, 10, 0, 13, 1, 24, 0, 33, 1, 37, 0, 41, 1 }; // when, and dark or light
    static Dictionary<ObjectGuid, float> sWas = new Dictionary<ObjectGuid, float>();
    static int sStep = -1, sFrom, sPhase;
    static bool sOut, sThenOut, sBig, sGone;
    static float sMinutes;
    static DateAndTime sSince, sTry, sLast;
    public static bool Out {
        get { return sOut; }
    }
    public static void Reset() {
        sWas = new Dictionary<ObjectGuid, float>();
        sStep = -1;
        sOut = sThenOut = sBig = sGone = false;
        sPhase = 0;
        sTry = sLast = SimClock.CurrentTime();
    }
    // what burns needs no power
    static bool Flame(GameObject o) {
        string n = o.GetType().Name;
        return n.IndexOf("Torch") >= 0 || n.IndexOf("Candle") >= 0 || n.IndexOf("Fire") >= 0 || n.IndexOf("Lantern") >= 0;
    }
    static LightGameObject[] Lamps(bool town) {
        Lot l = Crew.Home;
        if (l == null) return new LightGameObject[0];
        return town ? Sims3.Gameplay.Queries.GetObjects<LightGameObject>(l.GetCenterPosition(), 130f) : Sims3.Gameplay.Queries.GetObjects<LightGameObject>(l);
    }
    static void Dark(bool town) {
        foreach (LightGameObject o in Lamps(town)) try {
                if (o == null || o.HasBeenDestroyed || !o.InWorld || Flame(o)) continue;
                float now = World.LightGetDimmer(o.ObjectId);
                if (now <= 0f) continue;
                sWas[o.ObjectId] = now;
                World.LightSetDimmer(o.ObjectId, 0f);
            } catch (Exception) {}
    }
    static void Light() {
        foreach (KeyValuePair<ObjectGuid, float> k in sWas) try {
                GameObject o = GameObject.GetObject(k.Key);
                if (o != null && !o.HasBeenDestroyed && World.LightGetDimmer(k.Key) <= 0f) World.LightSetDimmer(k.Key, k.Value);
            } catch (Exception) {}
    }
    static void Screens() {
        Lot l = Crew.Home;
        if (l == null) return;
        foreach (TV t in Sims3.Gameplay.Queries.GetObjects<TV>(l)) try {
                if (t != null && t.IsTurnedOn()) t.TurnOff();
            } catch (Exception) {}
        foreach (Stereo t in Sims3.Gameplay.Queries.GetObjects<Stereo>(l)) try {
                if (t != null && t.IsTurnedOn()) t.TurnOff();
            } catch (Exception) {}
    }
    static void Flicker(int pulse, bool thenOut, bool big, float minutes) {
        sStep = 0;
        sFrom = pulse;
        sThenOut = thenOut;
        sBig = big;
        sMinutes = minutes;
    }
    // a bolt a little way off, with its thunder at once
    static bool Bolt() {
        Lot l = Crew.Home;
        if (l == null) return false;
        Vector3 c = l.GetCenterPosition();
        float a = RandomUtil.GetFloat(0f, 6.283f), d = RandomUtil.GetFloat(24f, 46f), x = c.x + (float)Math.Cos(a) * d, z = c.z + (float)Math.Sin(a) * d;
        Vector3 p = new Vector3(x, World.GetTerrainHeight(x, z), z);
        VisualEffect v = VisualEffect.Create("ep8LightningHit");
        if (v != null) {
            v.SetPosAndOrient(p, Vector3.UnitX, Vector3.UnitY);
            v.SubmitOneShotEffect(VisualEffect.TransitionType.SoftTransition);
        }
        Audio.StartSound("thunder_near", p);
        try {
            CameraController.Shake(.7f, .5f);
        } catch (Exception) {}
        return true;
    }
    static bool Heavy() {
        PrecipitationIntensity i;
        return SeasonsManager.Enabled && SeasonsManager.IsRaining(out i) && i == PrecipitationIntensity.Heavy;
    }
    public static void Tick(int pulse, int[] b) {
        if (sStep >= 0) { // the lights go off and on
            while (sStep < kFlicker.Length && pulse - sFrom >= kFlicker[sStep]) {
                if (kFlicker[sStep + 1] == 0) {
                    Dark(sBig);
                    if (sStep == 0) Screens();
                } else
                    Light();
                sStep += 2;
            }
            if (sStep >= kFlicker.Length) {
                sStep = -1;
                if (sThenOut) {
                    sOut = true;
                    sSince = SimClock.CurrentTime();
                    sGone = false;
                    Dark(sBig);
                    Screens();
                    Crew.Say(sBig ? "The tornado has knocked out the power!" : "The lightning has knocked out the power!", false);
                } else
                    sWas.Clear();
            }
            return;
        }
        if (pulse % 30 != 11) return;
        int p = b[86], was = sPhase;
        sPhase = p;
        if (p == 2 && was != 2 && !(sOut && sBig) && Main.Option(2, true)) {
            sOut = false;
            Flicker(pulse, true, true, 480f);
            return;
        }
        if (sOut) {
            Dark(sBig);
            if (pulse % 60 == 41) Screens();
            if (sBig && p != 1 && p != 2 && !Crew.Damage && !sGone) {
                sGone = true;
                sSince = SimClock.CurrentTime();
                sMinutes = 45f;
            } // nothing was hit: it does not take long
            if (SimClock.ElapsedTime(TimeUnit.Minutes, sSince) > sMinutes && p != 1 && p != 2) Back(true);
            return;
        }
        if (p != 0 || !Main.Option(0, true) || !Main.Option(1, true) || Crew.Home == null || !Heavy() || SimClock.ElapsedTime(TimeUnit.Minutes, sTry) < 10f) {
            if (!Heavy()) sTry = SimClock.CurrentTime();
            return;
        }
        sTry = SimClock.CurrentTime();
        if (SimClock.ElapsedTime(TimeUnit.Minutes, sLast) < 25f || !RandomUtil.CoinFlip() || RandomUtil.GetFloat(1f) > .5f) return;
        sLast = sTry;
        if (Bolt()) Flicker(pulse + 3, RandomUtil.GetFloat(1f) < .25f, false, RandomUtil.GetFloat(12f, 40f));
    }
    public static void Back(bool say) {
        if (!sOut && sStep < 0) return;
        sStep = -1;
        sOut = false;
        Light();
        sWas.Clear();
        if (say) Crew.Say("The power is back on.", true);
    }
}
}
