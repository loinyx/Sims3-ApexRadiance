// After the storm: the household goes out to look at the damage, and a cleanup crew can be called over the phone.  The man who comes is the game's own
// repairman, sent by the game's own service; only the work he does here is new.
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
using Sims3.Gameplay.Interactions;
using Sims3.Gameplay.Interfaces;
using Sims3.Gameplay.Objects.Electronics;
using Sims3.Gameplay.Services;
using Sims3.Gameplay.Utilities;
using Sims3.SimIFace;
using Sims3.UI;

namespace LoneCorp.StormDamage {
public static class Crew {
    [PersistableStatic]
    static bool sWanted; // a crew has been called and has not finished yet
    static int sTries, sNone;
    static bool sHere;
    static bool sAsked;
    // what the graphics part says: 74 fallen trees at home, 75.. where the first one stands (mm), 78 roofs damaged, 79 its way (1/10000), 80 height, 81 where
    // it struck (mm)
    public static int Trees {
        get {
            int[] b = Main.Box;
            return b == null ? 0 : b[74];
        }
    }
    public static bool Roof {
        get {
            int[] b = Main.Box;
            return b != null && b[78] > 0;
        }
    }
    public static int Town {
        get {
            int[] b = Main.Box;
            return b == null ? 0 : b[95];
        }
    } // houses and trees damaged elsewhere
    public static bool Damage {
        get { return Trees > 0 || Roof || Town > 0 || Main.BrokenWindows(Home).Count > 0; }
    }
    public static Vector3 TreeAt {
        get {
            int[] b = Main.Box;
            return new Vector3(b[75] * .001f, b[76] * .001f, b[77] * .001f);
        }
    }
    public static Vector3 StruckAt {
        get {
            int[] b = Main.Box;
            float w = b[79] * .0001f, r = b[81] > 0? b[81] * .001f + 1f : b[80] * .0006f;
            Vector3 p = TreeAt;
            return new Vector3(p.x + (float)Math.Cos(w) * r, p.y, p.z + (float)Math.Sin(w) * r);
        }
    }
    public static Lot Home {
        get { return Household.ActiveHousehold == null ? null : Household.ActiveHousehold.LotHome; }
    }
    public static void Reset() {
        sLook = false;
        sHere = false;
        sTries = 0;
        sNone = 0;
        sAsked = false;
        sStage = 0;
        sWait = 0;
    }
    public static void Minutes(float m) { Simulator.Sleep((uint)SimClock.ConvertToTicks(m, TimeUnit.Minutes)); }
    // 1: the roof is whole again; 2: the tree at this place is gone
    public static void Tell(int what, Vector3 p) {
        int[] b = Main.Box;
        if (b == null) return;
        b[83] = what;
        b[84] = (int)(p.x * 1000f);
        b[85] = (int)(p.z * 1000f);
        b[72]++;
        for (int i = 0; i < 3000 && b[73] != b[72]; i++) Simulator.Sleep(1);
        for (int i = 0; i < 30; i++) Simulator.Sleep(1);
    }
    public static void Say(string t, bool good) {
        StyledNotification.Show(new StyledNotification.Format(t, good ? StyledNotification.NotificationStyle.kGameMessagePositive
                                                                      : StyledNotification.NotificationStyle.kGameMessageNegative));
    }
    public static void Tick(int pulse) {
        if (pulse % 180 == 30) Phones();
        if (pulse % 60 == 40 && !sAsked && Main.Box != null && Main.Box[7] != 0 && Home != null && Damage && Day && !Main.Storming() && !Shelter.sOn) {
            sAsked = true;
            Later(10f);
        }
        if (pulse % 60 == 50 && sLook) Look(); /* damage from an earlier session */
        if (pulse % 60 == 20 && sWanted) Send();
        if (pulse % (sStage > 1 ? 4 : 20) == 1 && sStage > 0) Job();
    }
    static bool Has(List<InteractionObjectPair> l, InteractionDefinition d) {
        if (l != null)
            foreach (InteractionObjectPair p in l)
                if (p != null && p.InteractionDefinition == d) return true;
        return false;
    }
    // looks at the phones themselves each time: the option is there or it is added
    public static void Phones() {
        Household h = Household.ActiveHousehold;
        if (h == null) return;
        int sims = 0, phones = 0, added = 0, wall = 0;
        foreach (Sim s in new List<Sim>(h.Sims)) {
            if (s == null || !s.IsHuman) continue;
            sims++;
            try {
                if (!Has(s.Interactions, CallFromSim.Singleton)) {
                    s.AddInteraction(CallFromSim.Singleton);
                    added++;
                }
            } catch (Exception x) { Main.Oops("sim", x); }
            try {
                if (s.Inventory == null) continue;
                foreach (IPhoneCell q in s.Inventory.FindAll<IPhoneCell>(false)) {
                    GameObject p = q as GameObject;
                    if (p == null || p.ItemComp == null) continue;
                    phones++;
                    if (!Has(p.ItemComp.InteractionsInventory, CallCrew.Singleton)) {
                        p.AddInventoryInteraction(CallCrew.Singleton);
                        added++;
                    }
                }
            } catch (Exception x) { Main.Oops("phone", x); }
        }
        try {
            if (h.LotHome != null)
                foreach (Phone p in h.LotHome.GetObjects<Phone>())
                    if (p != null && !p.InInventory) {
                        wall++;
                        if (!Has(p.Interactions, CallCrew.Singleton)) {
                            p.AddInteraction(CallCrew.Singleton);
                            added++;
                        }
                    }
        } catch (Exception x) { Main.Oops("wall phone", x); }
    }
    // some time after the storm the family is asked, whatever the phones say
    static void Later(float minutes) {
        AlarmManager.Global.AddAlarm(minutes, TimeUnit.Minutes, new AlarmTimerCallback(AskLater), "storm cleanup", AlarmType.NeverPersisted, null);
    }
    static void AskLater() {
        try {
            Simulator.AddObject(new Sims3.Gameplay.OneShotFunctionTask(new Sims3.Gameplay.Function(Ask)));
        } catch (Exception x) { Main.Oops("ask", x); }
    }
    static void Ask() {
        try {
            Household h = Household.ActiveHousehold;
            if (h == null || !Damage || Wanted || h.FamilyFunds < Main.CrewCost) return;
            if (!Day || Main.Storming() || Shelter.sOn) {
                sAsked = false;
                return;
            } // asked again when it is day
            if (TwoButtonDialog.Show(
                    "The storm has damaged your home.\n\nCall the cleanup crew to take away the tree and repair your house and the neighbourhood for $" +
                        Main.CrewCost + "? You can also call them later with a phone.",
                    "Call Them", "Not Now")) {
                Order(Sim.ActiveActor);
                Say("The cleanup crew is on its way.", true);
            }
        } catch (Exception x) { Main.Oops("ask", x); }
    }
    public static void Order(Sim who) {
        Repairman r = Repairman.Instance;
        Lot l = Home;
        if (r == null || l == null) return;
        sWanted = true;
        sHere = false;
        sWait = 0;
        sStage = 0;
        sTries = 0;
        sNone = 0;
        r.MakeServiceRequest(l, true, who == null ? ObjectGuid.InvalidObjectGuid : who.ObjectId);
    }
    public static bool Wanted {
        get { return sWanted; }
    }
    public static void Done() {
        sWanted = false;
        sHere = false;
    }
    static void Send() {
        Repairman r = Repairman.Instance;
        Lot l = Home;
        if (r == null || l == null) return;
        Sim w = r.GetSimActiveOnLot(l);
        if (w == null && sHere && sStage == 0) {
            Begin();
            return;
        }
        if (sStage > 0 && w == null) return; // he was here and has gone: the work is finished all the same
        if (w == null) {
            if (!r.IsServiceRequested(l) && !r.IsAnySimAssignedToLot(l)) {
                if (++sNone > 20) { sWanted = false; }
            } else
                sNone = 0;
            return;
        }
        if (w.LotCurrent != l) return;
        sHere = true; // still on his way until now
        if (++sWait > 12) Begin();
        if (!Fixing(w) && sWait < 3) return; // he cannot get to the tree: the work is done all the same
        if (w.InteractionQueue == null || w.InteractionQueue.HasInteractionOfType(CleanUp.Singleton)) return;
        if (++sTries > 4) {
            sWanted = false;
            return;
        }
        Hold(w);
        w.InteractionQueue.CancelAllInteractions();
        w.InteractionQueue.AddNext(CleanUp.Singleton.CreateInstance(l, w, new InteractionPriority(InteractionPriorityLevel.CriticalNPCBehavior), false, false));
    }
    static bool Fixing(Sim w) {
        foreach (Situation s in w.Autonomy.SituationComponent.Situations) {
            RepairmanSituation q = s as RepairmanSituation;
            if (q != null) {
                Situation c = q.Child;
                return c is RepairmanSituation.Fixing || c is RepairmanSituation.HangAroundBeforeLeaving;
            }
        }
        return false;
    }
    // the game's repairman leaves as soon as no appliance is broken: as long as he works on the roof or the tree his clock starts again
    public static void Hold(Sim w) {
        try {
            foreach (Situation s in new List<Situation>(w.Autonomy.SituationComponent.Situations)) {
                RepairmanSituation q = s as RepairmanSituation;
                if (q != null) {
                    q.SetState(new RepairmanSituation.Fixing(q));
                    return;
                }
            }
        } catch (Exception x) { Main.Oops("repairman", x); }
    }
    // The job has a clock of its own, started when the man is there: what he does with his hands is only to be looked at, and nothing can keep the work from
    // being done
    public static int sStage;
    static DateAndTime sSince;
    static int sWait;
    public static Vector3 sPlace;
    public static void Begin() {
        if (sStage != 0) return;
        sStage = 1;
        sSince = SimClock.CurrentTime();
        sPlace = Trees > 0 ? TreeAt : Home.Position;
    }
    static void Job() {
        int[] b = Main.Box;
        float m = SimClock.ElapsedTime(TimeUnit.Minutes, sSince);
        if (sStage == 1 && m >= 5f) { // the picture goes black, with hammers and saws; at normal speed, or it would be over before it has begun
            try {
                Sims3.Gameplay.Gameflow.SetGameSpeed(Sims3.SimIFace.Gameflow.GameSpeed.Normal, Sims3.Gameplay.Gameflow.SetGameSpeedContext.Gameplay);
            } catch (Exception x) { Main.Oops("speed", x); }
            b[94] = 0;
            b[92] = b[92] + 1;
            sStage = 2;
            sSince = SimClock.CurrentTime();
        } else if (sStage == 2 && (b[93] == 2 || m >= 180f)) { // nobody sees it: everything is put right, here and in the whole neighbourhood
            try {
                Repair();
            } catch (Exception x) { Main.Oops("repair", x); }
            b[94] = 1;
            sStage = 3;
            sSince = SimClock.CurrentTime();
        } else if (sStage == 3 && (b[93] == 3 || b[93] == 0 || m >= 600f)) {
            sStage = 0;
            Done();
            Household h = Household.ActiveHousehold;
            int game = 0;
            try {
                game = Repairman.Instance.Cost();
            } catch (Exception) {} // his own fee is taken by the game when he leaves
            if (h != null) h.ModifyFamilyFunds(-Math.Max(0, Math.Min(h.FamilyFunds - game, Main.CrewCost - game)));
            Say("All done! The fallen tree is gone, your house is whole again, and the neighbours are repaired too. The bill is $" + Main.CrewCost + ".", true);
        }
    }
    static void Repair() {
        for (int i = 0; i < 12 && Trees > 0; i++) { // the trees at home, for good
            int had = Trees;
            Vector3 t = TreeAt;
            string what = TakeTree(t);
            if (what != null) Main.Oops("crew", new Exception(what));
            Tell(2, t);
            for (int k = 0; k < 400 && Trees >= had; k++) Simulator.Sleep(1);
            if (Trees >= had) break;
        }
        if (Roof) Tell(1, sPlace);
        foreach (GameObject w in Main.BrokenWindows(Home)) Main.Mend(w);
        Drips.Dry();
        Power.Back(true);
        Tell(3, sPlace);
    }
    static string TakeTree(Vector3 at) {
        Lot l = LotManager.GetLotAtPoint(at);
        if (l == null) return "no lot at the tree";
        GameObject best = null, any = null;
        float d = 1f, e = .6f * .6f;
        foreach (GameObject o in l.GetObjects<GameObject>()) {
            if (o == null || o is Sim || o.InInventory) continue;
            string n = o.GetType().FullName;
            Vector3 p = o.Position;
            float q = (p.x - at.x) * (p.x - at.x) + (p.z - at.z) * (p.z - at.z);
            bool plant = n.IndexOf("Flora") >= 0 || n.IndexOf("Tree") >= 0 || n.IndexOf("Gardening") >= 0;
            if (plant && q < d) {
                d = q;
                best = o;
            }
            if (!plant && q < e && n.IndexOf("Puddle") < 0 && n.IndexOf("Ash") < 0 && !(o is Windows)) {
                e = q;
                any = o;
            }
        }
        if (best == null) best = any;
        if (best == null) return "the tree was not found";
        best.Destroy();
        return null;
    }
    public static void Hush() { sAsked = true; }
    static bool sLook;
    static int Hour {
        get { return (int)SimClock.HoursPassedOfDay; }
    }
    public static bool Day {
        get {
            int h = Hour;
            return h >= 7 && h < 21;
        }
    }
    public static void LookAround() { // the storm is over.  By night nobody goes out: they look at it in the morning
        if (Home == null || !Damage) return;
        sAsked = true;
        sLook = true;
        if (!Day) Say("The storm has passed. It is too dark to see much. The damage has to wait until morning.", true);
        else
            Look();
    }
    // in the morning: as soon as somebody is up; from ten on they are got out of bed for it
    static void Look() {
        Lot l = Home;
        Household h = Household.ActiveHousehold;
        if (l == null || h == null) return;
        if (!Damage) {
            sLook = false;
            return;
        }
        if (!Day || Main.Storming() || Shelter.sOn) return;
        int n = 0, home = 0, up = 0;
        foreach (Sim s in h.Sims)
            if (s != null && s.LotCurrent == l && s.IsHuman && s.SimDescription.TeenOrAbove) {
                home++;
                if (!s.IsSleeping) up++;
            }
        if (home > 0 && up == 0) {
            if (Hour >= 10)
                foreach (Sim s in h.Sims)
                    if (s != null && s.LotCurrent == l && s.IsSleeping && s.SimDescription.TeenOrAbove) {
                        Shelter.Wake(s);
                        break;
                    }
            return;
        }
        sLook = false;
        Phones();
        Later(25f);
        foreach (Sim s in h.Sims) {
            if (s == null || s.LotCurrent != l || s.IsSleeping || !s.IsHuman || !s.SimDescription.TeenOrAbove || n >= 5) continue;
            try {
                if (s.InteractionQueue.Add(
                        SeeDamage.Singleton.CreateInstance(l, s, new InteractionPriority(InteractionPriorityLevel.UserDirected), true, true)))
                    n++;
            } catch (Exception x) { Main.Oops("look", x); }
        }
        Say("The storm has passed, and it is light enough to see the damage. A cleanup crew can take away the tree and repair your house and the " +
                "neighbourhood for $" + Main.CrewCost + ": click a Sim, or use a phone under Services.",
            true);
    }
    public static void Act(Sim s, string anim) {
        try {
            s.PlaySoloAnimation(anim, true);
        } catch (Exception x) { Main.Oops("animation", x); }
    }
}
public class SeeDamage : Interaction<Sim, Lot> {
    public static readonly InteractionDefinition Singleton = new Definition();
    [DoesntRequireTuning]
    public class Definition : InteractionDefinition<Sim, Lot, SeeDamage> {
        protected override string GetInteractionName(Sim a, Lot t, InteractionObjectPair iop) { return "Look at the Storm Damage"; }
        protected override bool Test(Sim a, Lot t, bool isAutonomous, ref GreyedOutTooltipCallback g) { return true; }
    }
    protected override bool Run() {
        if (!Crew.Damage) return false;
        Vector3 tree = Crew.TreeAt, roof = Crew.StruckAt;
        bool any = Crew.Trees > 0;
        if (any) {
            if (!Actor.RouteToPointRadialRange(tree, 3f, 9f)) return false;
            Actor.RouteTurnToFace(tree);
            Crew.Act(Actor, RandomUtil.CoinFlip() ? "a_react_watch_distressed_standing_x" : "a_react_annoyed_sigh_standing_x");
            if (Actor.HasExitReason(ExitReason.Default)) return true;
            Actor.RouteTurnToFace(roof);
            Crew.Act(Actor, RandomUtil.CoinFlip() ? "a_museum_pointHigh_x" : "a_idle_neutral_scratchHead_x");
            Crew.Minutes(RandomUtil.GetFloat(2f, 6f));
        }
        Crew.Act(Actor, RandomUtil.CoinFlip() ? "a_react_shrug1_standing_x" : "a_react_annoyed_sigh_standing_x");
        return true;
    }
}
public class CallCrew : Phone.Call {
    public static readonly InteractionDefinition Singleton = new Definition();
    [DoesntRequireTuning]
    public class Definition : CallDefinition<CallCrew> {
        public override string[] GetPath(bool isFemale) { return new string[] { Localization.LocalizeString("Gameplay/Objects/Electronics/Phone:Services") }; }
        protected override string GetInteractionName(Sim a, Phone t, InteractionObjectPair iop) { return "Storm Cleanup Crew ($" + Main.CrewCost + ")"; }
        protected override bool Test(Sim a, Phone t, bool isAutonomous, ref GreyedOutTooltipCallback g) {
            return !isAutonomous && Allowed(a, ref g) && base.Test(a, t, isAutonomous, ref g);
        }
        public static bool Allowed(Sim a, ref GreyedOutTooltipCallback g) {
            try {
                return Allowed2(a, ref g);
            } catch (Exception x) {
                Main.Oops("option", x);
                return false;
            }
        }
        static bool Allowed2(Sim a, ref GreyedOutTooltipCallback g) {
            if (a == null || a.Household == null || a.Household != Household.ActiveHousehold || !a.SimDescription.TeenOrAbove || !Crew.Damage) return false;
            if (Main.Storming() || Shelter.sOn) {
                g = InteractionInstance.CreateTooltipCallback("The cleanup crew comes once the storm is over.");
                return false;
            }
            if (!Crew.Day) {
                g = InteractionInstance.CreateTooltipCallback("The cleanup crew works by day. Call them in the morning.");
                return false;
            }
            if (Crew.Wanted) {
                g = InteractionInstance.CreateTooltipCallback("The cleanup crew is already on its way.");
                return false;
            }
            if (a.Household.FamilyFunds < Main.CrewCost) {
                g = InteractionInstance.CreateTooltipCallback("The cleanup crew costs $" + Main.CrewCost + ". That is more than your household has.");
                return false;
            }
            return true;
        }
    }
    protected override DialBehavior GetDialBehavior() { return DialBehavior.Pickup; }
    protected override ConversationBehavior OnCallConnected() {
        try {
            Crew.Order(Actor);
        } catch (Exception x) { Main.Oops("call", x); }
        return (ConversationBehavior)3; // as with the repairman
    }
    protected override void OnCallFinished() {
        if (Crew.Wanted && Actor.IsSelectable) Crew.Say("The cleanup crew is on its way.", true);
    }
}
// the same call, a click on the Sim away
public class CallFromSim : ImmediateInteraction<Sim, Sim> {
    public static readonly InteractionDefinition Singleton = new Definition();
    [DoesntRequireTuning]
    public class Definition : ImmediateInteractionDefinition<Sim, Sim, CallFromSim> {
        protected override string GetInteractionName(Sim a, Sim t, InteractionObjectPair iop) { return "Call the Storm Cleanup Crew ($" + Main.CrewCost + ")"; }
        protected override bool Test(Sim a, Sim t, bool isAutonomous, ref GreyedOutTooltipCallback g) {
            if (isAutonomous || a != t || !CallCrew.Definition.Allowed(a, ref g)) return false;
            if (Phone(a) == null) {
                g = InteractionInstance.CreateTooltipCallback("This Sim has no mobile phone.");
                return false;
            }
            return true;
        }
    }
    static PhoneCell Phone(Sim s) {
        if (s.Inventory != null)
            foreach (PhoneCell p in s.Inventory.FindAll<PhoneCell>(false)) return p;
        return null;
    }
    protected override bool Run() {
        PhoneCell p = Phone(Actor);
        if (p == null) return false;
        return Actor.InteractionQueue.Add(
            CallCrew.Singleton.CreateInstance(p, Actor, new InteractionPriority(InteractionPriorityLevel.UserDirected), false, true));
    }
}
public class CleanUp : Interaction<Sim, Lot> {
    public static readonly InteractionDefinition Singleton = new Definition();
    [DoesntRequireTuning]
    public class Definition : InteractionDefinition<Sim, Lot, CleanUp> {
        protected override string GetInteractionName(Sim a, Lot t, InteractionObjectPair iop) { return "Clean Up the Storm Damage"; }
        protected override bool Test(Sim a, Lot t, bool isAutonomous, ref GreyedOutTooltipCallback g) { return true; }
    }
    protected override bool Run() {
        if (!Crew.Damage) {
            Crew.Done();
            return true;
        }
        Crew.Hold(Actor);
        Vector3 tree = Crew.Trees > 0 ? Crew.TreeAt : Crew.Home.Position, struck = Crew.Trees > 0 ? Crew.StruckAt : tree;
        if (!Actor.RouteToPointRadialRange(tree, 2f, 6f)) Actor.RouteToPointRadialRange(tree, 4f, 14f);
        Crew.Begin();
        Actor.RouteTurnToFace(tree);
        Crew.Say("\"Wow, that storm hit you hard! Leave it to us. We fix your place, and the whole neighbourhood while we are at it!\"", true);
        Crew.Act(Actor, "a_idle_neutral_scratchHead_x");
        while (Crew.sStage > 0) Work();
        Crew.Act(Actor, "a_react_waveA_standing_x");
        return true;
    }
    void Work() {
        Crew.Hold(Actor);
        Crew.Act(Actor, "a2o_object_genericSwipe_x");
        Crew.Minutes(.5f);
    }
}
}
