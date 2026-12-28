#define NOMINMAX
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <format>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include "features/lighting_restart_policy.h"
#include "features/rt_lamp_proxy.h"
#include "features/window_follow.h"
#define LOG_INFO(...) ((void)0)
unsigned checks = 0;
void Check(bool ok, const char* message) {
    ++checks;
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", message); std::exit(1); }
}
namespace Rooms {
struct Key { uintptr_t tracker; int level, room; };
struct RigRoomWatch { Key key; uintptr_t mgr; };
struct RestartProgress { unsigned scheduled, total, pending; bool active; };
std::map<std::pair<uintptr_t,int>,uintptr_t> managers;
std::map<uintptr_t,int> states;
std::vector<uintptr_t> sent;
unsigned polls = 0, invalidations = 0, bumps = 0;
bool deferred = false, t_queueForce = false;
std::atomic<bool> g_installed{true};
std::atomic<long> g_floorEditGen{0}, g_indoorGen{0};
std::atomic<unsigned> g_relightAllAt{0};
std::mutex g_relightWhyMx;
std::string g_relightWhy;
uintptr_t kRootPtr=1,kRoomById=1,kInvalidateRoom=1,kSetInsert=1;
void LoadAddresses() {}
int AllTrackers(uintptr_t* out,int) { out[0]=100;out[1]=200;out[2]=300;return 3; }
int ActiveLotTrackers(uintptr_t* out,int) { out[0]=200;return 1; }
uintptr_t SafeStoryManager(uintptr_t tracker,int story) {
    const auto it=managers.find({tracker,story});return it==managers.end()?0:it->second;
}
void BumpGeoGen(uintptr_t) { ++bumps; }
namespace OutdoorDelta {void InvalidateAll(const char*) { ++invalidations; }}
namespace MeshOcclusion {void Reset() {}}
namespace DragLite {enum class Why {RelightAll};struct WhyScope {explicit WhyScope(Why) {}};}
bool RigWorkPending(uintptr_t) { return deferred; }
uintptr_t heldRoom = 0; // the story whose room waits for its lamps
BYTE* SafeRoomById(uintptr_t tracker,int story,int) { return reinterpret_cast<BYTE*>(SafeStoryManager(tracker,story)); } // (basements too)
namespace RoomLightQueue {bool HeldForLights(const void* room) { return heldRoom && reinterpret_cast<uintptr_t>(room)==heldRoom; }}
int WatchedRoomState(const RigRoomWatch& room) {
    ++polls;
    const auto it=states.find(room.mgr);return it==states.end()?-1:it->second;
}
int RequeueStory(uintptr_t tracker,int story,unsigned,int*,std::vector<RigRoomWatch>* watch) {
    Check(t_queueForce,"restart bypasses cached delta solves");
    const uintptr_t mgr=SafeStoryManager(tracker,story);
    sent.push_back(mgr);states[mgr]=2;watch->push_back({{tracker,story,0},mgr});return 1;
}
#include "restart_extracted.h"
void Test() {
    managers={{{100,-1},11},{{100,0},12},{{200,1},21}};
    g_installed=false;Check(!BeginLightingRestart(),"disabled hooks reject restart");g_installed=true;
    Check(BeginLightingRestart(),"restart starts with loaded stories");
    Check(g_restartTotal==3 && invalidations==1,"only loaded stories retained, lighting cache invalidated once");
    Check(!BeginLightingRestart() && invalidations==1,"duplicate restart leaves pending work intact");
    PumpLightingRestart();Check(sent.size()==1 && sent[0]==21,"active lot queues first, one story per frame");
    Check(!t_queueForce,"force-solve scope restored after dispatch");
    PumpLightingRestart();Check(sent.size()==2 && sent[1]==11,"basements included after the active lot");
    PumpLightingRestart();Check(sent.size()==3 && sent[2]==12 && bumps==3,"each loaded story rebuilds geometry exactly once");
    PumpLightingRestart();Check(g_restartActive,"queued or running rooms keep restart active");
    states[11]=states[12]=states[21]=4;deferred=true;
    PumpLightingRestart();Check(g_restartActive,"deferred ambient or dependent work blocks completion");
    deferred=false;states[21]=0;PumpLightingRestart();Check(g_restartActive,"an unsolved native state is not completion");
    states.erase(21);PumpLightingRestart();
    Check(!g_restartActive && g_restartRooms.empty(),"unloaded rooms do not leave dangling waits");
    Check(g_restartRooms.capacity()==0 && g_restartStories.capacity()==0,"completed restart releases its queue storage");
    Check(LightingRestartProgress().total==3,"completion retains progress counters");
    managers.erase({200,1});BeginLightingRestart();for(int i=0;i<4;++i)PumpLightingRestart();
    states[12]=4;deferred=true;heldRoom=11;PumpLightingRestart(); // (a basement room of a lot left, its lamps out)
    Check(g_restartRooms.size()==1 && g_restartRooms[0].mgr==12,"a room that waits for its lamps does not keep the restart active, also with other work of its lot pending");
    heldRoom=0;deferred=false;PumpLightingRestart();Check(!g_restartActive,"the restart ends without the held room");
    BeginLightingRestart();g_restartRooms.assign(8192,{{100,0,0},12});states[12]=2;
    const auto before=sent.size();polls=0;PumpLightingRestart();
    Check(sent.size()==before && polls==64,"backpressure limits storage and room polling per frame");
    CancelLightingRestart();Check(!g_restartActive && g_restartStories.empty() && g_restartRooms.empty(),"world cancellation drops all queued references");
}
}
namespace ProxyCheck {
using RtLampProxy::Lot;
struct Proxy {uintptr_t tracker=0;uint32_t gen=0,walls=0;Lot lot;};
std::mutex g_proxyMx;
std::shared_ptr<const Proxy> g_proxy,g_proxySun;
std::atomic<bool> g_followOn{false};
std::atomic<unsigned long long> g_followAt{0};
std::atomic<bool> g_followHand{false},g_followDrag{false};
bool g_proxyPaneless=false,g_proxyPutOff=false;
DWORD g_frame=0;
std::string g_proxyWhy;
uint64_t g_proxyGeo=0;
long g_proxyGlass=0;
bool g_proxyPanesRead=false;
ULONGLONG g_proxyPaneAt=0,now=100000;
int g_proxyPaneTries=0;
ULONGLONG GetTickCount64() {return now;}
bool WindowDragged() {return g_followDrag&&now-g_followAt<500;}
std::atomic<uint32_t> g_proxyEpoch{1},g_proxyGen{1};
std::atomic<unsigned> c_proxyBuilds{0};
bool resetDuringBuild=false, buildOk=true;
bool panesWanted=false;
bool made=true;       // the game has made the lot's walls
int walls=0,panes=0,reads=0; // the lot: its walls (and geometry key), its window lights, how often it was read
uint8_t door=0;       // a solid door in its wall: another key, the same wall for the lamps
long glassChanges=0;
int cellar=0;         // the walls of a basement (0: none dug)
bool cellarWindow=false,cellarStairs=false; // (stairs: a hole in the ground floor over them)
namespace LevelLightShare {
uint64_t BasementKey(uintptr_t) {return cellar?1+2*cellar+cellarWindow+100*cellarStairs:0;}
uint64_t LotGeometryKey(const void*) {return 7+walls+1000*door;}
bool PanesWanted() {return panesWanted;}
long GlassChanges() {return glassChanges;}
uint32_t steps=0;     // the game's cut posts, and what they say of the lot
WindowFollow::Openings open;
uint32_t OpeningSteps() {return steps;}
bool openingsRead=true;
bool ReadOpenings(uintptr_t,WindowFollow::Openings& out) {
    if(!openingsRead)return false;
    out=open;
    if(out.lights.empty())for(int i=0;i<panes;++i){WindowFollow::Light l;l.id=i+1,l.sized=true;l.pane.c[0]=0.5f,l.pane.c[1]=1.5f;out.lights.push_back(l);} // (the tests of the panes: as many lights, all in the one wall)
    return true;
}
std::vector<RtLampProxy::Edge> windows; // the lot's edges, for the tests of a moved window
bool ExportLotProxy(uintptr_t,Lot& lot,std::string&,bool=false) {
    ++reads;if(!windows.empty()) {lot.stories.resize(1);lot.stories[0].edges=windows;for(const auto& l:open.lights)lot.panes.push_back(l.pane);return true;}
    lot.stories.resize(1);lot.stories[0].w=walls;if(made)lot.stories[0].edges.resize(1),lot.stories[0].edges[0].kind=door,lot.stories[0].edges[0].x1=1,lot.stories[0].edges[0].open=true;if(panesWanted)lot.panes.resize(panes);
    if(panesWanted&&cellarWindow)lot.basements.resize(1),lot.basements[0].w=cellar,lot.groundRemoved.resize(cellarStairs);
    if(resetDuringBuild)g_proxyEpoch.fetch_add(1);return buildOk;
}
}
double Ms(LARGE_INTEGER,LARGE_INTEGER) {return 0;}
#include "proxy_extracted.h"
void Test() {
    resetDuringBuild=true;BuildProxy(1,reinterpret_cast<void*>(1));
    Check(!g_proxy && !c_proxyBuilds,"in-flight proxy from before reset cannot publish");
    resetDuringBuild=false;BuildProxy(1,reinterpret_cast<void*>(1));
    Check(g_proxy && c_proxyBuilds==1,"fresh proxy publishes after reset");
    BuildProxy(1,reinterpret_cast<void*>(1));Check(c_proxyBuilds==1,"ordinary unchanged geometry still reuses its proxy");
    g_proxy.reset();buildOk=false;BuildProxy(1,reinterpret_cast<void*>(1));
    Check(!g_proxy && c_proxyBuilds==1,"failed rebuild never publishes a proxy");
}
// The window panes (Window Sunlight): the game makes a window's light after its wall
size_t Panes() {return (g_proxySun?g_proxySun:g_proxy)->lot.panes.size();}
void Seconds(int n) { // (as the light tree thread: a build when panes are due, and one for the lot of the frame)
    for(int i=0;i<n;++i) {now+=1000;BuildProxy(1,reinterpret_cast<void*>(1));}
}
void TestPanes() {
    buildOk=true;g_proxy.reset();g_proxySun.reset();panesWanted=true;panes=4;Seconds(1);
    Check(Panes()==4,"the panes come with the first read");
    int before=reads;Seconds(600);Check(reads==before,"an unchanged lot is not read again");
    walls=1;Seconds(1);const uint32_t lamps=g_proxy->gen;
    panes=6;++glassChanges;before=reads;Seconds(600);
    Check(Panes()==6 && reads==before+1,"a window light made after its wall is found with one read");
    Check(g_proxy->gen==lamps,"new panes leave the lamp maps alone");
    ++glassChanges;before=reads;Seconds(600);
    Check(reads==before+1 && g_proxy->gen==lamps,"another lot's window costs one read");
    ++glassChanges;before=reads;now+=100;BuildProxy(1,reinterpret_cast<void*>(1));now+=100;BuildProxy(1,reinterpret_cast<void*>(1));
    Check(reads==before+1,"windows made one after another do not cost a read each");
    const auto kindOf=[] {return (g_proxySun?g_proxySun:g_proxy)->lot.stories[0].edges[0].kind;};
    door=RtLampProxy::kDoorCut;Seconds(1);Check(g_proxy->gen==lamps && kindOf()==door,"a solid door built in a wall relights no lamp, and Sun Rays learns of it");
    door=0;Seconds(1);Check(g_proxy->gen==lamps && kindOf()==0,"nor does one taken out");
    g_proxy.reset();g_proxySun.reset();g_proxyPaneTries=0;made=false;panes=4;Seconds(1);before=reads;
    now+=300;BuildProxy(1,reinterpret_cast<void*>(1));Check(reads==before+1,"a lot read before its walls is read again a quarter of a second later");
    made=true;now+=300;BuildProxy(1,reinterpret_cast<void*>(1));before=reads;Seconds(600);Check(reads==before,"and no more once its walls are there");
    // a basement: what changes down there is read within a second, once, and relights no lamp
    const uint32_t up=g_proxy->gen;const auto basement=[] {const Lot& l=(g_proxySun?g_proxySun:g_proxy)->lot;return l.basements.empty()?0:l.basements[0].w;};
    cellar=1;before=reads;Seconds(600);Check(reads==before+1&&!basement(),"a basement dug without a window is read once");
    cellarWindow=true;before=reads;Seconds(600);Check(reads==before+1&&basement()==1,"the first window in a basement is found");
    cellar=2;before=reads;Seconds(600);Check(reads==before+1&&basement()==2,"and a wall built down there");
    now+=100;BuildProxy(1,reinterpret_cast<void*>(1));now+=100;BuildProxy(1,reinterpret_cast<void*>(1));Check(reads==before+1,"which is looked at once a second");
    const auto holes=[] {return (g_proxySun?g_proxySun:g_proxy)->lot.groundRemoved.size();};
    cellarStairs=true;before=reads;Seconds(600);Check(reads==before+1&&holes()==1,"and the hole over its stairs");cellarStairs=false;Seconds(2);
    cellarWindow=false;before=reads;Seconds(600);Check(reads==before+1&&!basement(),"and a window taken out of it");
    Check(g_proxy->gen==up,"none of it relights a lamp");cellar=0;Seconds(2);
    panesWanted=false;++glassChanges;before=reads;Seconds(600);
    Check(reads==before+1,"without Sun Rays a change of the windows costs one read (their glass shapes the openings the lamps' shadows read), and no more");
    walls=2;panes=7;++glassChanges;Seconds(1);panesWanted=true;Seconds(5);
    Check(Panes()==7,"panes changed while unwanted are read once they are wanted");
    walls=3;panes=0;Seconds(1);before=reads;Seconds(600);
    if(reads-before<39||reads-before>40)std::printf("%d reads\n",reads-before);
    Check(reads-before>=39 && reads-before<=40,"a lot without panes is tried 40 times, then left alone");
}
// A window moved in Build mode: Sun Rays' lot follows it frame by frame, the lamps' lot stays until its rooms are lit again
void TestMoved() {
    using LevelLightShare::open;using LevelLightShare::windows;using LevelLightShare::steps;
    g_proxy.reset();g_proxySun.reset();g_follow={};panesWanted=true;
    const auto cell=[](int x,bool window) {RtLampProxy::Edge e;e.x0=static_cast<float>(x),e.x1=x+1.0f;e.open=window,e.glazed=window,e.kind=window?RtLampProxy::kWindowCut:0;return e;};
    const auto at=[](float x,float z) {WindowFollow::Light l;l.id=5,l.sized=true;l.pane.c[0]=x,l.pane.c[1]=1.5f,l.pane.c[2]=z;l.pane.a1[0]=l.pane.a2[1]=1,l.pane.h1=l.pane.h2=0.4f;return l;};
    const auto sun=[]() -> const Proxy& {return *(g_proxySun?g_proxySun:g_proxy);};
    const auto lit=[&](int x) {return sun().lot.stories[0].edges[x].open;};
    const auto frame=[] {now+=16;++g_frame;FollowWindows(1);};
    windows={cell(0,true),cell(1,false),cell(2,false)};open={1,{},{at(0.5f,0)}};
    BuildProxy(1,reinterpret_cast<void*>(1));
    Check(lit(0)&&!g_proxySun&&sun().lot.panes.size()==1,"a window at rest");
    const auto lamps=g_proxy;const uint32_t walls0=sun().walls;int before=reads;
    for(int i=0;i<100;++i)frame();
    Check(reads==before&&!g_followOn,"at rest nothing is read");
    // one cell on: the add of the new cut and the close of the old one in one frame, the rooms still lit for the old walls
    windows={cell(0,true),cell(1,true),cell(2,false)};open={2,{{0,0,0,1,0}},{at(1.5f,0)}};steps+=2;frame();
    Check(!lit(0)&&lit(1)&&reads==before+1&&g_followOn,"the light is in the new place in that very frame, and in no other");
    Check(g_proxy==lamps&&sun().walls!=walls0,"no lamp map follows it; the walls the sun sees do");
    const uint32_t gen1=sun().gen,walls1=sun().walls;frame();
    Check(sun().gen==gen1&&reads==before+1,"a frame in which it stays draws nothing again");
    // the lamps' lot, for which every map is lit again, waits for it to stop
    // (its room is lit once, while it still counts as dragged; no room is lit after it)
    const auto due=[] {if(PanesDue())BuildProxy(1,reinterpret_cast<void*>(1));};
    const int step=reads;g_proxyGeo=0;BuildProxy(1,reinterpret_cast<void*>(1));for(int i=0;i<30;++i) {frame();due();}
    Check(reads==step&&g_proxy==lamps,"the lamps' lot is not read at each square of a drag");
    for(int i=0;i<20;++i) {frame();due();}
    Check(reads==step+1&&g_proxy!=lamps&&sun().gen==gen1,"but once the window stops, and the sun's stays as it is");
    before=reads-1;
    // off the walls, and round the room
    open.closed.push_back({0,1,0,2,0});open.lights={at(1.5f,1.5f)};++steps;frame();
    Check(!lit(0)&&!lit(1)&&sun().lot.panes.empty()&&reads==before+1,"held off the walls it lights nothing");
    const uint32_t gen2=sun().gen;
    for(int i=0;i<200;++i) {open.lights={at(1.5f+0.001f*i,1.6f)};frame();}
    Check(sun().gen==gen2&&g_followOn&&sun().lot.panes.empty(),"and is watched as long as it is held, with nothing drawn again");
    before=reads;for(int i=0;i<200;++i) {frame();BuildProxy(1,reinterpret_cast<void*>(1));}
    Check(reads==before&&sun().gen==gen2,"nor is the lot read over and over for the only window it has");
    // the rooms come round meanwhile: their walls still have both cuts
    walls=0;g_proxyGeo=0;now+=1000;BuildProxy(1,reinterpret_cast<void*>(1));
    Check(g_proxy!=lamps&&!lit(0)&&!lit(1)&&sun().gen==gen2,"rooms lit in the middle of the move do not bring the old places back");
    // set down
    windows={cell(0,true),cell(1,true),cell(2,true)};open.cuts=3,open.lights={at(2.5f,0)};++steps;frame();
    Check(lit(2)&&!lit(0)&&!lit(1)&&sun().lot.panes.size()==1&&sun().walls!=walls1,"set down, it lights its last place alone");
    const uint32_t gen3=sun().gen,walls3=sun().walls;
    windows={cell(0,false),cell(1,false),cell(2,true)};open.closed.clear(),open.cuts=4;g_proxyGeo=0;now+=1000;BuildProxy(1,reinterpret_cast<void*>(1));
    Check(sun().gen==gen3&&sun().walls==walls3&&g_proxy->lot.stories[0].edges[2].open&&!g_proxy->lot.stories[0].edges[0].open,"the rooms' own reading then says the same: nothing is drawn twice");
    for(int i=0;i<200;++i)frame();
    Check(!g_followOn,"a second later the watch is over");
    before=reads;
    // the camera closes it, and opens it again
    open.closed={{0,2,0,3,0}};++steps;frame();frame();Check(lit(2)&&sun().gen==gen3,"a window the camera looks through keeps its light");
    open.closed.clear();++steps;frame();Check(lit(2)&&sun().gen==gen3&&reads==before,"and when it is shown again");
    // sold, and put back
    open.closed={{0,2,0,3,0}};open.lights.clear();panes=0;++steps;frame();frame();frame();Check(!lit(2),"sold, its light goes with it");
    open.closed.clear();open.lights={at(2.5f,0)};++steps;frame();Check(lit(2),"and comes back with it");
    for(int i=0;i<200;++i)frame();
    // the lot cannot be read any more in the middle of a drag: the lamps do not wait for its end for ever
    ++steps;open.lights={at(2.4f,0)};frame();Check(WindowDragged(),"dragged");
    LevelLightShare::openingsRead=false;frame();Check(!WindowDragged()&&!g_followHand,"a lot that cannot be read holds nothing up");
    LevelLightShare::openingsRead=true;open.lights={at(2.5f,0)};for(int i=0;i<200;++i)frame();
    // a new one from the catalogue, over the floor: no wall has a hole for it yet
    const auto other=[&](float x,float z) {auto l=at(x,z);l.id=9;return l;};
    Check(!g_followOn,"at rest again");const uint32_t gen4=sun().gen;
    open.lights={at(2.5f,0),other(1.2f,1.4f)};for(int i=0;i<8;++i)frame();
    Check(g_followOn&&sun().gen==gen4&&sun().lot.panes.size()==1,"a new window in the hand is known within a tenth of a second, and lights nothing");
    open.lights={at(2.5f,0)};for(int i=0;i<200;++i)frame();
    Check(!g_followOn&&sun().gen==gen4,"put away again, all is at rest");
    open.lights={at(2.5f,0),other(1.2f,1.4f)};g_proxyGeo=0;now+=16;BuildProxy(1,reinterpret_cast<void*>(1));frame();
    Check(g_followOn&&sun().lot.panes.size()==1,"nor does it when the lot is read before that");
    g_proxy.reset(),g_proxySun.reset(),g_proxyEpoch.fetch_add(1);open.closed={{0,2,0,3,0}};++steps;frame();Check(!g_proxySun&&!g_followOn,"after a new world nothing of the old lot is followed");
    windows.clear();open={};g_follow={};
}
}
namespace Coordinator {
LightingRestartPolicy::Run g_restart;
bool g_restartRequested=false,g_restartUnavailable=false,g_restartFinishing=false,g_live=true;
bool g_restartPartial=false;
std::atomic<bool> g_kickRequested{false};
int g_rebuildId=0,g_sweepId=0;
std::string g_pendingReason;
DWORD tick=1000;
DWORD GetTickCount() {return tick;}
namespace WorldSession {bool live=true;bool InWorld() {return live;}}
namespace LevelLightShare {
bool accepted=true;unsigned stops=0;
Rooms::RestartProgress progress{};
bool BeginLightingRestart() {return accepted;}
Rooms::RestartProgress LightingRestartProgress() {return progress;}
void StopLightingRestart() {++stops;}
}
namespace LightmapSmooth {unsigned clears=0;void Clear() {++clears;}bool HoldPending() {return false;}}
namespace ChunkRelight {bool Busy() {return false;}}
namespace RtOutdoorLamps {
unsigned resets=0;bool pending=false,incomplete=false;
void RestartLighting() {++resets;pending=true;}
bool RestartPending() {return pending && !incomplete;}
bool RestartIncomplete() {return incomplete;}
}
namespace ObjectLightBridge {
bool pending=false;void RequestRigRefresh() {pending=true;}bool RigRefreshPending() {return pending;}
}
namespace UnlitRooms {
bool pending=false;void RigsAgainIn(unsigned) {pending=true;}bool RigRefreshPending() {return pending;}
}
#include "coordinator_extracted.h"
void Test() {
    g_restartRequested=true;LevelLightShare::accepted=false;PumpLightingRestart();
    Check(g_restartUnavailable && !LightmapSmooth::clears,"rejected restart releases no maps");
    LevelLightShare::accepted=true;g_restartRequested=true;PumpLightingRestart();
    Check(g_restart.active && LightmapSmooth::clears==1 && RtOutdoorLamps::resets==1,"accepted restart discards terrain and outdoor maps once");
    Check(g_kickRequested.load(),"accepted restart arms the paced terrain rebuild");
    tick=5000;PumpLightingRestart();Check(!g_restart.done,"queued terrain and GPU work block completion despite elapsed time");
    g_kickRequested=false;RtOutdoorLamps::pending=false;LevelLightShare::progress.active=true;
    PumpLightingRestart();Check(!g_restart.done,"room dispatcher blocks completion");
    LevelLightShare::progress.active=false;PumpLightingRestart();
    Check(g_restartFinishing && UnlitRooms::pending,"idle maps trigger a final object refresh");
    tick=6000;PumpLightingRestart();Check(!g_restart.done,"undispatched object refresh blocks completion");
    ObjectLightBridge::pending=UnlitRooms::pending=false;tick=6750;PumpLightingRestart();
    Check(g_restart.done && !g_restart.active,"completion follows idle maps and dispatched object refresh");
    g_restart.Start(7000);WorldSession::live=false;PumpLightingRestart();
    Check(g_restart.interrupted && LevelLightShare::stops==1 && !g_restart.done,"leaving the world stops room dispatch without claiming success");
    WorldSession::live=true;g_restart.Start(7000);RtOutdoorLamps::incomplete=true;RtOutdoorLamps::pending=true;
    tick=8000;PumpLightingRestart();
    ObjectLightBridge::pending=UnlitRooms::pending=false;
    tick=9000;PumpLightingRestart();
    Check(g_restart.done && g_restartPartial && !g_restart.active,"terminal fallback finishes with an explicit partial outcome");
}
}
namespace Fallback {
constexpr int kSolveAsks=3;
constexpr DWORD kSolveAskMs=10000,kSolveRetryMs=60000;
struct Slot {bool used=true,built=true,ok=true,relit=true;uintptr_t mgr=0;};
std::vector<std::unique_ptr<Slot>> g_slots;
std::vector<int> g_jobs;
bool ActiveJobs() { return !g_jobs.empty(); } // (the active lot's jobs: the test's jobs are all the active lot's)
std::atomic<bool> g_option{true},g_watch{true},g_on{true};
bool g_restartRequested=false,g_budgetOut=false,g_proxyUsed=true;
struct Cover {bool full=true;} g_cover;
std::mutex g_coverMx;
#include "fallback_extracted.h"
void Test() {
    g_slots.push_back(std::make_unique<Slot>());
    Check(!RestartIncomplete() && !RestartPending(),"covered ready maps are idle");
    g_budgetOut=true;g_cover.full=false;
    Check(RestartIncomplete() && !RestartPending(),"memory-budget fallback is not endless queued work");
    g_jobs.push_back(1);Check(!RestartIncomplete() && RestartPending(),"in-flight work remains pending even with fallback");g_jobs.clear();
    g_budgetOut=false;g_slots[0]->ok=false;
    Check(RestartIncomplete() && !RestartPending(),"permanent prepared-map failure is terminal fallback");
    g_slots[0]->built=false;Check(!RestartIncomplete() && RestartPending(),"a retryable upload remains pending");
    g_slots[0]->built=true;
    g_slots.push_back(std::make_unique<Slot>());g_slots[1]->built=false;g_slots[1]->relit=false;
    g_restartGpuPending=true;
    Check(!RestartIncomplete() && RestartPending(),"a failed slot cannot hide another story upload backoff");
    g_slots[1]->built=true;g_slots[1]->relit=false;g_restartGpuPending=false;
    Check(!RestartIncomplete() && RestartPending(),"a terminal slot cannot hide another map waiting for relight");
    g_slots[1]->built=g_slots[1]->relit=true;g_restartGpuPending=false;
    Check(RestartIncomplete() && !RestartPending(),"fallback becomes terminal only after recoverable work ends");
    g_slots.clear();g_on=false;g_proxyUsed=false;g_cover.full=false;g_restartGpuFallback=true;
    Check(RestartIncomplete() && !RestartPending(),"exhausted proxy sends finish partially even without a slot");
    g_restartGpuPending=true;
    Check(!RestartIncomplete() && RestartPending(),"a native solve in flight still blocks exhausted proxy sends");
    g_restartGpuPending=false;g_proxyUsed=true;
    Check(RestartIncomplete() && !RestartPending(),"exhausted kept-solve sends finish partially without a slot");
    g_restartGpuFallback=false;
    Check(!RestartIncomplete() && RestartPending(),"a new attempt rearms pending work after fallback");
    Ask ask;ask.count=3;ask.logged=true;
    for(int state=0;state<6;state++)Check(RestartSolveTerminal(ask,state,false)==(state==4||state==5),"exhausted sends wait for a completed native solve");
    ask.at=1000;Check(!AskDue(ask,ask.at+59000)&&AskDue(ask,ask.at+60001),"exhausted sends go on once a minute");
    {Ask fresh;Check(AskDue(fresh,1),"a first send goes at once");fresh.at=1000,fresh.count=1;Check(!AskDue(fresh,9000)&&AskDue(fresh,11001),"the first sends 10 s apart");}
    ask.logged=false;Check(!RestartSolveTerminal(ask,4,false),"the final dispatched request is not terminal yet");
    ask.count=0;Check(RestartSolveTerminal(ask,4,true),"memory budget uses the native completed solve as fallback");
    Check(!RestartSolveTerminal(ask,0,true),"memory budget does not finish a native solve early");
    g_watch=false;Check(!RestartIncomplete() && !RestartPending(),"inactive GPU path keeps the native solve behavior");
}
}
int main() {
    Rooms::Test();ProxyCheck::Test();ProxyCheck::TestPanes();ProxyCheck::TestMoved();Coordinator::Test();Fallback::Test();
    LightingRestartPolicy::Run run;
    Check(run.Start(100),"idle restart starts");
    Check(!run.Start(200),"active restart coalesces clicks");
    Check(!run.Observe(2100,true),"elapsed time does not complete busy work");
    Check(!run.Observe(2800,false) && run.Observe(2850,false),"completion requires a quiet interval after observed idle");
    Check(run.done && !run.active,"completion reported once");
    Check(!run.Observe(5000,false),"completed restart does not notify again");
    run.Start(6000);run.Cancel();Check(!run.done && run.interrupted,"world change cancels rather than reports success");
    run.Start(0xfffffff0u);Check(run.Observe(3000,false),"tick wrap preserves quiet and elapsed checks");
    std::printf("Lighting restart: %u checks passed\n",checks);
}
