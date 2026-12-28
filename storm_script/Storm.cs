// Storm damage: the script side of Storms & Tornadoes in Apex Radiance.  The graphics part tells it (through a small block of numbers it finds in memory) that
// a tree is falling and where; this part says how high the roofs are there, frightens the Sims, and lets the house suffer.
using System;
using System.Collections.Generic;
using Sims3.Gameplay;
using Sims3.Gameplay.Abstracts;
using Sims3.Gameplay.Actors;
using Sims3.Gameplay.ActorSystems;
using Sims3.Gameplay.Autonomy;
using Sims3.Gameplay.CAS;
using Sims3.Gameplay.Controllers;
using Sims3.Gameplay.Core;
using Sims3.Gameplay.Seasons;
using Sims3.Gameplay.Utilities;
using Sims3.SimIFace;
using Sims3.SimIFace.Enums;
using Sims3.SimIFace.Weather;
using Sims3.UI;
using Sims3.UI.Hud;

[assembly:Tunable]
namespace LoneCorp.StormDamage {
public class Main {
    [Tunable]
    protected static bool kInstantiator = false;
    [Tunable, TunableComment("true: a tree that falls on a house breaks windows and lets the rain in")]
    protected static bool kRealDamage = true;
    [Tunable, TunableComment("most windows one tree can break")]
    protected static int kMaxWindows = 0;
    [Tunable, TunableComment("most appliances one tree can break")]
    protected static int kMaxAppliances = 0;
    [Tunable, TunableComment("true: the camera shakes when a tree strikes the ground")]
    protected static bool kCameraShake = true;
    [Tunable, TunableComment("true: rain and hail bring no fog; foggy days stay as they are")]
    protected static bool kNoStormFog = true;
    [Tunable, TunableComment("Sim minutes that the fright lasts once the storm is over")]
    protected static float kFrightAfterStorm = 240f;

    public const ulong kTerrified = 0x5C3A71E2B9D04F16UL, kTornado = 0x5C3A71E2B9D04F17UL, kThrill = 0x5C3A71E2B9D04F18UL;
    // 0-3 a mark to be found by; 4 a pulse; 5 the graphics part's request number, 6 the last one answered; 8.. request; 20.. answer
    [Tunable, TunableComment("what the storm cleanup crew costs")]
    protected static int kCrewCost = 1500;
    public static int CrewCost {
        get {
            int[] b = sBox;
            return b != null && b[160] != 0 ? Math.Max(0, b[163]) : kCrewCost;
        }
    }
    // what the player chose in Apex Radiance, 160..: 0 not said (yet), 1 on, 2 off.  160 storms, 161 lightning, 162 power cut, 163 the crew's price, 164 the
    // Sims' reactions, 165 no fog in rain, 166 the camera shakes
    public static bool Option(int i, bool otherwise) {
        int[] b = sBox;
        return b == null || b[160 + i] == 0 ? otherwise : b[160 + i] == 1;
    }
    public static int[] Box {
        get { return sBox; }
    }
    static int[] sBox;
    [PersistableStatic]
    static List<ObjectGuid> sGlass =
        new List<ObjectGuid>(); // windows with broken glass; kept in the saved game. A new window is another object, so it is whole
    static bool sAfraid, sLeak, sTree;
    static ulong sTreeLot;
    static Vector3 sLeakAt;
    static ulong sLeakLot;
    static int sLeakRoom, sPulse, sCalm;
    static ObjectGuid sTask = ObjectGuid.InvalidObjectGuid;

    static Main() {
        try {
            ClearAir.Install();
        } catch (Exception) {}
        World.OnWorldLoadFinishedEventHandler += new EventHandler(OnLoaded);
        World.OnWorldQuitEventHandler += new EventHandler(OnQuit);
    }
    static void OnLoaded(object s, EventArgs e) {
        try {
            AddMoodlet(kTerrified, "TerrifiedByStorm", -40, 720f);
            AddMoodlet(kTornado, "TornadoWarning", -50, 240f);
            AddMoodlet(kThrill, "TornadoThrill", 40, 360f);
        } catch (Exception x) { Oops("moodlet", x); }
        if (sBox == null) {
            sBox = new int[200];
            int k = 0x2B7E1516; // put together here, so that only the living block carries the mark
            sBox[0] = k ^ 0x5A5A1234;
            sBox[1] = k ^ 0x13572468;
            sBox[2] = k ^ 0x0F1E2D3C;
            sBox[3] = k ^ 0x76543210;
        }
        sBox[71] = 3;
        sBox[91] = Sims3.Gameplay.Core.RandomUtil.GetInt(1, 1000000000);
        sBox[90] = 0;
        sBox[72] = sBox[73] = 0;
        Crew.Reset();
        Drips.Reset();
        Power.Reset();
        Shelter.Reset();
        sBox[86] = 0;
        sBox[92] = sBox[93] = sBox[94] = sBox[95] = 0;
        sGlass = new List<ObjectGuid>(); // windows no longer break: what an earlier version broke is whole again
        Glass(sBox);
        sBox[6] = sBox[5];
        sLeak = false;
        sTree = false;
        sAfraid = true; // whoever is still afraid from an earlier session is looked after
        if (sTask != ObjectGuid.InvalidObjectGuid) Simulator.DestroyObject(sTask);
        sTask = Simulator.AddObject(new Watch());
    }
    static void OnQuit(object s, EventArgs e) {
        if (sTask != ObjectGuid.InvalidObjectGuid) {
            Simulator.DestroyObject(sTask);
            sTask = ObjectGuid.InvalidObjectGuid;
        }
        try {
            Power.Back(false);
        } catch (Exception) {}
        sLeak = false;
        sAfraid = false;
        sGlass = new List<ObjectGuid>();
        if (sBox != null) sBox[96] = 0;
    }
    [Persistable(false)]
    public class Watch : Task {
        public override void Simulate() {
            while (true) {
                try {
                    Main.Step();
                } catch (Exception x) { Main.Oops("step", x); }
                Simulator.Sleep(0);
            }
        }
    }
    // an error of one step: the script goes on with the next
    public static void Oops(string where, Exception e) {}
    static void AddMoodlet(ulong id, string name, int mood, float minutes) {
        Dictionary<ulong, BuffInstance> all = BuffManager.BuffDictionary;
        if (all == null || all.ContainsKey(id)) return;
        Buff.BuffData d = new Buff.BuffData();
        BuffInstance like = null;
        foreach (BuffNames n in mood > 0 ? new BuffNames[] { BuffNames.AdrenalineRush, BuffNames.Excited }
                                         : new BuffNames[] { BuffNames.Terrified, BuffNames.Scared, BuffNames.Panicked })
            if (all.TryGetValue((ulong)n, out like) && like != null) break;
        if (like != null) {
            d.mThumbKey = like.ThumbKey;
            d.mThumbString = like.ThumbString;
        }
        d.mBuffGuid = (BuffNames)id;
        d.mBuffName = name;
        d.mDescription = name + "Description";
        d.mHelpText = name + "Help";
        d.mBuffCategory = BuffCategory.Mental;
        d.mVersion = 0.0;
        d.mMoodletColor = MoodColor.Invalid;
        d.mAxisEffected = mood > 0 ? MoodAxis.Happy : MoodAxis.Stressed;
        d.mPolarityOverride = mood > 0 ? Polarity.Positive : Polarity.Negative;
        d.mEffectValue = mood;
        d.mDelayTimer = 0f;
        d.mTimeoutSimMinutes = minutes;
        d.mSolveCommodity = CommodityKind.None;
        d.mSolveTime = float.MinValue;
        d.mFacialIdles = new string[0];
        d.mTopic = "";
        d.mNeededTraitList = new List<TraitNames>();
        d.mIncreasedEffectivenessList = new List<Sims3.Gameplay.Socializing.SocialManager.SocialEffectiveness>();
        d.mReducedEffectivenessList = new List<Sims3.Gameplay.Socializing.SocialManager.SocialEffectiveness>();
        d.mDisallowedOccults = new List<OccultTypes>();
        d.mJazzStateSuffix = "";
        d.mProductVersion = ProductVersion.BaseGame;
        d.mAvailabilityFlags = Sims3.SimIFace.CAS.CASAGSAvailabilityFlags.All;
        Buff b = new Buff(d);
        all[id] = new BuffInstance(b, b.BuffGuid, b.EffectValue, b.TimeoutSimMinutes);
    }
    // something has happened that has to be looked at once the storm is over
    public static void After() {
        sAfraid = true;
        sCalm = 0;
        Crew.Hush();
    }
    public static bool Storming() {
        PrecipitationIntensity i;
        if (SeasonsManager.CurrentWeather == Weather.Hail) return true;
        return SeasonsManager.IsRaining(out i) && (i == PrecipitationIntensity.Heavy || i == PrecipitationIntensity.Moderate);
    }
    static void Step() {
        int[] b = sBox;
        if (b == null) return;
        b[4]++;
        sPulse++;
        try {
            ClearAir.Tick(Option(0, true) && Option(5, kNoStormFog));
            b[70] = ClearAir.sUsed > 0 ? 1 : 2;
        } catch (Exception x) { Oops("fog", x); }
        if (sPulse % 10 == 0) {
            Lot home = LotManager.ActiveLot;
            b[23] = home == null || World.LotRoofVisible(home.LotId) ? 1 : 0;
        }
        if (sPulse % 8 == 0) try {
                Glass(b);
            } catch (Exception x) { Oops("glass", x); }
        try {
            Shelter.Tick(sPulse, b);
        } catch (Exception x) { Oops("tornado", x); }
        try {
            Power.Tick(sPulse, b);
        } catch (Exception x) { Oops("power", x); }
        try {
            Drips.Tick(sPulse, b);
        } catch (Exception x) { Oops("leak", x); }
        try {
            Crew.Tick(sPulse);
        } catch (Exception x) { Oops("crew", x); }
        if (b[5] != b[6]) {
            int what = b[8];
            try {
                if (what == 1) Heights(b);
                else if (what == 2)
                    Struck(b);
                else if (what == 3)
                    sLeak = false;
            } catch (Exception x) {
                b[21] = -1;
                Oops("request " + what, x);
            }
            b[6] = b[5];
        }
        if (sPulse % 60 == 0 && (sAfraid || sLeak)) {
            if (Storming()) {
                sCalm = 0;
                if (sTree && Option(4, true) && sPulse % 1800 == 0) StillAfraid();
            } else if (++sCalm > 3) {
                Calm();
                return;
            }
        }
    }
    // the roofs along and beside the way the tree falls: 12 places, 1.25 m apart, in 3 rows 1.2 m apart; mm above the foot of the tree
    static void Heights(int[] b) {
        Vector3 at = At(b);
        float w = b[12] * .0001f, c = (float)Math.Cos(w), s = (float)Math.Sin(w);
        for (int i = 0; i < 36; i++) b[24 + i] = -1000000;
        b[21] = 0;
        b[22] = 0;
        Lot lot = LotManager.GetLotAtPoint(at);
        if (lot == null) return;
        int n = 0, above = 0, rooms = 0;
        Vector3[] many = null;
        try {
            World.FindPointsOnRoofs(lot.LotId, 400u, out many);
        } catch (Exception x) { Oops("roofs", x); }
        for (int i = 0; i < 12; i++)
            for (int r = 0; r < 3; r++) {
                float a = 1f + 1.25f * i, o = (r - 1) * 1.2f;
                Vector3 p = new Vector3(at.x + c * a - s * o, at.y + .5f, at.z + s * a + c * o);
                float h = -1000f;
                try { // the game's own answer to whether it found something is always no, so the points themselves are looked at
                    Vector3[] seed = new Vector3[] { p }, got;
                    World.FindPointsOnRoofsAbove(lot.LotId, ref seed, out got);
                    if (got != null)
                        foreach (Vector3 q in got)
                            if (Math.Abs(q.x - p.x) < 1f && Math.Abs(q.z - p.z) < 1f && q.y > at.y + 1.5f && q.y < at.y + 40f) h = Math.Max(h, q.y - at.y);
                    if (h > -900f) above++;
                } catch (Exception x) { Oops("roof", x); }
                if (h < -900f && many != null) { // the nearest of many points on the roofs
                    float best = 1.1f * 1.1f;
                    foreach (Vector3 q in many) {
                        float d = (q.x - p.x) * (q.x - p.x) + (q.z - p.z) * (q.z - p.z);
                        if (d < best && q.y > at.y + 1.5f && q.y < at.y + 40f) {
                            best = d;
                            h = q.y - at.y;
                        }
                    }
                }
                if (h < -900f && RoomAt(p) > 0) {
                    h = 4.2f;
                    rooms++;
                } // a room, but no word of its roof
                if (h > -900f) {
                    b[24 + i * 3 + r] = (int)(h * 1000f);
                    n++;
                }
            }
        b[60] = above;
        b[61] = many == null ? -1 : many.Length;
        b[62] = rooms;
        b[21] = n;
        b[22] = World.LotRoofVisible(lot.LotId) ? 1 : 0;
    }
    // tells the graphics part where the broken windows stand at this moment: 96 how many; 97.. x, y, z (mm) and a number of their own
    public static List<GameObject> BrokenWindows(Lot l) {
        List<GameObject> r = new List<GameObject>();
        if (sGlass != null && l != null)
            foreach (ObjectGuid g in sGlass) {
                GameObject o = GameObject.GetObject(g);
                if (o != null && !o.HasBeenDestroyed && o.InWorld && o.LotCurrent == l) r.Add(o);
            }
        return r;
    }
    public static void Mend(GameObject o) {
        if (sGlass != null) sGlass.Remove(o.ObjectId);
        if (sBox != null) Glass(sBox);
    }
    static void Glass(int[] b) {
        int n = 0;
        if (sGlass != null)
            foreach (ObjectGuid g in sGlass) {
                if (n >= 14) break;
                GameObject o = GameObject.GetObject(g);
                if (o == null || o.HasBeenDestroyed || !o.InWorld) continue;
                Vector3 p = o.Position;
                int at = 97 + n * 4;
                b[at] = (int)(p.x * 1000f);
                b[at + 1] = (int)(p.y * 1000f);
                b[at + 2] = (int)(p.z * 1000f);
                b[at + 3] = (int)(g.Value % 9973UL);
                n++;
            }
        b[96] = n;
    }
    static int RoomAt(Vector3 p) {
        LotLocation l = LotLocation.Invalid;
        ulong lot = World.GetLotLocationAtFloor(p, ref l);
        return lot == 0 ? 0 : (int)World.GetRoomId(lot, l, eRoomDefinition.LightBlocking);
    }
    static Vector3 At(int[] b) { return new Vector3(b[9] * .001f, b[10] * .001f, b[11] * .001f); }
    static void Struck(int[] b) {
        Vector3 at = At(b);
        float w = b[12] * .0001f, c = (float)Math.Cos(w), s = (float)Math.Sin(w), H = b[13] * .001f, hit = b[14] * .001f;
        Lot lot = LotManager.GetLotAtPoint(at);
        if (Option(6, kCameraShake)) {
            try {
                CameraController.Shake(hit > 0 ? 1.6f : 1f, hit > 0 ? 1.1f : .8f);
            } catch (Exception) {}
        }
        if (lot == null) return;
        if (lot != Household.ActiveHouseholdLot) {
            b[40] = b[41] = 0;
            return;
        }
        After();
        sTree = true;
        sTreeLot = lot.LotId;
        sCalm = 0;
        List<Sim> sims = new List<Sim>(lot.GetAllActors());
        if (Option(4, true))
            foreach (Sim m in sims) {
                if (m == null || m.BuffManager == null) continue;
                if (!Nerve.Brave(m)) try {
                        m.BuffManager.RemoveElement(kTerrified);
                        m.BuffManager.AddElement(kTerrified, Origin.None);
                    } catch (Exception x) { Oops("fright", x); }
                try {
                    if (!(m.IsSleeping) && !m.InteractionQueue.HasInteractionOfType(TakeCover.Singleton))
                        m.PlayReaction(hit > 0 ? ReactionTypes.FreakOut : ReactionTypes.Scared, ReactionSpeed.ImmediateWithoutOverlay);
                } catch (Exception) {}
            }
        int windows = 0, things = 0;
        if (hit > 0 && kRealDamage) {
            float wide = Math.Max(1.6f, H * .20f), crown = Math.Max(3f, H * .34f);
            List<KeyValuePair<float, GameObject>> panes = new List<KeyValuePair<float, GameObject>>();
            for (int i = sGlass.Count; i-- > 0;)
                if (GameObject.GetObject(sGlass[i]) == null) sGlass.RemoveAt(i); // sold long ago
            foreach (GameObject o in lot.GetObjects<GameObject>()) {
                if (o == null || o.InInventory) continue;
                Vector3 p = o.Position;
                float dx = p.x - at.x, dz = p.z - at.z, a = dx * c + dz * s, q = Math.Abs(-dx * s + dz * c);
                if (o is Windows) { // how far the window is from the crown, which is much wider than the trunk
                    float e = Math.Max(0f, Math.Max(H * .35f - a, a - H));
                    if (!sGlass.Contains(o.ObjectId)) panes.Add(new KeyValuePair<float, GameObject>((float)Math.Sqrt(q * q + e * e), o));
                    continue;
                }
                if (a < 1f || a > H * .95f || q > wide) continue;
                if (things < kMaxAppliances && o.Repairable != null && !o.Repairable.Broken && q < wide * .8f) {
                    try {
                        o.Repairable.BreakObject();
                        if (o.Repairable.Broken) things++;
                    } catch (Exception x) { Oops("appliance", x); }
                }
            }
            panes.Sort(delegate(KeyValuePair<float, GameObject> x, KeyValuePair<float, GameObject> y) {
                return x.Key.CompareTo(y.Key);
            }); // the nearest ones break; and one at least, if there is any close by
            foreach (KeyValuePair<float, GameObject> w1 in panes)
                if (windows < kMaxWindows && sGlass.Count < 14 && (w1.Key < crown || (windows == 0 && w1.Key < 9f))) {
                    sGlass.Add(w1.Value.ObjectId);
                    windows++;
                }
        }
        b[40] = windows;
        b[41] = things;
        try {
            if (lot == Household.ActiveHouseholdLot) {
                string t = hit > 0 ? "A tree has crashed into the house!" +
                                         (windows > 0 ? " Broken windows: " + windows + ". Buy new ones, or call a cleanup crew." : "") +
                                         (things > 0 ? " Broken appliances: " + things + "." : "") + ""
                                   : "The storm has torn a tree out of the ground! It can be sold in Build Mode, or taken away by a cleanup crew.";
                StyledNotification.Show(new StyledNotification.Format(t, StyledNotification.NotificationStyle.kGameMessageNegative));
            }
        } catch (Exception) {}
    }
    static void StillAfraid() { // as long as the storm lasts, whatever the moodlet's own clock says
        Lot lot = LotManager.GetLot(sTreeLot);
        if (lot == null) return;
        foreach (Sim m in new List<Sim>(lot.GetAllActors())) try {
                if (m != null && m.BuffManager != null && !Nerve.Brave(m)) {
                    BuffInstance i = m.BuffManager.GetElement(kTerrified);
                    if (i == null) m.BuffManager.AddElement(kTerrified, Origin.None);
                    else if (i.TimeoutCount < 600f)
                        i.TimeoutCount = 720f;
                }
            } catch (Exception x) { Oops("fright", x); }
    }
    static void Calm() { // the storm is over, the fright is not: it wears off by itself
        bool look = sTree || Crew.Damage;
        sAfraid = false;
        sTree = false;
        sLeak = false;
        sCalm = 0;
        if (look) try {
                Crew.LookAround();
            } catch (Exception x) { Oops("look", x); }
        foreach (Sim m in Sims3.Gameplay.Queries.GetObjects<Sim>()) try {
                if (m != null && m.BuffManager != null) {
                    BuffInstance i = m.BuffManager.GetElement(kTerrified);
                    if (i != null && i.TimeoutCount > kFrightAfterStorm) i.TimeoutCount = kFrightAfterStorm;
                }
            } catch (Exception) {}
    }
}
// stands between the game and its weather and passes everything on, but for the fog that comes with rain and hail
public class ClearAir : IWeatherControl {
    public static bool sOff = true;
    public static int sUsed;
    readonly IWeatherControl m;
    ClearAir(IWeatherControl inner) { m = inner; }
    public static void Install() {
        IWeatherControl now = AppDomain.CurrentDomain.GetData("WeatherControl") as IWeatherControl;
        if (now != null && !(now is ClearAir)) AppDomain.CurrentDomain.SetData("WeatherControl", new ClearAir(now));
    }
    static bool Wet(PrecipitationType t) { return t == PrecipitationType.Rain || t == PrecipitationType.Hail; }
    public static void Tick(bool off) { // for the case that the game took hold of its weather before this was here
        sOff = off;
        if (!off || sUsed > 0) return;
        WeatherSettings s = WeatherControl.Settings;
        if (s.PrecipitationFogStrength > 0f && Wet(s.PrecipitationType)) {
            WeatherControl.SetFogStrength(0f, s.NormalFogStrength);
            WeatherControl.SendSettings();
        }
    }
    public float PrecipitationFogStrength {
        get { return m.PrecipitationFogStrength; }
        set { m.PrecipitationFogStrength = sOff && Wet(m.PrecipitationType) ? 0f : value; }
    }
    public void SendSettings() {
        sUsed = 1;
        m.SendSettings();
    }
    public void SetTreeLeafCover(float a, float b, bool c) { m.SetTreeLeafCover(a, b, c); }
    public void SetSunriseAndSunsetTimeOffsets(float a, float b) { m.SetSunriseAndSunsetTimeOffsets(a, b); }
    public WeatherSettings Settings {
        get { return m.Settings; }
        set { m.Settings = value; }
    }
    public PrecipitationType PrecipitationType {
        get { return m.PrecipitationType; }
        set { m.PrecipitationType = value; }
    }
    public float PrecipitationStrength {
        get { return m.PrecipitationStrength; }
        set { m.PrecipitationStrength = value; }
    }
    public int PrecipitationIntensityAudioIndex {
        get { return m.PrecipitationIntensityAudioIndex; }
        set { m.PrecipitationIntensityAudioIndex = value; }
    }
    public float WindStrength {
        get { return m.WindStrength; }
        set { m.WindStrength = value; }
    }
    public int WindIntensityAudioIndex {
        get { return m.WindIntensityAudioIndex; }
        set { m.WindIntensityAudioIndex = value; }
    }
    public WeatherTerrainType WeatherTerrain {
        get { return m.WeatherTerrain; }
        set { m.WeatherTerrain = value; }
    }
    public float FrostAmount {
        get { return m.FrostAmount; }
        set { m.FrostAmount = value; }
    }
    public float SnowThicknessAmount {
        get { return m.SnowThicknessAmount; }
        set { m.SnowThicknessAmount = value; }
    }
    public bool IsSnowMelting {
        get { return m.IsSnowMelting; }
        set { m.IsSnowMelting = value; }
    }
    public float SnowRoadTrackDepthAmount {
        get { return m.SnowRoadTrackDepthAmount; }
        set { m.SnowRoadTrackDepthAmount = value; }
    }
    public float WetAmount {
        get { return m.WetAmount; }
        set { m.WetAmount = value; }
    }
    public float PondFreezeAmount {
        get { return m.PondFreezeAmount; }
        set { m.PondFreezeAmount = value; }
    }
    public float HeatShimmerDistance {
        get { return m.HeatShimmerDistance; }
        set { m.HeatShimmerDistance = value; }
    }
    public Season CurrentSeason {
        get { return m.CurrentSeason; }
        set { m.CurrentSeason = value; }
    }
    public float WorldLeavesAmount {
        get { return m.WorldLeavesAmount; }
        set { m.WorldLeavesAmount = value; }
    }
    public float CloudinessTarget {
        get { return m.CloudinessTarget; }
        set { m.CloudinessTarget = value; }
    }
    public float NormalFogStrength {
        get { return m.NormalFogStrength; }
        set { m.NormalFogStrength = value; }
    }
}
}
