// Plants & Grass and Storms & Tornadoes (World): the two features' settings and rows. What they do is in features/living_world.cpp;
// their pages and notes are in apex_gui.cpp. Every setting is read once a frame, so nothing is reinstalled when one changes.
//
// Part of Apex Radiance. Credits: @loinyx
#include "patch_base.h"
#include "living_world_patch.h"
#include "living_world.h"
#include "apex_version.h"
#include "imgui.h"
#include "ui/i18n.h"
#include "ui/widgets.h"

using namespace LivingWorld;

namespace {

ApexUi::SliderOptions Unit(const char* unit, const char* tooltip, float def) { return {.format = "%.0f", .unit = unit, .tooltip = tooltip, .defaultValue = def}; }

class PlantsPatch : public ApexPatch {
  public:
    PlantsPatch() : ApexPatch(kPlantsName, nullptr) {
        PlantSettings& p = Plants();
        const PlantSettings d;
        RegisterBoolSetting(&p.models, "models", d.models, "Modelled plants in place of the game's flat leaves; off, the game's leaves only stop turning to the camera");
        RegisterEnumSetting(&p.detail, "detail", d.detail, "Detail of the modelled plants", {"Low", "Medium", "High"});
        RegisterFloatSetting(&p.breeze, "breeze", SettingWidget::Slider, d.breeze, 0.0f, 3.0f, "How much plants and grass sway; 0 = still");
        RegisterFloatSetting(&p.fullDetail, "fullDetailDistance", SettingWidget::Slider, d.fullDetail, 0.5f, 4.0f, "How far away plants keep their full detail");
        RegisterIntSetting(&p.layers, "leafLayers", d.layers, 1, 4, "Crossed leaf cards in each clump of a plant without a model");
        RegisterBoolSetting(&p.grass, "grass", d.grass, "Blades of grass on every lawn");
        RegisterFloatSetting(&p.grassHeight, "grassHeight", SettingWidget::Slider, d.grassHeight, 0.3f, 2.5f, "Height of the grass");
        RegisterFloatSetting(&p.grassDensity, "grassDensity", SettingWidget::Slider, d.grassDensity, 0.1f, 1.0f, "Number of blades");
        RegisterBoolSetting(&p.grassShade, "grassShade", d.grassShade, "Shade between the blades");
        RegisterBoolSetting(&p.paths, "wornPaths", d.paths, "Sims tread the grass down where they walk");
        RegisterFloatSetting(&p.pathTime, "pathTime", SettingWidget::Slider, d.pathTime, 0.1f, 5.0f, "How long trodden grass stays down");
    }

    bool Install() override {
        if (isEnabled) return true;
        lastError.clear();
        std::string why;
        if (!SwitchPlants(true, why)) return Fail(why);
        isEnabled = true;
        LOG_INFO("[LivingWorld] Plants & Grass installed");
        return true;
    }
    bool Uninstall() override {
        if (!isEnabled) return true;
        lastError.clear();
        std::string why;
        SwitchPlants(false, why);
        isEnabled = false;
        LOG_INFO("[LivingWorld] Plants & Grass uninstalled");
        return true;
    }
    void Update() override { pendingReinstall = false; }
    float GpuCostMs() const override { return GpuMs(); }

    void RenderGroup(int group) {
        SAFE_IMGUI_BEGIN();
        if (group == 0 ? PlantRows() : GrassRows()) NotifySettingChanged();
    }

    void RenderDeveloperUI() override {
        SAFE_IMGUI_BEGIN();
        ApexUi::MutedText(DiagText().c_str());
    }

  private:
    static bool PlantRows() {
        PlantSettings& p = Plants();
        const PlantSettings d;
        const bool all = ApexUi::FilterActive();
        bool changed = false;
        static constexpr const char* kDetails[] = {"Low", "Medium", "High"};
        changed |= ApexUi::SwitchRow("3D plants", &p.models, "Leaves and flowers with real shapes; off keeps the game's flat ones", d.models);
        ApexUi::BeginNeeds(p.models || all, "3D plants");
        changed |= ApexUi::SegmentedRow("Plant detail", "How finely plants are shaped; Low is lighter on your PC", "##PlantDetail", &p.detail, kDetails, 3, nullptr, nullptr, d.detail);
        ApexUi::EndGreyed();
        changed |= ApexUi::SliderPercent("Breeze", &p.breeze, 0.0f, 3.0f, "How much plants and grass sway; 0% is off", d.breeze);
        if (ApexUi::BeginAdvanced("Advanced##Plants")) {
            ApexUi::BeginNeeds(p.models || all, "3D plants");
            changed |= ApexUi::Slider("Full detail distance", &p.fullDetail, 0.5f, 4.0f,
                                      {.format = "%.0f%%", .displayScale = 100.0f / d.fullDetail, .tooltip = "How far away plants keep all their leaves", .defaultValue = d.fullDetail});
            ApexUi::EndGreyed();
            float layers = static_cast<float>(p.layers);
            if (ApexUi::Slider("Leaf layers", &layers, 1.0f, 4.0f, {.format = "%.0f", .tooltip = "How full plants without a 3D shape look", .defaultValue = static_cast<float>(d.layers)})) {
                p.layers = static_cast<int>(layers + 0.5f);
                changed = true;
            }
            ApexUi::EndAdvanced();
        }
        return changed;
    }
    static bool GrassRows() {
        PlantSettings& p = Plants();
        const PlantSettings d;
        const bool all = ApexUi::FilterActive();
        bool changed = false;
        changed |= ApexUi::SwitchRow("3D grass", &p.grass, "Blades of grass on every lawn, in the lawn's own color", d.grass);
        ApexUi::BeginNeeds(p.grass || all, "3D grass");
        changed |= ApexUi::SliderPercent("Grass height", &p.grassHeight, 0.3f, 2.5f, "How tall the blades grow", d.grassHeight);
        changed |= ApexUi::SliderPercent("Grass density", &p.grassDensity, 0.1f, 1.0f, "How many blades grow; fewer are lighter on your PC", d.grassDensity);
        if (ApexUi::BeginAdvanced("Advanced##Grass")) {
            changed |= ApexUi::SwitchRow("Shade in the grass", &p.grassShade, "Darker near the ground, between the blades", d.grassShade);
            changed |= ApexUi::SwitchRow("Worn paths", &p.paths, "Sims tread the grass down where they walk", d.paths);
            ApexUi::BeginNeeds(p.paths || all, "Worn paths");
            changed |= ApexUi::SliderPercent("Path recovery time", &p.pathTime, 0.1f, 5.0f, "How long trodden grass takes to stand up again", d.pathTime);
            ApexUi::EndGreyed();
            ApexUi::EndAdvanced();
        }
        ApexUi::EndGreyed();
        return changed;
    }
};

class StormsPatch : public ApexPatch {
  public:
    StormsPatch() : ApexPatch(kStormsName, nullptr) {
        StormSettings& s = Storms();
        const StormSettings d;
        RegisterFloatSetting(&s.wind, "stormWind", SettingWidget::Slider, d.wind, 0.0f, 2.0f, "How hard a storm blows plants and rain about; 0 = calm");
        RegisterBoolSetting(&s.puddles, "puddles", d.puddles, "Rain water in the low spots of the ground, in place of the game's round patches");
        RegisterFloatSetting(&s.leaves, "flyingLeaves", SettingWidget::Slider, d.leaves, 0.0f, 3.0f, "Leaves blown past in a storm; 0 = none");
        RegisterFloatSetting(&s.branches, "brokenBranches", SettingWidget::Slider, d.branches, 0.0f, 3.0f, "Branches that fall from trees in a storm; 0 = none");
        RegisterFloatSetting(&s.branchMinutes, "branchMinutes", SettingWidget::Slider, d.branchMinutes, 0.5f, 30.0f, "Real minutes a fallen branch stays after the rain");
        RegisterFloatSetting(&s.volume, "volume", SettingWidget::Slider, d.volume, 0.0f, 1.0f, "Volume of falling trees, the siren and the tornado");
        RegisterBoolSetting(&s.tornado, "tornadoes", d.tornado, "A tornado can come with heavy rain");
        RegisterFloatSetting(&s.chance, "tornadoChance", SettingWidget::Slider, d.chance, 0.0f, 100.0f, "Chance of a tornado in each heavy rain, in percent");
        RegisterFloatSetting(&s.tornadoWind, "tornadoWind", SettingWidget::Slider, d.tornadoWind, 0.0f, 2.0f, "How hard a tornado bends plants and grass");
        RegisterFloatSetting(&s.tornadoSize, "tornadoSize", SettingWidget::Slider, d.tornadoSize, 0.5f, 2.0f, "Width of the funnel and its dust");
        RegisterFloatSetting(&s.tornadoSpeed, "tornadoSpeed", SettingWidget::Slider, d.tornadoSpeed, 3.0f, 14.0f, "Speed of the tornado over the ground, in metres a second");
        RegisterFloatSetting(&s.debris, "flyingDebris", SettingWidget::Slider, d.debris, 0.0f, 2.0f, "Boards, shingles and leaves in the funnel; 0 = none");
        RegisterFloatSetting(&s.siren, "sirenSeconds", SettingWidget::Slider, d.siren, 5.0f, 60.0f, "Real seconds of siren before a tornado comes down");
        RegisterIntSetting(&s.days, "daysBetween", d.days, 0, 56, "Days of the game before another tornado can come");
        RegisterBoolSetting(&s.fallenTrees, "fallingTrees", d.fallenTrees, "A tornado tears trees out of the ground");
        RegisterBoolSetting(&s.houseDamage, "houseDamage", d.houseDamage, "A tornado strips shingles and siding from houses");
        RegisterFloatSetting(&s.litter, "litter", SettingWidget::Slider, d.litter, 0.0f, 2.0f, "What a tornado leaves on the ground; 0 = nothing");
        RegisterBoolSetting(&s.reactions, "simsReact", d.reactions, "Sims take cover and get moodlets (storm script)");
        RegisterBoolSetting(&s.lightning, "lightningFlicker", d.lightning, "Lightning close by makes the lights flicker (storm script)");
        RegisterBoolSetting(&s.powerCut, "powerCut", d.powerCut, "A tornado cuts the power (storm script)");
        RegisterIntSetting(&s.crewCost, "crewCost", d.crewCost, 0, 10000, "Price of the cleanup crew, in simoleons (storm script)");
        RegisterBoolSetting(&s.clearRain, "clearRain", d.clearRain, "Rain and hail bring no fog (storm script)");
        RegisterBoolSetting(&s.cameraShake, "cameraShake", d.cameraShake, "The camera shakes when a tree strikes the ground (storm script)");
    }

    bool Install() override {
        if (isEnabled) return true;
        lastError.clear();
        SwitchStorms(true);
        isEnabled = true;
        LOG_INFO("[LivingWorld] Storms & Tornadoes installed");
        return true;
    }
    bool Uninstall() override {
        if (!isEnabled) return true;
        lastError.clear();
        SwitchStorms(false);
        isEnabled = false;
        LOG_INFO("[LivingWorld] Storms & Tornadoes uninstalled");
        return true;
    }
    void Update() override { pendingReinstall = false; }

    void RenderGroup(int group) {
        SAFE_IMGUI_BEGIN();
        StormSettings& s = Storms();
        const StormSettings d;
        const bool all = ApexUi::FilterActive();
        bool changed = false;
        switch (group) {
        case 0:
            changed |= ApexUi::SliderPercent("Storm wind", &s.wind, 0.0f, 2.0f, "How hard plants and rain are blown about; 0% is off", d.wind);
            changed |= ApexUi::SwitchRow("Real puddles", &s.puddles, "Rain water gathers in the low spots of the ground", d.puddles);
            changed |= ApexUi::SliderPercent("Flying leaves", &s.leaves, 0.0f, 3.0f, "Leaves the storm blows past the camera; 0% is off", d.leaves);
            changed |= ApexUi::SliderPercent("Broken branches", &s.branches, 0.0f, 3.0f, "How often strong gusts bring one down; 0% is off", d.branches);
            changed |= ApexUi::SliderPercent("Storm volume", &s.volume, 0.0f, 1.0f, "How loud falling trees, the siren and the tornado are; 0% is off", d.volume);
            if (ApexUi::BeginAdvanced("Advanced##Storms")) {
                ApexUi::BeginNeeds(s.branches > 0.0f || all, "Broken branches");
                changed |= ApexUi::Slider("Branches stay", &s.branchMinutes, 0.5f, 30.0f, {.format = "%.1f", .unit = "{} min", .tooltip = "Real minutes until fallen ones disappear after the rain", .defaultValue = d.branchMinutes});
                ApexUi::EndGreyed();
                ApexUi::EndAdvanced();
            }
            break;
        case 1:
            changed |= ApexUi::SwitchRow("Tornadoes", &s.tornado, "Now and then, heavy rain brings one after a siren", d.tornado);
            ApexUi::BeginNeeds(s.tornado || all, "Tornadoes");
            changed |= ApexUi::Slider("Chance of a tornado", &s.chance, 0.0f, 100.0f, {.format = "%.0f%%", .tooltip = "How likely each heavy rain is to bring one", .defaultValue = d.chance});
            changed |= ApexUi::SliderPercent("Tornado wind", &s.tornadoWind, 0.0f, 2.0f, "How hard plants and grass bend while it passes", d.tornadoWind);
            CallRow();
            if (ApexUi::BeginAdvanced("Advanced##Tornadoes")) {
                changed |= ApexUi::SliderPercent("Tornado size", &s.tornadoSize, 0.5f, 2.0f, "How wide the funnel and its dust are", d.tornadoSize);
                changed |= ApexUi::Slider("Tornado speed", &s.tornadoSpeed, 3.0f, 14.0f, {.format = "%.0f%%", .displayScale = 100.0f / d.tornadoSpeed, .tooltip = "How fast the funnel crosses the neighborhood", .defaultValue = d.tornadoSpeed});
                changed |= ApexUi::SliderPercent("Flying debris", &s.debris, 0.0f, 2.0f, "Boards, shingles and leaves in the funnel; 0% is off", d.debris);
                changed |= ApexUi::Slider("Siren before it lands", &s.siren, 5.0f, 60.0f, {.format = "%.0f", .unit = "{} s", .tooltip = "Real seconds your Sims have to take cover", .defaultValue = d.siren});
                changed |= Whole("Days between tornadoes", &s.days, 0, 56, Unit(nullptr, "Days of the game before another one can come", static_cast<float>(d.days)));
                ApexUi::EndAdvanced();
            }
            ApexUi::EndGreyed();
            break;
        case 2:
            changed |= ApexUi::SwitchRow("Falling trees", &s.fallenTrees, "A tornado tears trees out of the ground", d.fallenTrees);
            changed |= ApexUi::SwitchRow("Damaged houses", &s.houseDamage, "Roofs lose shingles and walls lose siding", d.houseDamage);
            changed |= ApexUi::SliderPercent("Debris on the ground", &s.litter, 0.0f, 2.0f, "How much a tornado leaves lying about; 0% is off", d.litter);
            RepairRow();
            break;
        default: {
            const Script script = ScriptState();
            ScriptRow(script);
            ApexUi::BeginGreyed(script != Script::Running && script != Script::Ready && !all, I18n::Tr("Add the storm script first"));
            changed |= ApexUi::SwitchRow("Sims react to tornadoes", &s.reactions, "They hide indoors and get a moodlet; brave Sims enjoy it", d.reactions);
            changed |= ApexUi::SwitchRow("Lightning flickers the lights", &s.lightning, "TVs turn off too, and at times the power goes out", d.lightning);
            changed |= ApexUi::SwitchRow("Tornadoes cut the power", &s.powerCut, "It comes back after the cleanup, or some hours later", d.powerCut);
            changed |= Whole("Cleanup crew price", &s.crewCost, 0, 10000, Unit("\xC2\xA7{}", "What your household pays to have all damage put right", static_cast<float>(d.crewCost)), 50);
            if (ApexUi::BeginAdvanced("Advanced##Script")) {
                changed |= ApexUi::SwitchRow("Clear air in rain", &s.clearRain, "Rain and hail bring no fog", d.clearRain);
                changed |= ApexUi::SwitchRow("Camera shake", &s.cameraShake, "Felt when a tree strikes the ground", d.cameraShake);
                ApexUi::EndAdvanced();
            }
            ApexUi::EndGreyed();
        }
        }
        if (changed) NotifySettingChanged();
    }

  private:
    // A whole number on a slider
    static bool Whole(const char* label, int* v, int min, int max, const ApexUi::SliderOptions& o, int step = 1) {
        float value = static_cast<float>(*v);
        if (!ApexUi::Slider(label, &value, static_cast<float>(min), static_cast<float>(max), o)) return false;
        *v = (static_cast<int>(value) + step / 2) / step * step;
        return true;
    }

    static void CallRow() {
        const Call call = TornadoCall();
        const char* const text = call == Call::Waiting ? "Cancel" : "Call a tornado";
        const char* const what = call == Call::Here ? "One is here now" : call == Call::Waiting ? "One comes with the next heavy rain" : "Brings one with the next heavy rain, whatever the chance";
        if (!ApexUi::BeginControlRow("Next tornado", what, ApexUi::ButtonWidth(text, true))) return;
        ApexUi::BeginGreyed(call == Call::Here, I18n::Tr("One is here now"));
        if (ApexUi::IconTextButton(text, call == Call::Waiting ? ApexUi::IconId::X : ApexUi::IconId::CirclePlay)) CallTornado(call == Call::None);
        ApexUi::EndGreyed();
        ApexUi::EndControlRow();
    }
    static void RepairRow() {
        if (!ApexUi::BeginControlRow("Storm damage", "Stands fallen trees up again and mends every house at once", ApexUi::ButtonWidth("Repair all", true))) return;
        ApexUi::BeginGreyed(!Damaged(), I18n::Tr("Nothing is damaged"));
        if (ApexUi::IconTextButton("Repair all", ApexUi::IconId::Wrench)) {
            MendAll();
            ApexUi::ReportNotice(I18n::Tr("Storm damage repaired"));
        }
        ApexUi::EndGreyed();
        ApexUi::EndControlRow();
    }
    static void ScriptRow(Script script) {
        const char* const text = script == Script::Old ? "Update" : "Add to the game";
        const char* const what = script == Script::Running ? "Working in your game"
                                 : script == Script::Ready ? "Added; it starts working when a save is loaded after a restart"
                                                           : "Saved in the game's Mods folder; restart the game after adding it";
        const bool button = script == Script::Missing || script == Script::Old || script == Script::NoFolder;
        if (!ApexUi::BeginControlRow("Storm script", what, button ? ApexUi::ButtonWidth(text, true) : 0.0f)) return;
        if (button) {
            ApexUi::BeginGreyed(script == Script::NoFolder, I18n::Tr("The game has no Mods folder yet"));
            if (ApexUi::IconTextButton(text, ApexUi::IconId::Download)) ApexUi::ReportNotice(I18n::Tr(InstallScript() ? "Storm script added; restart the game" : "Could not write to the Mods folder"));
            ApexUi::EndGreyed();
        }
        ApexUi::EndControlRow();
    }
};

} // namespace

void LivingWorld::DrawPlantsGroup(ApexPatch* patch, int group) { static_cast<PlantsPatch*>(patch)->RenderGroup(group); }
void LivingWorld::DrawStormsGroup(ApexPatch* patch, int group) { static_cast<StormsPatch*>(patch)->RenderGroup(group); }

APEX_REGISTER_FEATURE(PlantsPatch, {.displayName = "Plants & Grass",
                                    .description = "Trees, bushes and flowers get real 3D leaves that no longer turn with the camera, and lawns get blades of grass that sway in the breeze. "
                                                   "Plants keep the game's light and shadows. Part of " APEX_PRODUCT_NAME ". Credits: @loinyx",
                                    .category = "Graphics",
                                    .enabledByDefault = false,
                                    .supportedVersions = VERSION_ALL,
                                    .technicalDetails = {"Swaps the plants' leaf cards for models read from ApexRadiance_Plants.bin, by the picture on them",
                                                         "Draws the grass once a frame, after the ground, from a map of the lawns' height and color"}});
APEX_REGISTER_FEATURE(StormsPatch, {.displayName = "Storms & Tornadoes",
                                    .description = "Heavy rain comes with wind, puddles and broken branches, and now and then with a tornado that tears out trees and damages roofs. "
                                                   "Needs the Seasons expansion and Plants & Grass. Part of " APEX_PRODUCT_NAME ". Credits: @loinyx",
                                    .category = "Graphics",
                                    .enabledByDefault = false,
                                    .supportedVersions = VERSION_ALL,
                                    .technicalDetails = {"Reads how hard it rains from the game's own rain; nothing in the save is changed by the picture",
                                                         "The storm script (LoneCorp_StormDamage.package) does what the game itself has to do"}});
