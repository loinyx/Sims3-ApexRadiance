void Rasterize(const std::filesystem::path& file, int width, int height) {
    unsigned char* atlas = nullptr;
    int aw = 0, ah = 0;
    ImGui::GetIO().Fonts->GetTexDataAsRGBA32(&atlas, &aw, &ah);
    std::vector<BYTE> bgr(static_cast<size_t>(width) * height * 3, 21);
    const auto* data = ImGui::GetDrawData();
    for (int list = 0; list < data->CmdListsCount; ++list) {
        const auto* dl = data->CmdLists[list];
        for (const auto& cmd : dl->CmdBuffer) {
            if (cmd.UserCallback) continue;
            for (unsigned index = cmd.IdxOffset; index < cmd.IdxOffset + cmd.ElemCount; index += 3) {
                const auto& a = dl->VtxBuffer[dl->IdxBuffer[index] + cmd.VtxOffset];
                const auto& b = dl->VtxBuffer[dl->IdxBuffer[index+1] + cmd.VtxOffset];
                const auto& c = dl->VtxBuffer[dl->IdxBuffer[index+2] + cmd.VtxOffset];
                const auto edge = [](ImVec2 p, ImVec2 q, float x, float y) { return (q.x-p.x)*(y-p.y)-(q.y-p.y)*(x-p.x); };
                const float area = edge(a.pos,b.pos,c.pos.x,c.pos.y);
                if (std::abs(area) < 0.0001f) continue;
                const int x0 = std::max({0, static_cast<int>(cmd.ClipRect.x), static_cast<int>(std::floor(std::min({a.pos.x,b.pos.x,c.pos.x})))});
                const int y0 = std::max({0, static_cast<int>(cmd.ClipRect.y), static_cast<int>(std::floor(std::min({a.pos.y,b.pos.y,c.pos.y})))});
                const int x1 = std::min({width, static_cast<int>(cmd.ClipRect.z), static_cast<int>(std::ceil(std::max({a.pos.x,b.pos.x,c.pos.x})))});
                const int y1 = std::min({height, static_cast<int>(cmd.ClipRect.w), static_cast<int>(std::ceil(std::max({a.pos.y,b.pos.y,c.pos.y})))});
                for (int y=y0;y<y1;++y) for(int x=x0;x<x1;++x) {
                    const float wa=edge(b.pos,c.pos,x+0.5f,y+0.5f)/area, wb=edge(c.pos,a.pos,x+0.5f,y+0.5f)/area, wc=1-wa-wb;
                    if(wa<0 || wb<0 || wc<0) continue;
                    const int tx=std::clamp(static_cast<int>((a.uv.x*wa+b.uv.x*wb+c.uv.x*wc)*aw),0,aw-1);
                    const int ty=std::clamp(static_cast<int>((a.uv.y*wa+b.uv.y*wb+c.uv.y*wc)*ah),0,ah-1);
                    const float alpha=((a.col>>24)*wa+(b.col>>24)*wb+(c.col>>24)*wc)*atlas[(ty*aw+tx)*4+3]/65025.0f;
                    for(int channel=0;channel<3;++channel) {
                        const int shift=(2-channel)*8;
                        const float color=((a.col>>shift)&255)*wa+((b.col>>shift)&255)*wb+((c.col>>shift)&255)*wc;
                        auto& dest=bgr[(static_cast<size_t>(y)*width+x)*3+channel];
                        dest=static_cast<BYTE>(color*alpha+dest*(1-alpha));
                    }
                }
            }
        }
    }
