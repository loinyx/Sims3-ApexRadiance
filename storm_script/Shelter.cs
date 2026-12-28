// A tornado: when the sirens sound everybody at home hides, in the basement if there is one, else in a bathroom, until it is gone
using System;
using System.Collections.Generic;
using Sims3.Gameplay;
using Sims3.Gameplay.Abstracts;
using Sims3.Gameplay.Actors;
using Sims3.Gameplay.ActorSystems;
using Sims3.Gameplay.Autonomy;
using Sims3.Gameplay.CAS;
using Sims3.Gameplay.Core;
using Sims3.Gameplay.Interactions;
using Sims3.Gameplay.Interfaces;
using Sims3.Gameplay.Objects.Plumbing;
using Sims3.Gameplay.Utilities;
using Sims3.SimIFace;
using Sims3.UI;

namespace LoneCorp.StormDamage {
// how a Sim takes a tornado: by the traits.  Children hide, whatever their traits
public class Nerve {
    public string Name, Does;
    public bool Out, Calm, Fearless;
    public float Wait;
    public string[] Acts;
    TraitNames mTrait;
    Nerve(TraitNames t, string name, string does, bool out_, bool calm, bool fearless, float wait, params string[] acts) {
        mTrait = t;
        Name = name;
        Does = does;
        Out = out_;
        Calm = calm;
        Fearless = fearless;
        Wait = wait;
        Acts = acts;
    }
    const string kPanic = "a_idle_panic_ufoInvasion_x", kDistress = "a_react_watch_distressed_standing_x", kWhy = "a_react_whyMe_standing_x";
    static Nerve sPlain;
    static Nerve[] sAll;
    static void Make() {
        sPlain = new Nerve(TraitNames.Unknown, "", "hides", false, false, false, 0f, "a_reactRats_coward_x", kDistress, kPanic);
        sAll = new Nerve[] {
            // the first that fits counts
            new Nerve(TraitNames.Daredevil, "Daredevil", "runs OUT to watch the tornado", true, false, true, 0f, "a_react_cheer_x", "a_react_cheer2_standing_x",
                      "a_react_pumpFist_x", "a_react_excitedA_standing_x"),
            new Nerve(TraitNames.Insane, "Insane", "goes out to have a word with the tornado", true, true, true, 0f, "a_trait_insane_argue_x",
                      "a_trait_insane_catchfly", "a_react_laughAt_standing_x", "a_react_evilLaugh_x"),
            new Nerve(TraitNames.Coward, "Coward", "wets their pants, then runs for cover", false, false, false, 0f, "a_trait_coward3_x",
                      "a_reactRats_coward_x", kPanic, "a_trait_coward3_x"),
            new Nerve(TraitNames.Brave, "Brave", "stays calm and walks to shelter", false, true, true, 0f, "a_reactToRats_brave_x", "a_react_shrug1_standing_x",
                      "a_react_waveA_standing_x"),
            new Nerve(TraitNames.Neurotic, "Neurotic", "panics completely", false, false, false, 0f, kPanic, kWhy, kPanic, kDistress),
            new Nerve(TraitNames.OverEmotional, "Over-Emotional", "hides and cries", false, false, false, 0f, "a_trait_crybaby2_x", kWhy, "a_trait_crybaby2_x"),
            new Nerve(TraitNames.Adventurous, "Adventurous", "goes out to see it", true, false, true, 0f, "a_museum_pointHigh_x", "a_react_excitedB_standing_x",
                      "a_react_surprise1_standing_x"),
            new Nerve(TraitNames.HotHeaded, "Hot-Headed", "hides, and is furious about it", false, false, false, 0f, "a_react_boo_standing_x",
                      "a_react_boo02_standing_x", "a_showStage_react_negative_loop1_x"),
            new Nerve(TraitNames.Evil, "Evil", "hides and enjoys the destruction", false, true, true, 0f, "a_react_evilLaugh_x", "a_react_enemyLaugh_x",
                      "a_react_evilLaugh_x"),
            new Nerve(TraitNames.Grumpy, "Grumpy", "walks to shelter, complaining", false, true, false, 0f, "a_react_annoyed_sigh_standing_x",
                      "a_react_bored_x", "a_react_boo_standing_x"),
            new Nerve(TraitNames.AbsentMinded, "Absent-Minded", "notices the sirens only after a while", false, false, false, 7f, "a_react_surprise_standing_x",
                      kDistress, kPanic),
            new Nerve(TraitNames.Excitable, "Excitable", "hides, half scared and half thrilled", false, false, false, 0f, "a_trait_excitable2_x", kPanic,
                      "a_react_excitedA_standing_x", kDistress),
            new Nerve(TraitNames.GoodSenseOfHumor, "Good Sense of Humor", "hides and jokes about it", false, false, false, 0f, "a_react_giggle_x",
                      "a_react_laughAt_standing_x", kDistress)
        };
    }
    public static Nerve Of(Sim s) {
        if (sAll == null) Make();
        try {
            if (s != null && s.IsHuman && s.SimDescription.TeenOrAbove)
                foreach (Nerve n in sAll)
                    if (s.HasTrait(n.mTrait)) return n;
        } catch (Exception x) { Main.Oops("traits", x); }
        return sPlain;
    }
    public static bool Brave(Sim s) { return Of(s).Fearless; }
}
public static class Shelter {
    static int sPhase, sTries, sNext;
    public static bool sOn;
    static DateAndTime sSince;
    public static void Reset() {
        sPhase = 0;
        sTries = 0;
        sOn = false;
    }
    // 86: what the graphics part says of the tornado (1 the siren, 2 it is here, 3 just gone); 87: the hour of the day, plus one, for the neighbours' repairs
    // overnight
    public static void Tick(int pulse, int[] b) {
        if (pulse % 60 == 10) {
            b[87] = 1 + (int)SimClock.HoursPassedOfDay;
            b[90] = 1 + SimClock.ElapsedCalendarDays();
        }
        if (pulse % 10 != 3) return;
        int p = Main.Option(4, true) ? b[86] : 0;
        if (p != sPhase) {
            int was = sPhase;
            sPhase = p;
            if (p == 1) Warn();
            else if (p == 2) {
                sOn = true;
                sTries = 3;
                sNext = 0;
            } else if (was == 1 || was == 2)
                Over();
        }
        /* a hand on the mouse or the keys stops the camera on its way: so it is looked at whether it got there, and asked again */ if (sTries > 0 && p == 2 &&
                                                                                                                                        System.Environment
                                                                                                                                                    .TickCount -
                                                                                                                                                sNext >=
                                                                                                                                            0) {
            if (Facing(b[88] * .001f, b[89] * .001f)) sTries = 0;
            else {
                sTries--;
                sNext = System.Environment.TickCount + 3200;
                Look(b[88] * .001f, b[89] * .001f);
            }
        }
        if (sOn && pulse % 120 == 63) Again();
        if (sOn && SimClock.ElapsedTime(TimeUnit.Minutes, sSince) > 180f) Over(); // whatever happens, nobody stays in there for ever
    }
    static bool Facing(float x, float z) {
        try {
            Vector3 eye = CameraController.GetPosition(), at = CameraController.GetTarget();
            double t = Math.Atan2(z - eye.z, x - eye.x) - Math.Atan2(at.z - eye.z, at.x - eye.x);
            while (t > Math.PI) t -= 2 * Math.PI;
            while (t < -Math.PI) t += 2 * Math.PI;
            double flat = Math.Sqrt((at.x - eye.x) * (at.x - eye.x) + (at.z - eye.z) * (at.z - eye.z));
            return Math.Abs(t) < .4 && Math.Abs(eye.y - at.y) < flat * .6;
        } catch (Exception) { return true; }
    }
    // the camera turns to where the tornado comes down; the house stays in the foreground. After that it is the player's again
    static void Look(float x, float z) {
        try {
            if (x == 0f && z == 0f || CameraController.IsMapViewModeEnabled() || GameStates.IsBuildBuyLikeState) return;
            Lot l = Crew.Home;
            if (l == null) return;
            Vector3 eye = CameraController.GetPosition(), at = CameraController.GetTarget();
            double ax = at.x - eye.x, az = at.z - eye.z;
            if (ax * ax + az * az < .01) return;
            Vector3 home = l.GetCenterPosition();
            double hx = at.x - home.x, hz = at.z - home.z;
            Vector3 to = hx * hx + hz * hz < 625.0 ? at : home;
            to.y = Math.Max(home.y, to.y) + 3f;
            if (to.y > home.y + 6f) to.y = home.y + 6f;
            // how the game counts its angles is taken from the way the camera looks now
            double turn = (Math.Atan2(z - to.z, x - to.x) - Math.Atan2(az, ax)) * 57.29577951;
            float yaw = CameraController.GetYawDegrees() + (float)turn;
            while (yaw < 0f) yaw += 360f;
            while (yaw >= 360f) yaw -= 360f;
            CameraController.DisableObjectFollow();
            CameraController.RequestLerpToTarget(to, 2.5f, false);
            CameraController.RequestLerpToZoomAndRotation(28f, -14f, yaw, 2.5f);
        } catch (Exception e) { Main.Oops("camera", e); }
    }
    static void Say(string t, bool good) { Crew.Say(t, good); }
    static void Warn() {
        sOn = true;
        sSince = SimClock.CurrentTime();
        Lot l = Crew.Home;
        Say("TORNADO WARNING! The sirens are sounding. Everybody take shelter now: in the basement, or in a bathroom!", false);
        if (l == null) return;
        sSent.Clear();
        foreach (Sim s in new List<Sim>(l.GetAllActors())) {
            if (s == null || s.BuffManager == null || s.InteractionQueue == null) continue;
            bool slept = Wake(s);
            sSent.Add(s);
            Nerve v = Nerve.Of(s);
            try {
                s.BuffManager.RemoveElement(Main.kTornado);
                s.BuffManager.RemoveElement(Main.kThrill);
                if (v.Out) s.BuffManager.AddElement(Main.kThrill, Origin.None);
                else if (!v.Fearless)
                    s.BuffManager.AddElement(Main.kTornado, Origin.None);
                if (v.Name == "Coward" || v.Name == "Neurotic") {
                    s.BuffManager.RemoveElement(Main.kTerrified);
                    s.BuffManager.AddElement(Main.kTerrified, Origin.None);
                }
            } catch (Exception x) { Main.Oops("tornado moodlet", x); }
            try {
                if (s.IsHuman && !s.SimDescription.ToddlerOrBelow) {
                    s.InteractionQueue.CancelAllInteractions();
                    s.InteractionQueue.AddNext(TakeCover.Singleton.CreateInstance(l, s, new InteractionPriority(InteractionPriorityLevel.High), false, true));
                    if (v.Name == "Coward")
                        s.InteractionQueue.AddNext(
                            Sim.BladderFailure.Singleton.CreateInstance(s, s, new InteractionPriority(InteractionPriorityLevel.High), false, false));
                }
            } catch (Exception x) { Main.Oops("shelter", x); }
        }
    }
    // sirens wake everybody, the way the game itself does it when something haunts a sleeper
    static List<Sim> sSent = new List<Sim>();
    public static bool Wake(Sim s) {
        try {
            if (!s.IsSleeping) return false;
            s.InteractionQueue.CancelNthInteraction(0, false, ExitReason.CanceledByScript);
            return true;
        } catch (Exception x) {
            Main.Oops("waking", x);
            return false;
        }
    }
    // whoever still lies in bed, or never got the word, is told again
    static void Again() {
        foreach (Sim s in sSent) try {
                if (s == null || s.HasBeenDestroyed || s.InteractionQueue == null || !s.IsHuman || s.SimDescription.ToddlerOrBelow || !s.IsSleeping) continue;
                Wake(s);
                if (!s.InteractionQueue.HasInteractionOfType(TakeCover.Singleton) && s.LotCurrent != null)
                    s.InteractionQueue.AddNext(
                        TakeCover.Singleton.CreateInstance(s.LotCurrent, s, new InteractionPriority(InteractionPriorityLevel.High), false, true));
            } catch (Exception x) { Main.Oops("waking", x); }
    }
    static void Over() {
        if (!sOn) return;
        sOn = false;
        Main.After();
        Say("The tornado is gone. It is safe to come out again.", true);
        foreach (Sim m in Sims3.Gameplay.Queries.GetObjects<Sim>()) try {
                if (m != null && m.BuffManager != null) {
                    BuffInstance i = m.BuffManager.GetElement(Main.kTornado);
                    if (i != null && i.TimeoutCount > 60f) i.TimeoutCount = 60f;
                }
            } catch (Exception) {}
    }
    public static string Kind(GameObject o) {
        return o.Level < 0 ? "the basement" : o is Toilet || o is Shower || o is Bathtub ? "a bathroom" : "another room";
    }
    // places to hide in, the best first
    public static List<GameObject> Places(Sim s, Lot l) {
        List<KeyValuePair<float, GameObject>> all = new List<KeyValuePair<float, GameObject>>();
        Vector3 at = s.Position;
        foreach (GameObject o in l.GetObjects<GameObject>()) {
            if (o == null || o is Sim || o.InInventory || o.RoomId <= 0 || o.IsOutside) continue;
            Vector3 p = o.Position;
            float d = (float)Math.Sqrt((p.x - at.x) * (p.x - at.x) + (p.z - at.z) * (p.z - at.z)) + 8f * Math.Abs(p.y - at.y), class_;
            if (o.Level < 0) class_ = 0f;
            else if (o is Toilet || o is Shower || o is Bathtub)
                class_ = 1000f;
            else if (o.RoomId == s.RoomId && o.Level == s.Level)
                class_ = 3000f;
            else
                class_ = 2000f;
            all.Add(new KeyValuePair<float, GameObject>(class_ + d, o));
        }
        all.Sort(delegate(KeyValuePair<float, GameObject> x, KeyValuePair<float, GameObject> y) { return x.Key.CompareTo(y.Key); });
        List<GameObject> r = new List<GameObject>();
        List<int> rooms = new List<int>();
        foreach (KeyValuePair<float, GameObject> k in all)
            if (!rooms.Contains(k.Value.RoomId)) {
                rooms.Add(k.Value.RoomId);
                r.Add(k.Value);
                if (r.Count >= 4) break;
            }
        return r;
    }
}
public class TakeCover : Interaction<Sim, Lot> {
    public static readonly InteractionDefinition Singleton = new Definition();
    [DoesntRequireTuning]
    public class Definition : InteractionDefinition<Sim, Lot, TakeCover> {
        protected override string GetInteractionName(Sim a, Lot t, InteractionObjectPair iop) {
            return Nerve.Of(a).Out ? "Watch the Tornado" : "Hide From the Tornado";
        }
        protected override bool Test(Sim a, Lot t, bool isAutonomous, ref GreyedOutTooltipCallback g) { return true; }
    }
    // out on the lawn, on the side the tornado comes from, always turned towards it
    static Vector3 Funnel() {
        int[] b = Main.Box;
        return new Vector3(b[88] * .001f, 0f, b[89] * .001f);
    }
    bool Watch(Nerve me) {
        if (!me.Calm) Actor.RequestWalkStyle(Sim.WalkStyle.Run);
        try {
            Vector3 c = Target.GetCenterPosition(), f = Funnel();
            float dx = f.x - c.x, dz = f.z - c.z, l = (float)Math.Sqrt(dx * dx + dz * dz) + .1f;
            for (float away = 15f; away > 4f; away -= 3.5f) {
                Vector3 at = new Vector3(c.x + dx / l * away, c.y, c.z + dz / l * away), p, d;
                at.y = World.GetTerrainHeight(at.x, at.z);
                World.FindGoodLocationParams g = new World.FindGoodLocationParams(at, FindGoodLocationBooleans.Routable);
                g.RequiredRoomID = 0;
                g.MaximumSearchRadius = 6f;
                if (GlobalFunctions.FindGoodLocation(Actor, g, out p, out d) && Actor.RouteToPoint(p)) break;
                if (!Shelter.sOn || Actor.HasExitReason(ExitReason.UserCanceled)) break;
                Actor.ClearExitReasons();
            }
        } catch (Exception x) { Main.Oops("watching", x); } finally {
            if (!me.Calm) Actor.UnrequestWalkStyle(Sim.WalkStyle.Run);
        }
        while (Shelter.sOn && !Actor.HasExitReason(ExitReason.UserCanceled)) {
            try {
                Vector3 f = Funnel();
                f.y = Actor.Position.y;
                Actor.RouteTurnToFace(f);
            } catch (Exception) {}
            Crew.Act(Actor, me.Acts[RandomUtil.GetInt(me.Acts.Length - 1)]);
            Crew.Minutes(RandomUtil.GetFloat(.5f, 1.5f));
        }
        return true;
    }
    bool There(GameObject o) { return o.RoomId == Actor.RoomId && o.Level == Actor.Level; }
    // into the room of this object: several ways, for one may fail where another does not (someone in the way, a narrow room)
    bool GoTo(GameObject o) {
        Vector3 at = o.Position;
        int[] room = new int[] { o.RoomId };
        for (int i = 0; i < 4 && Shelter.sOn; i++) {
            try {
                Route r = null;
                if (i == 0) {
                    r = Actor.CreateRoute();
                    r.PlanToPointRadialRange(at, .4f, 4f, RouteDistancePreference.NoPreference, RouteOrientationPreference.NoPreference, Target.LotId, room);
                } else if (i == 1) {
                    World.FindGoodLocationParams f = new World.FindGoodLocationParams(at, FindGoodLocationBooleans.Routable);
                    f.RequiredRoomID = o.RoomId;
                    f.MaximumSearchRadius = 5f;
                    Vector3 p, d;
                    if (GlobalFunctions.FindGoodLocation(Actor, f, out p, out d)) {
                        r = Actor.CreateRoute();
                        r.PlanToPoint(p);
                    }
                } else if (i == 2) {
                    r = Actor.CreateRoute();
                    r.PlanToPointRadialRange(at, .4f, 1.6f);
                } else
                    Actor.RouteToPointRadialRange(at, .5f, 3f);
                if (r != null && r.PlanResult.Succeeded()) Actor.DoRoute(r);
            } catch (Exception x) { Main.Oops("way " + i, x); }
            if (There(o)) return true;
            if (Actor.HasExitReason(ExitReason.UserCanceled)) return false;
            Actor.ClearExitReasons();
        }
        return false;
    }
    protected override bool Run() {
        if (!Shelter.sOn) return true;
        Actor.ClearExitReasons();
        Nerve me = Nerve.Of(Actor);
        if (me.Wait > 0f) Crew.Minutes(me.Wait);
        if (me.Out) return Watch(me);
        if (me.Name == "Coward") Crew.Act(Actor, "a_trait_coward3_x");
        if (!me.Calm) Actor.RequestWalkStyle(Sim.WalkStyle.Run);
        string how = "no place to hide found";
        try {
            foreach (GameObject o in Shelter.Places(Actor, Target)) {
                if (There(o)) {
                    how = "already in " + Shelter.Kind(o);
                    break;
                }
                if (GoTo(o)) {
                    how = "ran to " + Shelter.Kind(o);
                    break;
                }
                how = "found no way to " + Shelter.Kind(o);
                if (!Shelter.sOn || Actor.HasExitReason(ExitReason.UserCanceled)) break;
            }
        } catch (Exception x) { Main.Oops("hiding", x); } finally {
            if (!me.Calm) Actor.UnrequestWalkStyle(Sim.WalkStyle.Run);
        }
        if (Actor.HasExitReason(ExitReason.UserCanceled)) return false;
        bool grown = Actor.SimDescription.TeenOrAbove;
        while (Shelter.sOn && !Actor.HasExitReason(ExitReason.UserCanceled)) {
            if (grown) Crew.Act(Actor, me.Acts[RandomUtil.GetInt(me.Acts.Length - 1)]);
            else
                try {
                    Actor.PlayReaction(ReactionTypes.Scared, ReactionSpeed.ImmediateWithoutOverlay);
                } catch (Exception) {}
            Crew.Minutes(RandomUtil.GetFloat(1f, 3f));
        }
        return true;
    }
}
}
