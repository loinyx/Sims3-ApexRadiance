// Real package and profile persistence, isolated from the game's files.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <filesystem>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>
#include "profile_package.h"
#include "apex_config.h"
#include "apex_capture.h"
#include "looks.h"
#include "looks_preset.h"
#include "overview_restore.h"
#include "sky_style.h"
#include "sky_style_import.h"
#include "hook_guard.h"
#include "overlay.h"
#include "apex_log.h"
#include "apex_util.h"
#include "third_party/miniz/miniz.h"
namespace ApexLog { void Write(Level,const std::string&,const std::source_location&) noexcept {} }
std::wstring testRoot;
namespace ApexPaths {
const std::wstring& ApexDirectory() {return testRoot;}
bool EnsureApexDirectory() {std::filesystem::create_directories(testRoot);return true;}
}
// What the extracted code and features/sky_style_files.cpp call in the rest of the mod
namespace HookGuard { void Note(const char*) noexcept {} }
namespace CrashReport { void ThreadStart() {} }
namespace Overlay { HWND Window() {return nullptr;} }
namespace Looks { std::vector<std::string> NeededPacks() {return {"qUINT"};} }
namespace ApexCapture {
Settings Get() {return {};}
void ToToml(const Settings&,toml::table& root) {root.insert_or_assign("capture",toml::table{{"notes",true}});}
}
toml::table setup;          // the current setup's features and Color
ApexConfig::UiSettings ui;  // and its shortcuts
std::vector<std::string> kept; // what Turn off Apex keeps
namespace OverviewRestore { std::vector<std::string> Names(Scope) {return kept;} }
namespace ApexConfig {
void CaptureFeatureState(toml::table& out,bool) {out=setup;}
UiSettings GetUi() {return ui;}
float LastShoreReflection() {return .4f;}
}
int checks=0, failures=0;
void Check(bool ok,const char* what) {++checks;if(!ok){++failures;printf("FAIL %s\n",what);}}
bool Refuses(std::string_view bytes) {try {ProfilePackage::Read(bytes);return false;}catch(const std::exception&){return true;}}
// A ZIP as other tools write it: compressed, the names as given
struct ZipEntry {std::string name, bytes;};
std::string MakeZip(const std::vector<ZipEntry>& files, unsigned level=MZ_BEST_COMPRESSION) {
    mz_zip_archive z{}; void* data=nullptr; size_t size=0;
    bool ok=mz_zip_writer_init_heap(&z,0,0);
    for(const auto& f:files) ok=ok && mz_zip_writer_add_mem(&z,f.name.c_str(),f.bytes.data(),f.bytes.size(),level);
    ok=ok && mz_zip_writer_finalize_heap_archive(&z,&data,&size);
    std::string out(static_cast<const char*>(data),ok?size:0);
    mz_free(data); mz_zip_writer_end(&z); Check(ok,"test ZIP written"); return out;
}
// Where entry `index`'s local and central headers are
std::pair<size_t,size_t> Headers(const std::string& zip, int index) {
    size_t central=zip.find("PK\001\002"); for(int i=0;i<index;++i) central=zip.find("PK\001\002",central+4);
    return {ProfilePackage::Get(zip,central+42,4),central};
}
void SetMethod(std::string& zip, int index, char method) {const auto [local,central]=Headers(zip,index); zip[local+8]=method; zip[central+10]=method;}
void Damage(std::string& zip, int index) {const auto [local,central]=Headers(zip,index); zip[central+16]^=1; zip[local+14]^=1;} // its CRC
// A lighting mod: one Sky_ClearSky INI
std::string LightingMod() {
    const std::string ini="[SunColor1]\ntimeOfDay=0\nred=10\n[SunColor2]\ntimeOfDay=12\nred=200\n";
    const uint64_t name=SkyLight::Import::NameHash("Sky_ClearSky");
    std::string f(96,'\0'); f.replace(0,4,"DBPF");
    const uint32_t row[9]={0,SkyLight::Import::kIniType,0,uint32_t(name>>32),uint32_t(name),96,uint32_t(ini.size())|0x80000000u,uint32_t(ini.size()),0};
    const uint32_t count=1, size=sizeof row, pos=uint32_t(96+ini.size());
    std::memcpy(f.data()+36,&count,4); std::memcpy(f.data()+44,&size,4); std::memcpy(f.data()+64,&pos,4);
    f+=ini; f.append(reinterpret_cast<const char*>(row),sizeof row); return f;
}
void ForeignFiles() {
    using namespace ApexConfig;
    using Kind=ProfileImport::Kind;
    std::string error;
    const auto read=[&](const std::wstring& file,const std::string& bytes,ProfileImport& out,int choice=0) {
        error.clear(); Check(ApexUtil::WriteFileAtomic(testRoot+file,bytes,&error),"test file written");
        return ReadProfileImport(testRoot+file,out,&error,choice);
    };
    using Names=std::vector<std::string>;
    ProfileImport in; toml::table loaded; std::string stored;
    const std::string ini="Techniques=Vibrance@Vibrance.fx,Clarity@Clarity.fx\n[Vibrance.fx]\nVibrance=0.300000\n", mod=LightingMod();
    const std::string cinema="[meta]\nprofile='Cinema'\n[qol.picture]\nenabled=true\ncontrast=1.5\n";
    // files on their own
    Check(read(L"Vivid.ini",ini,in) && in.kind==Kind::ReShade && in.name=="Vivid" && in.lookName=="Vivid.ini" && in.lookBytes==ini && in.effects==2 && ProfilePartsOf(in.state)==kPartShaders,"ReShade preset read");
    Check(!read(L"Settings.ini","[Options]\nA=1\n",in) && error=="This file is not a ReShade preset","a settings file is refused");
    Check(read(L"Dusk.package",mod,in) && in.kind==Kind::Lighting && in.name=="Dusk" && in.skyName=="Dusk.apexsky" && ProfilePartsOf(in.state)==kPartSkyLight,"lighting mod read");
    const std::string sky=in.skyBytes;
    Check(!read(L"Bad.package","nothing",in) && error=="This file is not a Sims 3 package","a file that is not a package is refused");
    Check(read(L"Dawn.apexsky",sky,in) && in.kind==Kind::Lighting && in.skyName=="Dawn.apexsky" && in.skyBytes==sky,"sky style read");
    Check(!read(L"Broken.apexsky","format='x'",in) && error=="This file is not a sky style","another .apexsky is refused");
    // installed files of the same name
    Check(read(L"Dawn.apexsky",sky,in) && !ProfileImportFileDiffers(in,kPartSkyLight),"no installed style: no difference");
    Check(SaveImportedProfile("Dawn",in,kPartSkyLight,"sun",&error) && ReadProfile("Dawn",loaded,&error) && loaded["patches"]["SkyLight"]["style"].value_or(std::string())=="file:Dawn.apexsky","sky style stored");
    Check(!ProfileImportFileDiffers(in,kPartSkyLight),"the same style: no difference");
    in.skyBytes+="# new version\n"; Check(ProfileImportFileDiffers(in,kPartSkyLight),"a larger new version of the style differs");
    in.skyBytes=sky; in.skyBytes.back()^=1; Check(ProfileImportFileDiffers(in,kPartSkyLight),"a new version of the same size differs");
    Check(!ProfileImportFileDiffers(in,kPartShaders) && !ProfileImportFileDiffers(in,kPartColor) && !ProfileImportFileDiffers(in,kPartDepthBlur),"parts without a file");
    Check(read(L"Vivid.ini",ini,in) && !ProfileImportFileDiffers(in,kPartShaders) && SaveImportedProfile("Vivid",in,kPartShaders,"look",&error) && !ProfileImportFileDiffers(in,kPartShaders),"the same look: no difference");
    in.lookBytes=ini.substr(0,20); Check(ProfileImportFileDiffers(in,kPartShaders),"a smaller new version of the look differs");
    ProfileImport lutImport; lutImport.lutName="Film.cube"; lutImport.lutBytes="x"; Check(ProfileImportFileDiffers(lutImport,kPartColor),"another LUT of that name differs");
    lutImport.lutName="../Film.cube"; Check(!ProfileImportFileDiffers(lutImport,kPartColor),"an unsafe LUT name is not looked up");
    // a ZIP of everything that can be opened
    const auto apexZip=ProfilePackage::Write({{"profile.toml",cinema+"[qol.picture.filters]\nlut_file='Tone.cube'\n"},{"LUTs/Tone.cube","LUT"}});
    const auto mixed=MakeZip({{"readme.txt","hi"},{"Mod/settings.ini","[a]\nb=1\n"},{"Mod/other.toml","a=1\n"},{"Mod/bad.toml","= ["},{"Mod/Vivid.ini",ini},{"Mod/Dusk.package",mod},{"Dawn.apexsky",sky},{"Cinema.toml",cinema},{"Tone.zip",apexZip},{"Else.zip",MakeZip({{"a.txt","x"},{"b.txt","y"}})}});
    Check(read(L"mixed.zip",mixed,in) && in.choices==Names{"Vivid.ini","Dusk.package","Dawn.apexsky","Cinema.toml","Tone.zip"} && in.choice==0 && in.lookBytes==ini,"a ZIP lists what can be opened");
    Check(read(L"mixed.zip",mixed,in,1) && in.kind==Kind::Lighting && in.skyName=="Dusk.apexsky" && in.choice==1,"lighting mod in a ZIP");
    Check(read(L"mixed.zip",mixed,in,2) && in.skyBytes==sky,"sky style in a ZIP");
    Check(read(L"mixed.zip",mixed,in,3) && in.kind==Kind::Apex && in.name=="Cinema" && ProfilePartsOf(in.state)==kPartColor && in.choices.size()==5,"Apex .toml in a ZIP");
    Check(read(L"mixed.zip",mixed,in,4) && in.kind==Kind::Apex && in.lutName=="Tone.cube" && in.lutBytes=="LUT" && in.choice==4,"Apex .zip in a ZIP");
    Check(read(L"mixed.zip",mixed,in,99) && in.choice==4,"a choice past the end takes the last");
    Check(!read(L"none.zip",MakeZip({{"a.txt","x"},{"s.ini","[a]\nb=1\n"}}),in) && error=="This ZIP has no preset, ReShade preset or lighting mod","a ZIP with nothing to open");
    // Apex's own package: only an entry named exactly profile.toml, and compressed again
    Check(read(L"other.zip",MakeZip({{"My profile.toml",cinema},{"a.txt","x"}}),in) && in.name=="My profile" && in.choices==Names{"My profile.toml"},"a name ending in profile.toml is not Apex's package");
    Check(read(L"alone.zip",MakeZip({{"profile.toml",cinema}}),in) && ProfilePartsOf(in.state)==kPartColor,"a preset saved as profile.toml, zipped alone");
    const std::string tone=cinema+"[qol.picture.filters]\nlut_file='Tone.cube'\n";
    Check(read(L"repacked.zip",MakeZip({{"LUTs/",""},{"profile.toml",tone},{"LUTs/Tone.cube","LUT LUT LUT LUT"}}),in) && in.lutBytes=="LUT LUT LUT LUT" && in.choices.empty(),"package compressed again");
    Check(read(L"folder.zip",MakeZip({{"My preset/",""},{"My preset/profile.toml",tone},{"My preset/LUTs/Tone.cube","LUT"}}),in) && in.lutName=="Tone.cube" && in.lutBytes=="LUT" && in.choices.empty(),"package compressed again inside its folder");
    ApexUtil::WriteFileAtomic(testRoot+L"stored-folder.zip",ProfilePackage::Write({{"My preset/profile.toml",tone},{"My preset/LUTs/Tone.cube","LUT"}}),&error);
    Check(ApexConfig::ReadProfileImport(testRoot+L"stored-folder.zip",in,&error) && in.lutBytes=="LUT","package compressed again inside its folder, without compression");
    Check(read(L"folder-more.zip",MakeZip({{"My preset/profile.toml",cinema},{"My preset/preview.png","x"}}),in) && ProfilePartsOf(in.state)==kPartColor,"a folder with a preset and another file");
    Check(read(L"backslash.zip",MakeZip({{"profile.toml",tone},{"LUTs\\Tone.cube","LUT"}}),in) && in.lutName=="Tone.cube","package compressed again with backslashes");
    Check(!read(L"extra.zip",MakeZip({{"profile.toml",tone},{"LUTs/Tone.cube","LUT"},{"run.exe","x"}}),in) && error=="Invalid profile package","compressed again: unknown entry refused");
    Check(!read(L"travel.zip",MakeZip({{"profile.toml",tone},{"LUTs/../Tone.cube","LUT"}}),in) && error=="Invalid profile package","compressed again: unsafe path refused");
    Check(!read(L"twice.zip",MakeZip({{"profile.toml",tone},{"LUTs/Tone.cube","LUT"},{"LUTs/Tone.cube","LUT"}}),in) && error=="Duplicate profile package entry","compressed again: duplicate refused");
    {auto z=MakeZip({{"profile.toml",tone},{"LUTs/Tone.cube","LUT"}}); SetMethod(z,1,14); Check(!read(L"lzma.zip",z,in) && error=="Use the original ZIP exported by Apex Radiance","compressed again: unsupported method");}
    {auto z=MakeZip({{"profile.toml",tone},{"LUTs/Tone.cube","LUT"}}); Damage(z,1); Check(!read(L"crc.zip",z,in) && error=="This ZIP file is damaged","compressed again: damaged entry");}
    // damaged and unsupported entries are left out
    {auto z=MakeZip({{"Lost.ini",ini},{"Lzma.ini",ini},{"Good.ini",ini}}); Damage(z,0); SetMethod(z,1,14); Check(read(L"partly.zip",z,in) && in.choices==Names{"Good.ini"} && in.lookName=="Good.ini","a damaged entry leaves the others");}
    {auto z=MakeZip({{"Lost.ini",ini}}); Damage(z,0); Check(!read(L"lost.zip",z,in) && error=="This ZIP file is damaged","only a damaged entry");}
    {auto z=MakeZip({{"Dusk.package",mod},{"Vivid.ini",ini}}); Damage(z,0); Check(!read(L"chosen.zip",z,in) && error=="This ZIP file is damaged" && read(L"chosen.zip",z,in,1),"the chosen entry is damaged");}
    Check(!read(L"cut.zip",mixed.substr(0,mixed.size()/2),in) && error=="This ZIP file is damaged","a ZIP cut short");
    // the work done for one ZIP is bounded: 200 files opened, 64 MB unpacked
    {std::vector<ZipEntry> many; for(int i=0;i<300;++i) many.push_back({"s"+std::to_string(i)+".ini","[a]\nb=1\n"}); many.push_back({"Late.ini",ini}); many.push_back({"Dusk.package",mod});
     Check(read(L"many.zip",MakeZip(many),in) && in.choices==Names{"Dusk.package"},"at most 200 files opened while looking");}
    {std::vector<ZipEntry> big; const std::string blank(size_t(1)<<20,'\n'); for(int i=0;i<70;++i) big.push_back({"s"+std::to_string(i)+".ini",blank}); big.push_back({"Late.ini",blank.substr(ini.size())+ini}); big.push_back({"Dusk.package",mod});
     Check(read(L"big.zip",MakeZip(big),in) && in.choices==Names{"Dusk.package"},"at most 64 MB unpacked while looking");}
    // the same file name more than once
    Check(read(L"same.zip",MakeZip({{"Mod/Low/P.ini",ini},{"Mod/High/P.ini",ini+"; high\n"},{"P.ini",ini},{"Other.ini",ini}}),in,1) && in.choices==Names{"Mod / Low / P.ini","Mod / High / P.ini","P.ini","Other.ini"} && in.lookName=="P.ini" && in.lookBytes==ini+"; high\n","folders tell equal names apart");
    Check(read(L"twins.zip",MakeZip({{"a/P.ini",ini},{"a/P.ini",ini},{"a/P.ini",ini}}),in) && in.choices==Names{"a / P.ini","a / P.ini (2)","a / P.ini (3)"},"equal paths are numbered");
    // names in the OEM code page
    const std::string raw="Caf\x82";
    std::wstring wide(raw.size(),L'\0'); wide.resize(size_t(MultiByteToWideChar(CP_OEMCP,0,raw.data(),int(raw.size()),wide.data(),int(wide.size()))));
    const std::string cafe=ApexUtil::ToUtf8(wide);
    const auto oem=MakeZip({{raw+".ini",ini},{raw+".package",mod},{raw+".apexsky",sky}});
    Check(oem.find(raw+".ini")!=std::string::npos,"the ZIP holds the raw name");
    Check(read(L"oem.zip",oem,in) && in.choices==Names{cafe+".ini",cafe+".package",cafe+".apexsky"} && in.lookName==cafe+".ini","OEM name converted");
    Check(SaveImportedProfile("Oem look",in,kPartShaders,"look",&error) && ReadProfile("Oem look",loaded,&error) && loaded["patches"]["Looks"]["preset"].value_or(std::string())=="looks:"+cafe+".ini" && std::filesystem::exists(testRoot+L"Looks\\"+ApexUtil::ToWide(cafe)+L".ini"),"OEM look preset reads back");
    Check(read(L"oem.zip",oem,in,1) && in.name==cafe && in.skyName==cafe+".apexsky" && SaveImportedProfile("Oem sky",in,kPartSkyLight,"sun",&error) && ReadProfile("Oem sky",loaded,&error),"OEM lighting mod");
    Check(read(L"utf8.zip",MakeZip({{"Caf\xC3\xA9.ini",ini}}),in) && in.lookName=="Caf\xC3\xA9.ini","UTF-8 name kept");
}
void Names() {
    using namespace ApexConfig;
    std::string error; toml::table t;
    const std::string long64(64,'a');
    Check(SanitizeProfileName(" T\xD1\x91plyj  /\\:*?\"<>|.#% ")=="T\xD1\x91plyj","letters of any script stay, what a file name cannot have goes");
    Check(SanitizeProfileName(long64+"b")==long64,"64 bytes at most");
    Check(SanitizeProfileName(std::string(63,'a')+"\xD1\x91")==std::string(63,'a'),"a name is never cut inside a letter");
    const std::string name="\xD0\xA2\xD1\x91\xD0\xBF\xD0\xBB\xD0\xBE"; // Cyrillic
    const auto listed=[&](const std::string& n){const auto all=ListProfiles();return std::find(all.begin(),all.end(),n)!=all.end();};
    Check(EnsureProfilesDirectory() && ApexUtil::WriteFileAtomic(testRoot+L"Profiles\\"+ApexUtil::ToWide(name)+L".toml","[qol.picture]\nenabled=true\n",&error) && listed(name) && ReadProfile(name,t,&error),"a preset with a Cyrillic name is listed and read");
    const std::string lower="\xD1\x82\xD1\x91\xD0\xBF\xD0\xBB\xD0\xBE";
    Check(SameProfileName(name,lower) && !SameProfileName(name,"T"),"upper and lower case are one name in any script");
    Check(DeleteProfile(name,&error) && !listed(name),"and is deleted");
    // Turn off Apex: the setup saved and compared is the one it keeps
    setup=toml::parse("[qol.picture]\nenabled=false\n[patches.DepthBlur]\nenabled=false\n[patches.EdgeSmoothing]\nenabled=false\n[patches.NightTerrainRelight]\nenabled=false\nreflexoNoLago=0.0\n");
    kept={"#shore","#picture","DepthBlur","NightTerrainRelight","NotHere"};
    CaptureProfileState(t);
    Check(t["qol"]["picture"]["enabled"].value_or(false) && t["patches"]["DepthBlur"]["enabled"].value_or(false) && t["patches"]["NightTerrainRelight"]["enabled"].value_or(false) &&
          std::fabs(t["patches"]["NightTerrainRelight"]["reflexoNoLago"].value_or(0.0)-.4)<1e-6,"while Apex is off, what it keeps counts as on");
    Check(!t["patches"]["EdgeSmoothing"]["enabled"].value_or(true) && !t["patches"].as_table()->contains("NotHere"),"and what was off stays off");
    kept.clear();
}
void RenameAndUpdate() {
    using namespace ApexConfig;
    std::string error; toml::table t;
    const auto file=[](const char* name) {return testRoot+L"Profiles\\"+ApexUtil::ToWide(name)+L".toml";};
    const auto put=[&](const char* name,const std::string& text) {EnsureProfilesDirectory(); Check(ApexUtil::WriteFileAtomic(file(name),text,&error),"test preset written");};
    const auto names=ListProfiles().size();
    const auto listed=[](const char* name) {const auto all=ListProfiles(); return std::count(all.begin(),all.end(),name)==1;};
    // the file open in another program that does not share deletion: it can be read, not renamed or deleted
    const auto hold=[&](const char* name) {return CreateFileW(file(name).c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr);};
    const std::string text="[meta]\nprofile='Mine'\nicon='sun'\nkeep=1\n[qol.picture]\ncontrast=1.5\n";
    put("Mine",text); put("Taken",text);
    Check(RenameProfile("Mine","Yours","moon",&error) && !ProfileExists("Mine") && ReadProfile("Yours",t,&error) && t["meta"]["profile"].value_or(std::string())=="Yours" && t["meta"]["icon"].value_or(std::string())=="moon" &&
          t["meta"]["keep"].value_or(0)==1 && t["qol"]["picture"]["contrast"].value_or(0.0)==1.5,"rename keeps the values");
    Check(!RenameProfile("Yours","Taken","moon",&error) && !RenameProfile("Yours","tAKEN","moon",&error) && error=="the name is taken or cannot be used" && ProfileExists("Yours"),"a taken name is refused");
    Check(!RenameProfile("Yours","..","moon",&error) && !RenameProfile("Missing","New","moon",&error) && !ProfileExists("New"),"an unusable name and a missing preset");
    Check(RenameProfile("Yours","YOURS","moon",&error) && ReadProfile("YOURS",t,&error) && t["meta"]["profile"].value_or(std::string())=="YOURS","only the case changes");
    Check(listed("YOURS") && !listed("Yours"),"the file takes the new spelling");
    Check(RenameProfile("YOURS","YOURS","star",&error) && ReadProfile("YOURS",t,&error) && t["meta"]["icon"].value_or(std::string())=="star","only the icon changes");
    std::string before,after; ApexUtil::ReadFileBytes(file("YOURS"),before);
    HANDLE h=hold("YOURS"); Check(h!=INVALID_HANDLE_VALUE,"preset held open");
    Check(!RenameProfile("YOURS","New","sun",&error) && error=="the file could not be renamed" && !ProfileExists("New"),"a rename that cannot remove the old file leaves no second preset");
    Check(!RenameProfile("YOURS","yours","sun",&error) && error=="the file could not be renamed","a case change that fails is reported");
    Check(listed("YOURS"),"and the old spelling stays");
    CloseHandle(h); ApexUtil::ReadFileBytes(file("YOURS"),after); Check(before==after && ListProfiles().size()==names+2,"a failed rename changes nothing");

    // UpdateProfile: the parts named take the current setup, the others keep theirs
    const std::string old="[meta]\nicon='sun'\nkeep=1\n[qol.picture]\ncontrast=1.5\n[patches.NightTerrainRelight]\nenabled=false\ngone=1\nlampLightingMode=1\n[patches.DepthBlur]\nenabled=false\n[shortcuts]\nmenu_key='F1'\n[developer]\nenabled=true\n";
    setup=toml::parse("[qol.picture]\ncontrast=2.0\n[patches.NightTerrainRelight]\nenabled=true\nlampLightingMode=2\n[patches.DepthBlur]\nenabled=true\n[patches.Looks]\npreset='apex:Soft'\n");
    ui.compareKey={VK_F5,false,false,false}; ui.recorderKey.vk=0;
    const auto contrast=[&] {return t["qol"]["picture"]["contrast"].value_or(0.0);};
    const auto night=[&] {return t["patches"]["NightTerrainRelight"];};
    put("Up",old);
    Check(UpdateProfile("Up",kPartColor,"moon",&error) && ReadProfile("Up",t,&error) && contrast()==2.0 && !night()["enabled"].value_or(true) && night()["lampLightingMode"].value_or(0)==1 && !t["patches"]["DepthBlur"]["enabled"].value_or(true) &&
          !t["patches"]["Looks"] && t["shortcuts"]["menu_key"].value_or(std::string())=="F1" && t["developer"].as_table() && !t.contains("capture"),"Color updated alone");
    Check(t["meta"]["icon"].value_or(std::string())=="moon" && t["meta"]["profile"].value_or(std::string())=="Up" && t["meta"]["keep"].value_or(0)==1,"update writes the icon and keeps the rest of meta");
    put("Up",old);
    Check(UpdateProfile("Up",kPartNightLights,"sun",&error) && ReadProfile("Up",t,&error) && night()["enabled"].value_or(false) && !night()["gone"] && night()["lampLightingMode"].value_or(0)==1 && contrast()==1.5,"Lighting updated, Performance's lamp mode kept");
    put("Up",old);
    Check(UpdateProfile("Up",kPartPerformance,"sun",&error) && ReadProfile("Up",t,&error) && !night()["enabled"].value_or(true) && night()["gone"].value_or(0)==1 && night()["lampLightingMode"].value_or(0)==2,"Performance updated, Lighting kept");
    put("Up",old);
    Check(UpdateProfile("Up",kProfilePartsAll,"sun",&error) && ReadProfile("Up",t,&error) && contrast()==2.0 && night()["lampLightingMode"].value_or(0)==2 && !night()["gone"] && t["patches"]["Looks"]["packs"].as_array() && t["capture"].as_table() && t["developer"]["enabled"].value_or(false),"every part updated, one this build does not capture kept");
    // Shadows: a part of its own; a preset saved before it has no table, and leaves them as they are
    setup["patches"].as_table()->insert_or_assign("SunShadows",toml::table{{"enabled",true},{"reach","veryFar"},{"shadowLength",1.5}});
    const auto shadows=[&] {return t["patches"]["SunShadows"];};
    Check(ReadProfile("Up",t,&error) && !(ProfilePartsOf(t)&kPartShadows) && UpdateProfile("Up",ProfilePartsOf(t),"sun",&error) && ReadProfile("Up",t,&error) && !shadows(),"an older preset updated with its own parts stays without Shadows");
    Check(SaveProfile("Shade",kPartShadows,&error) && ReadProfile("Shade",t,&error) && ProfilePartsOf(t)==kPartShadows && shadows()["enabled"].value_or(false) && shadows()["reach"].value_or(std::string())=="veryFar" && shadows()["shadowLength"].value_or(0.0)==1.5,"Shadows saved alone");
    ProfileImport shared; Check(ExportProfileFile(testRoot+L"shade.toml",t,&error) && ReadProfileImport(testRoot+L"shade.toml",shared,&error) && shared.state["patches"]["SunShadows"]==t["patches"]["SunShadows"] &&
          SaveImportedProfile("Shade 2",shared,kPartShadows,"sun",&error) && ReadProfile("Shade 2",t,&error) && shadows()["reach"].value_or(std::string())=="veryFar","Shadows shared and imported");
    setup["patches"]["SunShadows"].as_table()->insert_or_assign("reach","far");
    Check(UpdateProfile("Shade",kPartShadows,"sun",&error) && ReadProfile("Shade",t,&error) && shadows()["reach"].value_or(std::string())=="far","Shadows updated");
    Check(SaveProfile("Shade",kProfilePartsAll&~kPartShadows,&error) && ReadProfile("Shade",t,&error) && !shadows() && t["patches"]["Looks"].as_table(),"Shadows left out");
    kept={"SunShadows"}; setup["patches"]["SunShadows"].as_table()->insert_or_assign("enabled",false);
    Check(SaveProfile("Shade",kPartShadows,&error) && ReadProfile("Shade",t,&error) && shadows()["enabled"].value_or(false),"while Apex is off, the Shadows it keeps are saved as on"); kept.clear();
    ReadProfile("Up",t,&error);
    const auto keys=t["shortcuts"];
    Check(keys["compare_key"].value_or(std::string())=="F5","a shortcut that is set");
    for(const char* key:{"refresh_key","probe_key","diagnostics_key","recorder_key","frame_capture_key"}) {KeyChord k; const auto v=keys[key].value<std::string>(); Check(v && v->empty() && !ParseKeyChord(*v,k),"an unset optional shortcut is written empty and reads as cleared");}
    Check(!UpdateProfile("Missing",kPartColor,"sun",&error) && !ProfileExists("Missing") && !UpdateProfile("../Up",kPartColor,"sun",&error) && error=="invalid name","update needs an existing preset");
    put("Up","= ["); Check(!UpdateProfile("Up",kPartColor,"sun",&error),"an unreadable preset is not overwritten");
    ApexUtil::ReadFileBytes(file("Up"),after); Check(after=="= [","the unreadable preset stays as it was");
}
int wmain(int argc,wchar_t** argv) {
    if(argc!=2) return 2;
    testRoot=std::wstring(argv[1])+L"\\run-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64())+L"\\";
    ApexPaths::EnsureApexDirectory();
    const std::string lut="TITLE \"Test\"\nLUT_3D_SIZE 2\n0 0 0\n1 0 0\n0 1 0\n1 1 0\n0 0 1\n1 0 1\n0 1 1\n1 1 1\n";
    const std::string preset="[meta]\nprofile='Cinema'\n[qol.picture]\nenabled=true\n[qol.picture.filters]\nlut=true\nlut_file='Film.cube'\nlut_amount=0.75\n";
    const auto zip=ProfilePackage::Write({{"profile.toml",preset},{"LUTs/Film.cube",lut}});
    const auto entries=ProfilePackage::Read(zip);
    Check(entries.size()==2 && entries[0].bytes==preset && entries[1].bytes==lut,"exact round trip");
    Check(ProfilePackage::Crc("123456789")==0xcbf43926,"standard CRC");
    for(size_t n=0;n<zip.size();++n) Check(Refuses(std::string_view(zip).substr(0,n)),"truncated archive refused");
    for(size_t n=0;n<zip.size();++n) {auto corrupt=zip;corrupt[n]^=1;try {auto decoded=ProfilePackage::Read(corrupt);Check(decoded[0].bytes==preset && decoded[1].bytes==lut,"changed payload never accepted");}catch(const std::exception&){++checks;}}
    for(const char* name:{"../bad","/bad","LUTs/../bad","LUTs//bad","C:/bad","LUTs\\bad"}) Check(!ProfilePackage::SafeName(name),"path traversal refused");
    std::mt19937 random(123);
    for(int i=0;i<3000;++i) {
        std::string value(size_t(random()%256),'\0');for(auto& c:value)c=char(random());
        const auto bytes=ProfilePackage::Write({{"profile.toml",value}});
        Check(ProfilePackage::Read(bytes)[0].bytes==value,"binary payload exact");
    }
    std::string error;
    Check(ApexUtil::WriteFileAtomic(testRoot+L"shared.zip",zip,&error),"write package");
    ApexConfig::ProfileImport imported;
    Check(ApexConfig::ReadProfileImport(testRoot+L"shared.zip",imported,&error),"read package through production API");
    Check(ApexConfig::SaveImportedProfile("Cinema",imported,ApexConfig::kPartColor,"bookmark",&error),"import preset plus LUT");
    toml::table loaded;Check(ApexConfig::ReadProfile("Cinema",loaded,&error),"legacy profile reader");
    Check(loaded["qol"]["picture"]["filters"]["lut_amount"].value_or(0.0)==.75,"settings retained");
    Check(ApexConfig::SaveImportedProfile("Cinema 2",imported,ApexConfig::kPartColor,"bookmark",&error),"identical LUT reuse");
    Check(!std::filesystem::exists(testRoot+L"LUTs\\Film-1.cube"),"identical LUT not duplicated");
    auto different=imported;different.lutBytes+="# Different\n";
    Check(ApexConfig::SaveImportedProfile("Cinema 3",different,ApexConfig::kPartColor,"bookmark",&error),"collision import");
    Check(ApexConfig::ReadProfile("Cinema 3",loaded,&error) && loaded["qol"]["picture"]["filters"]["lut_file"].value_or(std::string())=="Film-1.cube","collision rewritten");
    std::string original;ApexUtil::ReadFileBytes(testRoot+L"LUTs\\Film.cube",original);Check(original==lut,"original LUT untouched");
    Check(!ApexConfig::SaveImportedProfile("Cinema",different,ApexConfig::kPartColor,"bookmark",&error),"existing preset protected");
    Check(ApexConfig::ExportProfileFile(testRoot+L"export.zip",loaded,&error),"export automatic bundle");
    ApexConfig::ProfileImport again;Check(ApexConfig::ReadProfileImport(testRoot+L"export.zip",again,&error) && again.lutBytes==different.lutBytes,"export imports exact LUT");
    Check(ApexUtil::WriteFileAtomic(testRoot+L"legacy.toml",preset,&error) && ApexConfig::ReadProfileImport(testRoot+L"legacy.toml",again,&error) && again.lutName.empty(),"old TOML still accepted");
    Check(!ApexConfig::SaveImportedProfile("../bad",imported,ApexConfig::kPartColor,"bookmark",&error),"bad profile name refused");
    Check(ApexConfig::SaveImportedProfile("No Color",imported,ApexConfig::kPartNightLights,"bookmark",&error)==false,"empty selection refused");
    auto rollback=imported;rollback.lutName="Rollback.cube";
    std::filesystem::create_directory(testRoot+L"Profiles\\Rollback.toml");
    Check(!ApexConfig::SaveImportedProfile("Rollback",rollback,ApexConfig::kPartColor,"bookmark",&error),"failed preset write reported");
    Check(!std::filesystem::exists(testRoot+L"LUTs\\Rollback.cube"),"new LUT rolled back on failed preset write");
    auto invalid=ProfilePackage::Write({{"profile.toml",preset},{"LUTs/Other.cube",lut}});
    ApexUtil::WriteFileAtomic(testRoot+L"invalid.zip",invalid,&error);
    Check(!ApexConfig::ReadProfileImport(testRoot+L"invalid.zip",again,&error),"mismatched LUT reference refused");
    auto noLut=toml::parse("[qol.picture]\nenabled=true\n");
    Check(ApexConfig::ExportProfileFile(testRoot+L"plain.toml",noLut,&error),"no-LUT export");
    std::string plain;ApexUtil::ReadFileBytes(testRoot+L"plain.toml",plain);
    Check(!plain.starts_with("PK") && toml::parse(plain)==noLut,"no-LUT export stays TOML");
    // Looks: the look's .ini travels as Looks/<file name>, with the same reuse and numbering rules as LUTs
    std::filesystem::create_directories(testRoot+L"Looks");
    const std::string ini="Techniques=Vibrance@Vibrance.fx\n[Vibrance.fx]\nVibrance=0.300000\n";
    ApexUtil::WriteFileAtomic(testRoot+L"Looks\\Warm.ini",ini,&error);
    auto withLook=toml::parse("[patches.Looks]\nenabled=true\npreset='looks:Warm.ini'\n");
    Check(ApexConfig::ProfileUsesPackage(withLook),"a look file makes a package");
    Check(ApexConfig::ExportProfileFile(testRoot+L"look.zip",withLook,&error),"export look bundle");
    ApexConfig::ProfileImport look;
    Check(ApexConfig::ReadProfileImport(testRoot+L"look.zip",look,&error) && look.lookName=="Warm.ini" && look.lookBytes==ini && look.lutName.empty(),"look bundle reads back");
    Check(ApexConfig::SaveImportedProfile("Warm",look,ApexConfig::kPartColor,"bookmark",&error),"import preset plus look");
    Check(!std::filesystem::exists(testRoot+L"Looks\\Warm-1.ini"),"identical look reused");
    auto otherLook=look;otherLook.lookBytes+="; changed\n";
    Check(ApexConfig::SaveImportedProfile("Warm 2",otherLook,ApexConfig::kPartColor,"bookmark",&error) && ApexConfig::ReadProfile("Warm 2",loaded,&error) &&
          loaded["patches"]["Looks"]["preset"].value_or(std::string())=="looks:Warm-1.ini","look collision rewritten");
    std::string kept;ApexUtil::ReadFileBytes(testRoot+L"Looks\\Warm.ini",kept);Check(kept==ini,"original look untouched");
    const auto badLook=ProfilePackage::Write({{"profile.toml","[patches.Looks]\npreset='looks:Other.ini'\n"},{"Looks/Warm.ini",ini}});
    ApexUtil::WriteFileAtomic(testRoot+L"badlook.zip",badLook,&error);
    Check(!ApexConfig::ReadProfileImport(testRoot+L"badlook.zip",again,&error),"mismatched look reference refused");
    auto builtIn=toml::parse("[patches.Looks]\nenabled=true\npreset='apex:Soft'\n");
    Check(!ApexConfig::ProfileUsesPackage(builtIn),"a built-in look needs no file");
    // Shaders part: [patches.Looks] is its own part; a 3.3.0 development preset (no packs key) still goes with Color
    auto shadersOnly=toml::parse("[qol.picture]\nenabled=true\n[patches.Looks]\nenabled=true\npreset='apex:Soft'\npacks=['qUINT']\n");
    Check(ApexConfig::ProfilePartsOf(shadersOnly)==(ApexConfig::kPartColor|ApexConfig::kPartShaders),"Shaders part found");
    {auto t=shadersOnly;ApexConfig::KeepProfileParts(t,ApexConfig::kPartColor);Check(!t["patches"]["Looks"].as_table() && t.contains("qol"),"Color no longer carries the look");}
    {auto t=shadersOnly;ApexConfig::KeepProfileParts(t,ApexConfig::kPartShaders);Check(t["patches"]["Looks"].as_table() && !t.contains("qol"),"Shaders carries the look alone");}
    Check(ApexConfig::ProfilePacks(shadersOnly)==std::vector<std::string>{"qUINT"},"packs named by the preset");
    auto legacy=toml::parse("[qol.picture]\nenabled=true\n[patches.Looks]\nenabled=true\npreset='apex:Soft'\n");
    Check(ApexConfig::ProfilePartsOf(legacy)&ApexConfig::kPartShaders,"older preset's look shows as Shaders");
    {auto t=legacy;ApexConfig::KeepProfileParts(t,ApexConfig::kPartColor);Check(t["patches"]["Looks"].as_table()!=nullptr,"older preset: Color applies its look");}
    {auto t=legacy;ApexConfig::KeepProfileParts(t,ApexConfig::kPartShaders);Check(t["patches"]["Looks"].as_table() && !t.contains("qol"),"older preset: Shaders applies its look");}
    {auto t=legacy;ApexConfig::KeepProfileParts(t,ApexConfig::kPartNightLights);Check(!t["patches"]["Looks"].as_table(),"older preset: other parts leave the look");}
    // the player's own shader files: the look's .fx, the .fxh it includes and the texture it names, as Shaders/<name>
    std::filesystem::create_directories(testRoot+L"Shaders\\Shaders");std::filesystem::create_directories(testRoot+L"Shaders\\Textures");
    const std::string fx="#include \"ReShade.fxh\"\n#include \"MyLib.fxh\"\ntexture t < source = \"noise.png\"; > { Width = 4; Height = 4; };\ntechnique MyFx { }\n";
    const std::string fxh="float3 Grade(float3 c) { return c; }\n", png="PNG bytes";
    ApexUtil::WriteFileAtomic(testRoot+L"Shaders\\Shaders\\Mine.fx",fx,&error);ApexUtil::WriteFileAtomic(testRoot+L"Shaders\\Shaders\\MyLib.fxh",fxh,&error);
    ApexUtil::WriteFileAtomic(testRoot+L"Shaders\\Textures\\noise.png",png,&error);
    ApexUtil::WriteFileAtomic(testRoot+L"Looks\\Own.ini","Techniques=MyFx@Mine.fx,Vibrance@Vibrance.fx\n",&error);
    auto own=toml::parse("[patches.Looks]\nenabled=true\npreset='looks:Own.ini'\npacks=['qUINT']\n");
    const auto ownFiles=ApexConfig::ProfileShaderFiles(own);
    Check(ownFiles==std::vector<std::string>{"Shaders/Mine.fx","Shaders/MyLib.fxh","Textures/noise.png"},"the look's own files found (packs' and built-in ones left out)");
    Check(ApexConfig::ExportProfileFile(testRoot+L"own-plain.zip",own,&error),"export without own files");
    ApexConfig::ProfileImport ownImport;
    Check(ApexConfig::ReadProfileImport(testRoot+L"own-plain.zip",ownImport,&error) && ownImport.shaderFiles.empty(),"own files stay out unless asked");
    Check(ApexConfig::ExportProfileFile(testRoot+L"own.zip",own,&error,true),"export with own files");
    {std::string zipBytes;ApexUtil::ReadFileBytes(testRoot+L"own.zip",zipBytes);const auto e=ProfilePackage::Read(zipBytes);
     Check(e.size()==5 && e[1].name=="Looks/Own.ini" && e[2].name=="Shaders/Shaders/Mine.fx" && e[3].name=="Shaders/Shaders/MyLib.fxh" && e[4].name=="Shaders/Textures/noise.png" && e[4].bytes==png,"ZIP layout");}
    Check(ApexConfig::ReadProfileImport(testRoot+L"own.zip",ownImport,&error) && ownImport.shaderFiles.size()==3 && ApexConfig::ProfilePacks(ownImport.state)==std::vector<std::string>{"qUINT"},"own files and packs read back");
    Check(ApexConfig::SaveImportedProfile("Own",ownImport,ApexConfig::kPartShaders,"bookmark",&error) && !std::filesystem::exists(testRoot+L"Shaders\\Shaders\\Mine-1.fx"),"identical shader files reused");
    auto changedFx=ownImport;changedFx.shaderFiles[0].bytes+="// changed\n";
    Check(!ApexConfig::SaveImportedProfile("Own 2",changedFx,ApexConfig::kPartShaders,"bookmark",&error) && error.starts_with(Looks::kShaderNameTaken) &&
          !std::filesystem::exists(testRoot+L"Shaders\\Shaders\\Mine-1.fx") && !ApexConfig::ProfileExists("Own 2"),"a different shader file of that name fails the import, nothing saved");
    {std::string kept;ApexUtil::ReadFileBytes(testRoot+L"Shaders\\Shaders\\Mine.fx",kept);Check(kept==fx,"existing shader file never overwritten");}
    std::filesystem::remove_all(testRoot+L"Shaders");
    Check(ApexConfig::SaveImportedProfile("Own 3",ownImport,ApexConfig::kPartShaders,"bookmark",&error) && std::filesystem::exists(testRoot+L"Shaders\\Textures\\noise.png"),"shader files written into the Shaders folder");
    Check(ApexConfig::SaveImportedProfile("Own 4",changedFx,ApexConfig::kPartColor,"bookmark",&error)==false,"no Shaders part, nothing of the look");
    for(const char* bad:{"Shaders/Shaders/../x.fx","Shaders/Other/x.fx","Shaders/Shaders/x.exe","Shaders/Textures/x.fx","Shaders/Shaders/sub/x.fx","Shaders/Shaders/CON.fx"}) {
        try {auto z=ProfilePackage::Write({{"profile.toml","[patches.Looks]\npreset='apex:Soft'\npacks=[]\n"},{bad,"x"}});ApexUtil::WriteFileAtomic(testRoot+L"bad-shader.zip",z,&error);}
        catch(const std::exception&) {++checks;continue;} // a traversal never even makes a package
        Check(!ApexConfig::ReadProfileImport(testRoot+L"bad-shader.zip",again,&error),"unsafe shader entry refused");
    }
    {const auto z=ProfilePackage::Write({{"profile.toml","[qol.picture]\nenabled=true\n"},{"Shaders/Shaders/ok.fx","x"}});ApexUtil::WriteFileAtomic(testRoot+L"orphan.zip",z,&error);
     Check(!ApexConfig::ReadProfileImport(testRoot+L"orphan.zip",again,&error),"shader files without a look refused");}
    {std::vector<ProfilePackage::Entry> many{{"profile.toml","[patches.Looks]\npreset='apex:Soft'\npacks=[]\n"}};
     for(int i=0;i<70;++i) many.push_back({"Shaders/Shaders/f"+std::to_string(i)+".fx","x"});
     try {auto z=ProfilePackage::Write(many);ApexUtil::WriteFileAtomic(testRoot+L"many.zip",z,&error);Check(!ApexConfig::ReadProfileImport(testRoot+L"many.zip",again,&error),"too many shader files refused");}
     catch(const std::exception&) {Check(false,"71 entries fit the package");}}
    auto capture=toml::parse("[capture]\nnotes=true\n");
    Check(ApexConfig::ProfilePartsOf(capture)==ApexConfig::kPartCapture,"capture part found");
    ApexConfig::KeepProfileParts(capture,ApexConfig::kPartColor);Check(!capture.contains("capture"),"capture part dropped unless picked");
    ForeignFiles();
    Names();
    RenameAndUpdate();
    printf("%d checks, %d failures\n",checks,failures);return failures?1:0;
}

