#pragma once
// Looks: the player's own ReShade FX effects (.fx), compiled by ReShade's own effect compiler (third_party/reshadefx,
// the shader model 3.0 HLSL code generator ReShade uses for Direct3D 9) and run the way ReShade's D3D9 runtime runs them.
//
// looks_fx.cpp: compile (any thread; reads files, never touches a device) and the GPU instance (render thread).
// looks_fx_catalog.cpp: the Shaders folder, the background scan, and the user techniques as LooksShader entries.
//
// .fx, .fxh and texture files are untrusted input: every size and count is capped, includes and textures must stay
// inside the Shaders folder, and a technique that cannot run on Direct3D 9 gets a reason instead of running.
#include <d3d9.h>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>
#include "looks_shaders.h"

namespace Looks::Fx {

inline constexpr size_t kMaxFxBytes = 2u << 20;             // one .fx or included file
inline constexpr size_t kMaxTextureFileBytes = 64u << 20;   // one texture file
inline constexpr int kMaxIncludeDirectives = 1024;          // #include lines an effect runs, a guarded header too
inline constexpr size_t kMaxIncludes = 64;                  // different files an effect includes (a header included again is not counted)
inline constexpr size_t kMaxPreprocessedBytes = 16u << 20;  // preprocessor output
inline constexpr uint64_t kMaxEffectGpuBytes = 256ull << 20; // textures and render targets of one effect
inline constexpr size_t kMaxTextures = 64;                  // textures of one effect
inline constexpr size_t kMaxPasses = 64;                    // passes of one technique
inline constexpr uint32_t kMaxVertices = 1u << 20;          // vertices of one pass
inline constexpr int kMaxRenderTargets = 4;                 // Direct3D 9: simultaneous render targets
inline constexpr int kConstRegs = 224;                      // ps_3_0 float constants

struct Ann
{
    std::string name;
    bool isString = false;
    std::string s;
    float f[4] = { 0, 0, 0, 0 };
};
const Ann* FindAnn(const std::vector<Ann>& as, const char* name);

enum Base : uint8_t { kBool = 1, kInt = 2, kUint = 3, kFloat = 4 };
struct Uniform
{
    std::string name;
    uint8_t base = kFloat, rows = 1, cols = 1; // vectors: rows = N, cols = 1; matrices: rows x cols
    uint32_t array = 0, offset = 0;            // offset: bytes of the SM3 register file (register = offset / 16)
    std::vector<float> init;                   // components (x array elements)
    std::vector<Ann> ann;
    unsigned Comps() const { return rows * cols; }
};
struct Texture
{
    std::string name, unique, semantic;
    std::wstring image;      // annotation source = "file.png", resolved inside the Shaders folder ("" = none)
    std::string error;       // why this texture cannot be made here ("" = it can)
    uint32_t w = 1, h = 1, levels = 1;
    D3DFORMAT format = D3DFMT_A8R8G8B8;
    bool floatImage = false; // its image goes in as floats (R32F, RG32F, RGBA32F)
    uint8_t channels = 4;    // R8: 1, RG8: 2 (made as XRGB8, as ReShade on D3D9: the others read 0, alpha 1)
    int32_t semReg = -1;     // register of <SEMANTIC>_PIXEL_SIZE
    uint64_t bytes = 0;      // GPU memory
};
struct Sampler { uint32_t texture = 0, minF = 2, magF = 2, mipF = 2, addrU = 3, addrV = 3, addrW = 3; float lodBias = 0, minLod = 0; };
struct Binding { uint32_t sampler = 0, reg = 0; uint8_t srgb = 0; };
struct Pass
{
    int32_t vs = -1, ps = -1;            // shader index
    int32_t rt[4] = { -1, -1, -1, -1 }; // texture index; rt[0] == -1 = the picture
    uint8_t clear = 0, mips = 0, srgbWrite = 0, blend = 0;
    uint32_t src = D3DBLEND_ONE, dst = D3DBLEND_ZERO, op = D3DBLENDOP_ADD, srcA = D3DBLEND_ONE, dstA = D3DBLEND_ZERO, opA = D3DBLENDOP_ADD;
    uint8_t mask[4] = { 15, 15, 15, 15 };
    uint8_t stencil = 0;
    uint32_t sRef = 0, sRead = 255, sWrite = 255, sFunc = D3DCMP_ALWAYS, sPass = D3DSTENCILOP_KEEP, sFail = D3DSTENCILOP_KEEP, sZFail = D3DSTENCILOP_KEEP;
    uint32_t prim = D3DPT_TRIANGLELIST, vertices = 3;
    std::vector<Binding> bind;
};
struct Technique
{
    std::string name;
    std::vector<Ann> ann;
    std::vector<Pass> passes;
    std::string reason;      // why it cannot run here ("" = it can)
    bool needsDepth = false; // samples the DEPTH texture
    bool hidden = false;     // annotation hidden = true
    // annotation enabled = true: ReShade runs it whatever the preset lists (a helper another technique of the file reads,
    // or a note shown for a while); timeout = for that many ms after it starts (0: always)
    bool enabledAlways = false;
    float timeoutMs = 0;
};
// A preprocessor definition the effect tests (#ifdef / #ifndef), as ReShade lists them for its "Preprocessor
// definitions": value = as compiled, def = the .fx's own (#define after #ifndef), lo..hi = the integers its #if / #elif
// lines compare it with and its own value (hi < lo: none)
struct Macro { std::string name, value, def; int lo = 0, hi = -1; };
struct Shader { std::string entry; uint8_t vs = 0; std::vector<uint8_t> code; std::string error; };
struct Effect
{
    std::string file;        // file name, as presets name it ("Bloom.fx")
    std::wstring path;
    UINT width = 0, height = 0; // BUFFER_WIDTH / BUFFER_HEIGHT it was compiled for
    uint32_t constRegs = 0;     // float constant registers the uniforms use
    std::vector<Uniform> uniforms;
    std::vector<Texture> textures;
    std::vector<Sampler> samplers;
    std::vector<Technique> techniques;
    std::vector<Shader> shaders;
    std::string error;          // why the whole file cannot run ("" = see each technique)
    std::vector<std::string> notes; // D3D9 fallbacks used (lowered texture formats, other compile flags)
    std::vector<Macro> macros;      // the definitions it tests (see Macro), by name
    LooksDefines compiledWith;      // the definitions it was compiled with, as asked (MacrosMatch)
    uint64_t cacheKey = 0;          // the compile cache's key (generated code, compiler, definitions)
    uint64_t gpuBytes = 0;
};

// Where a compile may read: root = the Shaders folder (with a trailing backslash); includes are searched in
// includeDirs after the including file's own folder, texture files in textureDirs (and their subfolders).
// cacheDir: where compiled shaders are kept between sessions ("" = no compile cache; tools leave it empty).
struct Folders
{
    std::wstring root;
    std::vector<std::wstring> includeDirs, textureDirs;
    std::wstring cacheDir;
    LooksDefines defines; // the look's definitions, applied before the file (ReShade's PreprocessorDefinitions)
};

// Preprocess, parse, generate shader model 3.0 HLSL and D3DCompile every entry point the techniques use, at the given
// buffer size. Never throws (an exception becomes out.error). False when the file cannot run at all (out.error).
bool Compile(const std::wstring& fxPath, const Folders& folders, UINT width, UINT height, Effect& out);
// True when every definition the effect tests has the value `defines` gives it (else its .fx default): no new compile needed
bool MacrosMatch(const Effect& fx, const LooksDefines& defines);
// The menu's parameters of an effect, one per uniform (strings kept in `text`); uniform = per parameter its index
void DescribeParams(const Effect& fx, std::deque<std::string>& text, std::vector<LooksParam>& params, std::vector<int>& uniform);
// Compiles that read every shader of an effect from the compile cache / that compiled and wrote it (this process)
void CacheCounts(int* hits, int* misses);
// True when path (absolute) is inside root and has no ".." part
bool InsideRoot(const std::wstring& root, const std::wstring& path);
// An image file (at most kMaxTextureFileBytes) decoded with WIC to BGRA, resized to w x h
bool DecodeImage(const std::wstring& path, UINT w, UINT h, std::vector<uint8_t>& bgra);
// R32F / RG32F / RGBA32F: an image (or .cube LUT) goes in as floats, the format's channels packed (DecodeFloatImage)
int FloatChannels(D3DFORMAT f);
bool IsFloatImage(D3DFORMAT f);
bool DecodeFloatImage(const std::wstring& path, UINT w, UINT h, int channels, std::vector<float>& out);
// The graphics card, for __VENDOR__ / __DEVICE__ (compiles after this call see it; 0 before)
void SetAdapter(uint32_t vendor, uint32_t device);

// ---------------------------------------------------------------------------------------------- uniforms
// Uniform storage = SM3 float constant registers (constRegs x 4 floats)
void DefaultValues(const Effect& fx, std::vector<float>& regs);
void SetUniform(const Effect& fx, size_t index, const float* comps, size_t count, std::vector<float>& regs);
// ReShade's uniform sources, set each frame: timer / frametime (ms), framecount, random, pingpong, date,
// bufready_depth, key and mousebutton (held, toggle or press), mousepoint and mousedelta (the game window's cursor in
// picture pixels, while the game has the focus), mousewheel (its value moved by step per notch, kept in min..max; .y the
// frame's notches) and overlay_open / ui_open (the Apex menu is open).
struct SourceState
{
    float timerMs = 0, frametimeMs = 0;
    uint32_t frame = 0;
    bool depthReady = false;
    uint32_t rng = 0x9E3779B9u;
    std::vector<float> pingpong; // per uniform: value, direction
    std::vector<uint8_t> keys;   // per uniform: down last frame, toggled
    float mouse[2] = { 0, 0 }; bool mouseSeen = false; // the cursor last frame (mousedelta)
    float wheel = 0;             // the frame's wheel notches
    bool overlayOpen = false;
    std::vector<float> wheelValue; // per uniform: mousewheel's value (NaN: not started)
    // this frame's values, given again to the effect's other techniques of the same frame (ReShade updates the sources once
    // a frame per effect, before its techniques): 4 per uniform, and which uniforms have one
    uint32_t cachedFrame = 0;
    std::vector<float> cache;
    std::vector<uint8_t> cacheSet;
};
void UpdateSources(const Effect& fx, std::vector<float>& regs, SourceState& st);

// ---------------------------------------------------------------------------------------------- GPU
// How Run() binds render targets and depth-stencil (Apex passes its un-hooked calls). Default: the device's.
typedef HRESULT (*SetRenderTargetFn)(IDirect3DDevice9*, DWORD, IDirect3DSurface9*);
typedef HRESULT (*SetDepthStencilFn)(IDirect3DDevice9*, IDirect3DSurface9*);
void SetBindFunctions(SetRenderTargetFn rt, SetDepthStencilFn ds);

// One effect's textures, render targets and shaders on one device. Create reads the effect's texture files (once, not
// per frame). As in ReShade, a texture another live effect already made under the same name (no semantic) is that one,
// with its size and contents. Run changes device state (render states, samplers s0..s15, textures, shaders, VS/PS constants, render
// targets 0..3, depth-stencil, viewport, vertex declaration, stream 0): the caller saves and restores it.
class Instance
{
public:
    ~Instance() { Release(); }
    bool Create(IDirect3DDevice9* dev, std::shared_ptr<const Effect> fx, std::string* err);
    void Release();
    bool Ready() const { return fx_ != nullptr; }
    const Effect* Fx() const { return fx_.get(); }
    uint64_t GpuBytes() const { return gpuBytes_; }
    // target: read (COLOR) and written by the technique in place; the size the effect was compiled for. depth: DEPTH.
    bool Run(IDirect3DDevice9* dev, size_t technique, IDirect3DSurface9* target, IDirect3DTexture9* depth, const std::vector<float>& regs);

private:
    std::shared_ptr<const Effect> fx_;
    std::vector<IDirect3DTexture9*> tex_; // per texture (COLOR -> colorTex_, DEPTH and refused ones -> null)
    std::vector<IUnknown*> shaders_;
    IDirect3DTexture9* colorTex_ = nullptr;
    IDirect3DSurface9* colorSurf_ = nullptr;
    IDirect3DSurface9* stencil_ = nullptr;
    IDirect3DVertexDeclaration9* decl_ = nullptr;
    IDirect3DVertexBuffer9* vb_ = nullptr; // vertex ids 0..max-1 as float TEXCOORD0
    // per texture: a copy of a render target the same pass also samples (its contents before the pass's draw, as ReShade
    // reads it on Direct3D 9; binding the target itself is undefined there)
    std::vector<IDirect3DTexture9*> feedback_;
    IDirect3DTexture9* farDepth_ = nullptr; // 1x1 at 1.0 (far), DEPTH when the game gives none, as ReShade's empty depth
    UINT maxPrims_ = 1;
    uint64_t gpuBytes_ = 0;
    std::vector<float> c_;
};

// ---------------------------------------------------------------------------------------------- catalog (looks_fx_catalog.cpp)
std::wstring ShadersFolder();   // Apex Radiance\Shaders\ (trailing backslash)
bool EnsureShadersFolder();     // with its Shaders\ and Textures\ subfolders
void RequestScan(bool force = false); // any thread: compile the folder again (unchanged files are kept unless force)
bool Scanning();
// Render thread, once a frame: the picture size user effects compile for, and adopts a finished scan. True when the
// user shader table changed (shader indices must be looked up again).
bool Poll(UINT width, UINT height);
int Generation();               // changes with each adopted scan
bool Scanned();                 // a scan has been adopted

// User techniques are shader indices from kUserShaderBase (looks_runner.h)
const LooksShader* UserShader(int index); // nullptr when out of range
int FindUser(const std::string& technique, const std::string& file); // a runnable user technique, or -1
// Why a technique of a user file cannot run ("" when no such technique or file exists in the folder)
std::string Reason(const std::string& technique, const std::string& file);
bool HasFile(const std::string& file); // a .fx of that name is in the folder
bool Pending(const std::string& file); // that file is not compiled yet (or the first scan has not finished)
const Effect* UserEffect(int index);   // the compiled effect of a user technique (nullptr when out of range)
// The look's definitions per .fx file (lower-case name); a compiled file whose definitions differ compiles again in the
// background (its previous compile keeps running until then). Render thread.
void SetDefines(const std::map<std::string, LooksDefines>& perFile);

// The Add a shader list: every user technique, runnable (index >= 0) or not (reason); pack = the downloaded pack's
// folder (Shaders\Packs\<pack>), "" for the player's own files. checked: a pack technique that runs here as an earlier
// compile found (the check cache), its file not compiled this session (index -1, no reason): adding it to a look compiles it.
struct Listed { int index = -1; std::string technique, file, reason, pack; bool checked = false; };
std::vector<Listed> List();

// Downloaded packs (Shaders\Packs\<folder>\Shaders and Textures) are scanned with the folder, but a pack's .fx compiles
// only when a look names it (WantFiles, the render thread, with the look's missing files). What the others run comes from
// the check cache (Shaders\.cache\checked.txt); while the player browses shaders (BrowsePacks, once a session) the pack
// files it does not know yet are checked in the background, one at a time, and let go.
void WantFiles(const std::vector<std::string>& files);
void BrowsePacks();
// Quality settings that do not compile here: after WantProbe(file) (the menu, when the file's settings show), the next
// scan compiles that file once more for each other value of each definition the menu shows as a switch or a short list
// (0/1, or at most 8 integers), the others as they are, and keeps the values that fail (FXAA_HLSL_4 asks for Direct3D 10).
// ProbedValues: per definition, those values; false until the file was tested with its current definitions.
void WantProbe(const std::string& file);
bool ProbedValues(const std::string& file, std::map<std::string, std::set<std::string>>& failing);
int CheckedThisSession(); // pack files checked in the background this session
std::vector<std::string> PackFolders(); // folders in Shaders\Packs (complete downloads only), as the last scan found them
std::vector<std::wstring> OwnFiles();   // the player's own .fx files (full paths, by name), as the last scan found them
// Where .fx files of these names are, read from the folders now (also while Looks is off): per lower-case name, the first
// downloaded pack that has it, or "" when only the player's own folder has it; a name found nowhere is left out
std::map<std::string, std::string> FindFiles(const std::vector<std::string>& names);
struct PackCount { int runnable = 0, total = 0; bool checked = false; }; // checked: every file of the pack compiled
PackCount CountPack(const std::string& folder);

// Copies picked files into the Shaders folder (any thread; not the render thread): .fx / .fxh into Shaders\Shaders\,
// images (.png .jpg .jpeg .bmp .dds) into Shaders\Textures\. Other files and files over the size caps are refused. A
// file with the same bytes is reused; a different file of that name gets a numbered name ("Name-1.fx"). Then a scan.
struct AddResult { int added = 0, reused = 0, refused = 0; };
AddResult AddFiles(const std::vector<std::wstring>& paths);

// Runs a user technique in place on target (render thread); values: 4 floats per LooksShader param.
struct RunFrame
{
    IDirect3DDevice9* dev = nullptr;
    IDirect3DSurface9* target = nullptr;
    IDirect3DTexture9* depth = nullptr;
    UINT width = 0, height = 0;
    float timerMs = 0, frametimeMs = 0;
    uint32_t frame = 0;
    float wheel = 0;          // the frame's mouse wheel notches
    bool overlayOpen = false; // the Apex menu is open
    const std::vector<int>* listed = nullptr; // the indices (as for Run) of the frame's techniques: the look's order
};
bool Run(const RunFrame& f, int index, const float* values, std::string* why);
void ReleaseGpu();
uint64_t GpuBytes();
// Whether one more effect may make its render targets and textures: running = what the live effects hold, more = what
// it needs. DefaultRoom: the two together under 384 MB (the game's own process is 32-bit). The game sets its own
// (patches/looks_patch.cpp). An effect held back is asked again every 300 frames while it stays in the look.
typedef bool (*RoomFn)(uint64_t running, uint64_t more, std::string* why);
bool DefaultRoom(uint64_t running, uint64_t more, std::string* why);
void SetRoomCheck(RoomFn room);

} // namespace Looks::Fx
