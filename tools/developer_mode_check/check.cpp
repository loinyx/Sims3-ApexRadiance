#include <cassert>
#include <cstdio>
#include <toml++/toml.hpp>
#include "apex_config.h"
#include "build_flavor.h"
#include "performance.h"
#include "looks.h"
#include "profile_under_test.h"
int main() {
 using namespace ApexConfig;
 assert(kPublicBuild); assert(!UiSettings{}.developerMode);
 static_assert(kPartDeveloper == 256); static_assert(kPartAmbientOcclusion == 128);
 toml::table profile;
 profile.insert("developer", toml::table{{"enabled",true},{"controls",toml::table{{"false_color",true}}}});
 profile.insert("patches",toml::table{{"EdgeSmoothing",toml::table{{"metodo",0}}}});
 profile.insert("shortcuts",toml::table{{"menu_key","Ctrl+Shift+F11"}});
 profile.insert("qol",toml::table{{"picture",toml::table{{"enabled",true}}}});
 const auto parts=ProfilePartsOf(profile);
 assert(parts==(kPartDeveloper|kPartEdgeSmoothing|kPartShortcuts|kPartColor));
 auto ordinary=profile;KeepProfileParts(ordinary,kPartEdgeSmoothing|kPartColor);
 assert(!ordinary.contains("developer"));assert(!ordinary.contains("shortcuts"));
 assert(ProfilePartsOf(ordinary)==(kPartEdgeSmoothing|kPartColor));
 auto advanced=profile;KeepProfileParts(advanced,kPartDeveloper);
 assert(advanced.contains("developer"));assert(!advanced.contains("qol"));
 assert(ProfilePartsOf(advanced)==kPartDeveloper);
 auto none=profile;KeepProfileParts(none,0);assert(ProfilePartsOf(none)==0);
 auto old=profile;old.erase("developer");assert(!(ProfilePartsOf(old)&kPartDeveloper));
 for(int i=0;i<kProfilePartCount;i++)assert((ProfilePartName(i)[0]!=0)==(i!=4));
 static_assert((kProfilePartsAll & 16)==0);
 profile.insert("display",toml::table{{"mode","fullscreen"},{"target_fps",160}});
 assert(ProfilePartsOf(profile)==parts);
 auto migrated=profile;KeepProfileParts(migrated,kProfilePartsAll);
 assert(!migrated.contains("display"));assert(ProfilePartsOf(migrated)==parts);
 toml::table displayOnly{{"display",toml::table{{"mode","window"}}}};
 assert(ProfilePartsOf(displayOnly)==0);
 toml::table sky{{"patches",toml::table{{"SkyLight",toml::table{{"enabled",true},{"style","builtin:etherealGlow"},{"deleting",toml::array{"mine"}}}},{"NightTerrainRelight",toml::table{{"luar",0.5}}}}}};
 static_assert(kPartSkyLight == 2048 && (kProfilePartsAll & kPartSkyLight));
 assert(ProfilePartsOf(sky)==(kPartSkyLight|kPartNightLights));
 {auto t=sky;KeepProfileParts(t,kPartNightLights);assert(!t["patches"]["SkyLight"].as_table() && t["patches"]["NightTerrainRelight"].as_table());}
 {auto t=sky;KeepProfileParts(t,kPartSkyLight);assert(t["patches"]["SkyLight"]["enabled"].value_or(false) && !t["patches"]["SkyLight"]["deleting"] && !t["patches"]["NightTerrainRelight"].as_table());}
 static_assert(kPartShadows == 4096 && (kProfilePartsAll & kPartShadows) && !(kPartsOptIn & kPartShadows));
 toml::table shadows{{"patches",toml::table{{"SunShadows",toml::table{{"enabled",true},{"reach","veryFar"}}},{"SkyLight",toml::table{{"enabled",true}}}}}};
 assert(ProfilePartsOf(shadows)==(kPartShadows|kPartSkyLight));
 {auto t=shadows;KeepProfileParts(t,kPartShadows);assert(t["patches"]["SunShadows"]["reach"].value_or(std::string())=="veryFar" && !t["patches"]["SkyLight"].as_table());}
 {auto t=shadows;KeepProfileParts(t,kPartSkyLight);assert(!t["patches"]["SunShadows"].as_table() && t["patches"]["SkyLight"].as_table());}
 kPublicBuild.store(false);assert(!kPublicBuild);kPublicBuild.store(true);assert(kPublicBuild);
 puts("PASS: default-off mode, legacy profile bits, developer-only/normal/empty profile filtering and atomic gate, Sky & Light and Shadows parts");
}
