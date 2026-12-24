// Native D3D9 boundary regression check. No game hooks or game files are used.
#define NOMINMAX
#include <windows.h>
#include <d3d9.h>
#include <cstdio>
#include "d3d9_hooks.h"
#include "apex_log.h"
#include "depth_share.h"
#include "d3d9_extra_hooks.h"
namespace ApexLog {
void Write(Level, const std::string&, const std::source_location&) noexcept {}
bool DebugOn() noexcept { return false; }
}
namespace HookGuard {
void Note(const char*) noexcept {}
void NoteAt(const char*, const void*) noexcept {}
}
namespace D3D9Hooks {
bool RegisterPresent(const std::string&, PresentHook, Priority) { return true; }
bool RegisterSetRenderTarget(const std::string&, SetRenderTargetHook, Priority) { return true; }
bool RegisterDrawIndexedPrimitive(const std::string&, DrawIndexedPrimitiveHook, Priority) { return true; }
bool RegisterDrawPrimitive(const std::string&, DrawPrimitiveHook, Priority) { return true; }
void UnregisterAll(const std::string&) {}
void ObserveReissuedDraws(const std::string&) {}
std::recursive_mutex& RegistrationLock() { static std::recursive_mutex m; return m; }
}
IDirect3DSurface9* expectedDepth = nullptr;
bool internalPass = false;
namespace DepthShare { IDirect3DSurface9* Surface() { return expectedDepth; } bool InternalPass() { return internalPass; } }
namespace ExtraHooks {
bool EnsureInstalled(IDirect3DDevice9*) { return true; }
void SetBeforeStretchRect(BeforeStretchRect) {}
HRESULT RawGetDepthStencilSurface(IDirect3DDevice9* d, IDirect3DSurface9** s) { return d->GetDepthStencilSurface(s); }
}
#include "game_addresses.h"
uint8_t gameCamera[0x130+64]={}, gameManager[0x40]={}; uint8_t* gameRoot=gameManager; bool gameKnown=false; // (the render manager and its camera)
namespace GameAddr { uintptr_t Get(Id) { return gameKnown ? reinterpret_cast<uintptr_t>(&gameRoot) : 0; } }
namespace ShaderCache { bool PrecompileComplete() { return true; } }
#include "apex_paths.h"
namespace ApexPaths { const std::wstring& ApexDirectory() { static const std::wstring none; return none; } } // (no folder: nothing is written)
#include "lot_lighting_motion.h"
namespace LotLightingMotion { bool CameraEye(float*) { return false; } }
#include "features/post_scene.cpp"
#include "framework/plain_streams.h"
std::vector<int> applied;
void Ao(IDirect3DDevice9*) { applied.push_back(10); }
void Aa(IDirect3DDevice9*) { applied.push_back(20); }
void Blur(IDirect3DDevice9*) { applied.push_back(30); }
void Colour(IDirect3DDevice9*) { applied.push_back(40); }
int checks = 0;
void Check(bool ok, const char* text) { ++checks; if (!ok) { std::fprintf(stderr,"FAIL: %s\n",text); std::exit(1); } }
int main() {
    HWND window = CreateWindowExW(0,L"STATIC",L"Apex boundary check",WS_OVERLAPPED,0,0,64,64,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    IDirect3D9* d3d = Direct3DCreate9(D3D_SDK_VERSION);
    if (!window || !d3d) return 2;
    D3DPRESENT_PARAMETERS pp{}; pp.Windowed=TRUE; pp.SwapEffect=D3DSWAPEFFECT_DISCARD; pp.hDeviceWindow=window;
    pp.BackBufferWidth=512; pp.BackBufferHeight=512; pp.BackBufferFormat=D3DFMT_A8R8G8B8; pp.EnableAutoDepthStencil=TRUE; pp.AutoDepthStencilFormat=D3DFMT_D16;
    IDirect3DDevice9* dev=nullptr;
    if (FAILED(d3d->CreateDevice(D3DADAPTER_DEFAULT,D3DDEVTYPE_HAL,window,D3DCREATE_SOFTWARE_VERTEXPROCESSING,&pp,&dev))) return 2;
    dev->GetDepthStencilSurface(&expectedDepth);
    float projection[4][4]={{1,0,0,0},{0,1,0,0},{0,0,1,-0.25f},{0,0,1,0}};
    for (UINT base : kNearBlocks)
        Check(SUCCEEDED(dev->SetVertexShaderConstantF(base,&projection[0][0],4)),"camera fixture constants");
    g_nearVotes.clear();g_vpVotes.clear();g_nearDraws=0;
    VoteCamera(dev);
    Check(g_vpValid && g_near==0.25f && std::memcmp(g_vp,projection,sizeof projection)==0,"camera projection preserved");
    Check(g_nearVotes.size()==1 && g_nearVotes[0].second==6 && g_vpVotes[0].count==1,"camera block still participates once in each vote");
    VoteCamera(dev);
    Check(g_nearVotes[0].second==12 && g_vpVotes[0].count==2,"repeated camera votes preserve weighting");
    IDirect3DSurface9* other=nullptr;
    Check(SUCCEEDED(dev->CreateDepthStencilSurface(512,512,D3DFMT_D16,D3DMULTISAMPLE_NONE,0,TRUE,&other,nullptr)),"alternate depth surface");
    g_effects={{10,Ao},{20,Aa},{30,Blur},{40,Colour}};
    auto draw=[&] { D3D9Hooks::DeviceContext ctx{dev};OnGameDraw(ctx); };
    auto frame=[&](int draws) { applied.clear();dev->SetDepthStencilSurface(expectedDepth);OnFrameBoundary(dev);dev->SetRenderState(D3DRS_ZENABLE,D3DZB_TRUE);dev->SetRenderState(D3DRS_ZWRITEENABLE,TRUE);dev->SetRenderState(D3DRS_ZFUNC,D3DCMP_LESSEQUAL);for(int i=0;i<draws;++i)draw(); };
    auto boundary=[&] { dev->SetRenderState(D3DRS_ZENABLE,D3DZB_FALSE);draw(); };
    frame(20);boundary();Check(applied==std::vector<int>({10,20,30,40}),"normal order");boundary();AtEndSceneBeforeOverlay(dev);Check(applied.size()==4,"normal frame runs once");
    frame(20);AtEndSceneBeforeOverlay(dev);Check(applied==std::vector<int>({10,20,30,40}),"hidden UI fallback order");AtEndSceneBeforeOverlay(dev);Check(applied.size()==4,"fallback runs once");
    frame(20);dev->SetDepthStencilSurface(other);boundary();Check(applied.empty()&&!g_done,"invalid depth does not consume effects");
    dev->SetDepthStencilSurface(expectedDepth);boundary();AtEndSceneBeforeOverlay(dev);Check(applied.empty(),"no retry over already drawn UI");
    dev->SetRenderState(D3DRS_ZENABLE,D3DZB_TRUE);draw();boundary();Check(applied==std::vector<int>({10,20,30,40}),"resumed real scene accepts later boundary");
    frame(kMinSceneDraws-1);boundary();AtEndSceneBeforeOverlay(dev);Check(applied.empty(),"incomplete scene skipped");
    frame(20);internalPass=true;boundary();Check(applied.empty(),"internal draw ignored");internalPass=false;boundary();Check(applied.size()==4,"real boundary after internal draw");
    frame(20);OnPreReset(dev);AtEndSceneBeforeOverlay(dev);Check(applied.empty(),"reset prevents stale surfaces");
    IDirect3DSurface9* bb=nullptr;dev->GetBackBuffer(0,0,D3DBACKBUFFER_TYPE_MONO,&bb);

    IDirect3DSurface9* snapshot=nullptr;
    Check(SUCCEEDED(dev->CreateRenderTarget(2048,1024,D3DFMT_A8R8G8B8,D3DMULTISAMPLE_NONE,0,FALSE,&snapshot,nullptr)),"game-size colour scratch target");
    RECT tile{0,0,256,256};
    auto copyRect=[&](const RECT* s,const RECT* d,D3DTEXTUREFILTERTYPE f=D3DTEXF_POINT) { BeforeColourTile(dev,bb,s,snapshot,d,f); };
    auto copy=[&] { copyRect(&tile,&tile); };
    auto hidden=[&] { dev->SetRenderState(D3DRS_ZWRITEENABLE,FALSE);dev->SetRenderState(D3DRS_ZFUNC,D3DCMP_LESSEQUAL);dev->SetRenderState(D3DRS_COLORWRITEENABLE,7); };
    frame(20);WorldSession::InWorld();Sleep(501);Check(WorldSession::InWorld(),"fixture passes actual unknown-world readiness gate");
    frame(20);hidden();copy();Check(applied.empty()&&!g_done,"unknown target keeps hidden fallback");
    AtEndSceneBeforeOverlay(dev);Check(applied==std::vector<int>({10,20,30,40}),"unknown target EndScene fallback preserved");
    frame(20);boundary();copy();Check(g_knownTileTarget==snapshot&&applied.size()==4,"visible reference learns target without extra effects");
    frame(20);hidden();copy();Check(applied==std::vector<int>({10,20,30,40})&&g_tileBoundary,"hidden chain runs before learned colour tile");
    copy();boundary();AtEndSceneBeforeOverlay(dev);Check(applied.size()==4,"tile and later hooks never run twice");
    frame(20);hidden();copyRect(nullptr,nullptr);Check(applied.empty(),"full surface copies excluded");
    frame(20);hidden();copyRect(&tile,&tile,D3DTEXF_LINEAR);Check(applied.empty(),"refraction linear copies excluded");
    RECT next{256,0,512,256};frame(20);hidden();copyRect(&next,&tile);Check(applied.empty(),"later source tile excluded");
    RECT smallerTile{0,0,128,128};frame(20);hidden();copyRect(&smallerTile,&smallerTile);Check(applied.empty(),"other partial copy excluded");
    frame(20);hidden();copyRect(&tile,&next);Check(applied.empty(),"different destination rectangle excluded");
    frame(20);hidden();internalPass=true;copy();internalPass=false;Check(applied.empty(),"internal copy excluded");
    frame(kMinSceneDraws-1);hidden();copy();Check(applied.empty(),"short scene copy excluded");
    frame(20);hidden();dev->SetDepthStencilSurface(other);copy();Check(applied.empty()&&!g_done,"incompatible depth leaves fallback pending");
    frame(20);hidden();dev->SetRenderState(D3DRS_ZWRITEENABLE,TRUE);copy();Check(applied.empty(),"depth-writing copy excluded");
    frame(20);hidden();dev->SetRenderState(D3DRS_ZFUNC,D3DCMP_ALWAYS);copy();Check(applied.empty(),"unrecorded depth function excluded");
    frame(20);hidden();dev->SetRenderState(D3DRS_COLORWRITEENABLE,15);copy();Check(applied==std::vector<int>({10,20,30,40})&&g_tileBoundary,"recorded RGBA mask runs before colour tile");
    copy();boundary();AtEndSceneBeforeOverlay(dev);Check(applied.size()==4,"RGBA boundary runs once");
    for(DWORD mask=0;mask<16;++mask) { if(mask==7||mask==15)continue;frame(20);hidden();dev->SetRenderState(D3DRS_COLORWRITEENABLE,mask);copy();Check(applied.empty(),"partial colour masks excluded"); }
    frame(20);hidden();g_uiDrawSeen=true;copy();Check(applied.empty(),"cannot run over already-drawn UI");
    frame(20);hidden();g_rejectedBoundary=true;copy();Check(applied.empty(),"rejected boundary cannot retry");
    IDirect3DSurface9* unknown=nullptr;dev->CreateRenderTarget(2048,1024,D3DFMT_A8R8G8B8,D3DMULTISAMPLE_NONE,0,FALSE,&unknown,nullptr);
    frame(20);hidden();BeforeColourTile(dev,bb,&tile,unknown,&tile,D3DTEXF_POINT);Check(applied.empty(),"same dimensions but unknown target excluded");unknown->Release();
    frame(20);hidden();OnPreReset(dev);copy();Check(!g_knownTileTarget&&applied.empty(),"Reset invalidates learnt target identity");
    // Water in view: the first scene draws are the reflection pass (mirrored c40); recording tools seek the plain camera after the vote
    float mirrored[4][4]={{1,0,0,0},{0,-1,0,0},{0,0,1,-0.25f},{0,0,1,0}};
    float got[4][4]={};
    g_effects.clear();g_cameraWanted=1;g_plainWanted=0;
    frame(0);
    for (UINT base : kNearBlocks) dev->SetVertexShaderConstantF(base,&mirrored[0][0],4);
    for(int i=0;i<kNearDraws;++i)draw();
    Check(g_nearDraws==kNearDraws&&!g_plainVpValid,"mirrored-only vote has no plain camera");
    dev->SetVertexShaderConstantF(40,&projection[0][0],4);
    draw();draw();Check(!g_plainVpValid&&g_plainSeek==0,"no plain seek unless a recording tool wants it");
    g_plainWanted=1;draw();
    Check(g_plainVpValid&&PostScene::RecentCameraViewProj(got)&&std::memcmp(got,projection,sizeof got)==0,"recent camera prefers the plain block");
    Check(PostScene::CameraViewProj(got)&&std::memcmp(got,mirrored,sizeof got)==0,"effects' camera unchanged (mirrored winner)");
    Check(PostScene::CameraNear()==0.25f&&g_plainSeek==1,"near unchanged, seek stops once found");
    OnFrameBoundary(dev);
    Check(!g_plainVpValid&&g_plainSeek==0&&PostScene::RecentCameraViewProj(got)&&std::memcmp(got,projection,sizeof got)==0,"last frame's plain block after the boundary");
    // The camera has moved and only its mirrored copy is there: the rebuilt one stands before the last frame's plain one, when Sun Rays asks for it
    float movedPlain[4][4],movedMirror[4][4];
    std::memcpy(movedPlain,projection,sizeof movedPlain);std::memcpy(movedMirror,mirrored,sizeof movedMirror);
    movedPlain[0][3]=movedMirror[0][3]=2.0f;
    LearnMirror(projection,mirrored);Check(g_mirrorCount==1,"a pair of cameras teaches the water height");
    std::memcpy(g_vp,movedMirror,sizeof g_vp);g_vpValid=true;
    Check(PostScene::RecentCameraViewProj(got)&&std::memcmp(got,projection,sizeof got)==0,"last frame's plain block while no rebuilt camera is wanted");
    g_rebuildWanted=true;
    Check(PostScene::RecentCameraViewProj(got)&&std::memcmp(got,movedPlain,sizeof got)==0,"this frame's rebuilt camera before the last frame's");
    std::memcpy(g_lastVp,movedMirror,sizeof g_lastVp);
    Check(PostScene::RecentCameraViewProj(got)&&std::memcmp(got,projection,sizeof got)==0,"last frame's plain block while the camera stands still");
    std::memcpy(g_lastVp,mirrored,sizeof g_lastVp);
    g_mirrorCount=0;
    Check(PostScene::RecentCameraViewProj(got)&&std::memcmp(got,projection,sizeof got)==0,"a water height from the file does not stand before a camera seen");
    g_rebuildWanted=false;g_mirrorKnown=false;g_mirrorSum=0;g_vpValid=false;
    g_nearVotes.clear();g_vpVotes.clear();g_nearDraws=0;g_plainVpValid=false;
    for (UINT base : kNearBlocks) dev->SetVertexShaderConstantF(base,&projection[0][0],4);
    g_plainWanted=0;VoteCamera(dev);Check(!g_plainVpValid,"no plain vote winner unless a recording tool wants it");
    g_plainWanted=1;VoteCamera(dev);Check(g_plainVpValid&&std::memcmp(g_plainVp,projection,sizeof got)==0,"plain vote winner taken directly");
    // The camera as the game has it: there without any draw that carries one, and before what an earlier frame left in the constants
    {
        const auto give=[&](const float rows[4][4]){*reinterpret_cast<uint8_t**>(gameManager+0x24)=gameCamera;auto* m=reinterpret_cast<float*>(gameCamera+0x130);for(int i=0;i<4;++i)for(int j=0;j<4;++j)m[j*4+i]=rows[i][j];const float eye[3]={-rows[0][3],-rows[1][3],-rows[2][3]-0.25f};std::memcpy(gameCamera+0x60,eye,sizeof eye);};
        const auto constants=[&](const float m[4][4]){for(UINT base:kNearBlocks)dev->SetVertexShaderConstantF(base,&m[0][0],4);};
        const auto run=[&](int draws){OnFrameBoundary(dev);g_lastPlainVpValid=g_lastVpValid=false;frame(0);for(int i=0;i<draws;++i)draw();};
        const float none[4][4]={};
        gameKnown=true;give(movedPlain);constants(none);run(30);
        Check(g_gameVpValid&&PostScene::CameraViewProj(got)&&std::memcmp(got,movedPlain,sizeof got)==0,"the game's camera where no draw has one");
        Check(PostScene::RecentCameraViewProj(got)&&std::memcmp(got,movedPlain,sizeof got)==0&&g_plainSeek==0,"the plain camera without a seek");
        constants(movedMirror);run(30);
        Check(PostScene::CameraViewProj(got)&&std::memcmp(got,movedPlain,sizeof got)==0,"the reflection's copy in the draws, the plain one given");
        constants(movedPlain);run(1);
        Check(g_gameVpValid&&PostScene::RecentCameraViewProj(got)&&std::memcmp(got,movedPlain,sizeof got)==0,"a frame of few draws");
        for(const auto* left:{&projection,&mirrored}){constants(*left);run(30);
            Check(PostScene::CameraViewProj(got)&&std::memcmp(got,movedPlain,sizeof got)==0&&PostScene::RecentCameraViewProj(got)&&std::memcmp(got,movedPlain,sizeof got)==0,"an earlier frame's camera left in the constants");}
        float nearer[4][4];std::memcpy(nearer,projection,sizeof nearer);nearer[2][3]=-0.5f;constants(nearer);run(30);
        Check(PostScene::CameraNear()==0.25f,"and its near plane");
        constants(movedPlain);give(movedPlain);reinterpret_cast<float*>(gameCamera+0x60)[0]+=1.0f;run(30);Check(!g_gameVpValid,"a matrix that is not of this eye");
        Check(PostScene::CameraViewProj(got)&&std::memcmp(got,movedPlain,sizeof got)==0,"the draws' camera then, as before");
        give(movedMirror);run(30);Check(!g_gameVpValid,"a mirrored matrix is not the camera");
        give(none);run(30);Check(!g_gameVpValid,"nor is an empty one");
        *reinterpret_cast<uint8_t**>(gameManager+0x24)=nullptr;run(30);Check(!g_gameVpValid,"no camera");
        *reinterpret_cast<uint8_t**>(gameManager+0x24)=reinterpret_cast<uint8_t*>(0x10);run(30);Check(!g_gameVpValid,"an address that cannot be read");
        gameKnown=false;
    }
    g_cameraWanted=0;g_plainWanted=0;
    // The game's instancing around an effect's quad
    const UINT instanced[2]={D3DSTREAMSOURCE_INDEXEDDATA|3u,D3DSTREAMSOURCE_INSTANCEDATA|1u};
    const auto frequencies=[&](UINT a,UINT b){UINT f[2]={};dev->GetStreamSourceFreq(0,&f[0]);dev->GetStreamSourceFreq(1,&f[1]);return f[0]==a&&f[1]==b;};
    for(UINT i=0;i<2;++i)dev->SetStreamSourceFreq(i,instanced[i]);
    {const PlainStreams streams(dev);Check(frequencies(1,1),"an effect's quad is drawn with the game's instancing off");}
    Check(frequencies(instanced[0],instanced[1]),"the game's instancing is back after an effect");
    for(UINT i=0;i<2;++i)dev->SetStreamSourceFreq(i,1);
    snapshot->Release();bb->Release();
    other->Release();expectedDepth->Release();expectedDepth=nullptr;dev->Release();d3d->Release();DestroyWindow(window);
    std::printf("PASS: %d native post-scene checks\n",checks);
}
