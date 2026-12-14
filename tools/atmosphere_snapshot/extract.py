# Copies the Atmosphere pages, their helpers and the menu window's parts out of apex_gui.cpp, as they are, for
# snapshot.cpp (generated files go to the output folder given, never into the source tree).
from pathlib import Path
import sys

out = Path(sys.argv[1])
gui = Path('apex_gui.cpp').read_text(encoding='utf-8')


def part(a, b, s=gui):
    if a not in s:
        sys.exit('extract.py: apex_gui.cpp changed, not found: ' + a)
    start = s.index(a)
    if b not in s[start:]:
        sys.exit('extract.py: apex_gui.cpp changed, not found after ' + a + ': ' + b)
    return s[start:s.index(b, start)]


def line(a):
    return part(a, '\n') + '\n'


# the menu's page ids and Atmosphere's page index
head = (line('enum Page : int {') + line('enum LightingTab : int {') + part('using SkyPage = SkyLight::Page;', 'int g_colorTab') +
        'int g_page = PageSkyLight;\nint g_lightingTab = LightingLamps;\n' + part('void Go(int page', '// Descriptions') +
        line('constexpr const char* kNightLighting'))
# feature state, the card helpers, the subtitle, the Atmosphere hub and pages, Sun Shadows' card
pages = (part('ApexPatch* Find(const char* name)', 'bool Loading()') + part('bool Switchable(', '// ApexConfig::ApplyFeatureState') +
         part('void SetPatch(', '// Tabs whose options need Night Lights') + line('constexpr const char* kSkySubtitle') +
         part('void ShowMoonlight()', 'void LampsTabContent()') + part('struct SkyPart {', 'void WaterSnowPage()') +
         part('void ShadowsContent() {', '// ---- Image > Ambient Occlusion'))
(out / 'atmosphere.inc').write_text(head + pages, encoding='utf-8')
# the window around the page: the undo toast, the header, the sidebar, the version button and the footer
chrome = (part('struct Toast {', '// Opens a page') + part('constexpr float kHeaderH', 'bool RefreshGameAa()') +
          part('std::string VisibleVersionLabel(', 'void MainWindow()'))
(out / 'chrome.inc').write_text(chrome, encoding='utf-8')
# MainWindow's layout is checked against the fixture's copy (snapshot.cpp Window): the sizes it reads must still be these
main = part('void MainWindow() {', '// Read-only session gate')
for needle in ('ImVec2(560.0f * u, 640.0f * u)', 'std::clamp(g_sidebarNeeds, 184.0f * u, std::fmax(184.0f * u, ws.x / 3.0f))',
               'ImVec2(ApexUi::kSpace2 * u, ApexUi::kSpace3 * u)', 'ImVec2(ApexUi::kSpace4 * u, ApexUi::kSpace3 * u)',
               'ImGuiWindowFlags_AlwaysVerticalScrollbar', 'Sidebar(collapsed);', 'sidebarCollapsed || SidebarCompact(ws.x);', 'StatusBar(ImVec2(wp.x, footerTop + 1.0f), ws.x, footerH - 1.0f, collapsed);'):
    if needle not in main:
        sys.exit('extract.py: MainWindow changed (update snapshot.cpp Window): ' + needle)
# the CPU rasterizer of the Report fixture, on ImGui 1.92 textures; the fixture writes the pixels itself (WIC PNG)
render = Path('tools/report_check/menu_253_check.cpp').read_text(encoding='utf-8')
render = render[render.index('void Rasterize('):render.index('\nint main(')]
render = render[:render.index('    { std::lock_guard<std::mutex> lk(Captures::g_lock);')]
old = 'ImGui::GetIO().Fonts->GetTexDataAsRGBA32(&atlas, &aw, &ah);'
if old not in render:
    sys.exit('extract.py: the Report fixture rasterizer changed: ' + old)
render = render.replace(old, '{ ImTextureData* t = ImGui::GetIO().Fonts->TexData; atlas = t->Pixels; aw = t->Width; ah = t->Height; }')
# any other texture (the logo) samples its own pixels: TexelAlpha / TexelColor in snapshot.cpp
old = 'const float alpha=((a.col>>24)*wa+(b.col>>24)*wb+(c.col>>24)*wc)*atlas[(ty*aw+tx)*4+3]/65025.0f;'
if old not in render:
    sys.exit('extract.py: the Report fixture rasterizer changed: ' + old)
render = render.replace(old, 'const ImTextureID tex=cmd.GetTexID(); const float u=a.uv.x*wa+b.uv.x*wb+c.uv.x*wc, v=a.uv.y*wa+b.uv.y*wb+c.uv.y*wc;\n'
                        '                    const float alpha=((a.col>>24)*wa+(b.col>>24)*wb+(c.col>>24)*wc)*(tex==kLogoTex?TexelAlpha(u,v):atlas[(ty*aw+tx)*4+3])/65025.0f;')
old = 'const float color=((a.col>>shift)&255)*wa+((b.col>>shift)&255)*wb+((c.col>>shift)&255)*wc;'
if old not in render:
    sys.exit('extract.py: the Report fixture rasterizer changed: ' + old)
render = render.replace(old, 'const float color=(((a.col>>shift)&255)*wa+((b.col>>shift)&255)*wb+((c.col>>shift)&255)*wc)*(tex==kLogoTex?TexelColor(u,v,channel):255)/255.0f;')
# a pixel centre on the edge two triangles share (a translucent rect's diagonal) belongs to one of them, as the GPU's fill
# rule has it: inside is tested a hair off the centre, never on the edge itself (else such pixels blend twice: a line)
old = 'if(wa<0 || wb<0 || wc<0) continue;'
if old not in render:
    sys.exit('extract.py: the Report fixture rasterizer changed: ' + old)
render = render.replace(old, '{ const float ta=edge(b.pos,c.pos,x+0.50013f,y+0.50029f)/area, tb=edge(c.pos,a.pos,x+0.50013f,y+0.50029f)/area; '
                        'if(ta<0 || tb<0 || 1-ta-tb<0) continue; }')
render = render.replace('void Rasterize(const std::filesystem::path& file, int width, int height) {',
                        'std::vector<BYTE> Rasterize(int width, int height) {')
render += '    return bgr;\n}\n'
(out / 'raster.inc').write_text(render, encoding='utf-8')
