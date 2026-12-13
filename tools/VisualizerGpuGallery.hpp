#pragma once
#include "../fml_render/GlRenderer.hpp"
#include "../../third_party/stb_image_write.h"
#include <filesystem>
#include <fstream>
#include <cmath>

// Actual renderer output, not a mock-up of the editor. The deterministic
// test card is authored in code and passed through the same GPU effects.
inline bool writeVisualizerGpuGallery(fml::GlRenderer& renderer,const std::filesystem::path& folder) {
    namespace fs=std::filesystem;
    using namespace fml;
    std::error_code ec;
    if(fs::exists(folder,ec) || !fs::create_directories(folder,ec)) return false;
    constexpr int w=1280,h=720;
    constexpr float pi=3.14159265359f;
    std::vector<unsigned char> bgra(w*h*4,255);
    const char* letters[3]={"11111100001000011110100001000010000",
                          "10001110111010110101100011000110001",
                          "10000100001000010000100001000011111"};
    for(int y=0;y<h;++y) for(int x=0;x<w;++x) {
        const float dx=x-w*.5f,dy=y-h*.45f,r=std::sqrt(dx*dx+dy*dy);
        float angle=std::atan2(dy,dx)+pi;
        const float sector=angle/(2*pi)*128;
        const float band=std::floor(sector),fraction=sector-band;
        const float amplitude=20+62*std::pow(.5f+.5f*std::sin(band*.39f),3)+25*(.5f+.5f*std::cos(band*.13f));
        float line=std::max(0.f,1.f-std::abs(r-151.f)/1.6f);
        if(r>162 && r<162+amplitude && fraction>.2f && fraction<.6f) line=1;
        const float wave=570+18*std::sin(x*.021f)*std::sin(x*.006f);
        if(x>135 && x<1145) line=std::max(line,std::max(0.f,1-std::abs(y-wave)/1.5f));
        const int gx=(x-582)/6,gy=(y-303)/6;
        if(x>=582 && y>=303 && gx>=0 && gx<19 && gy>=0 && gy<7) {
            const int letter=gx/7,col=gx%7;
            if(letter<3 && col<5 && letters[letter][gy*5+col]=='1') line=1;
        }
        const unsigned hash=unsigned(x/3)*73856093u ^ unsigned(y/3)*19349663u;
        if(hash%1873u==0 && x%3==1 && y%3==1) line=std::max(line,.75f);
        const float blue=.5f+.5f*std::sin(angle*.8f);
        const float vignette=std::max(0.f,1-r/850);
        float rgb[3]={.013f+.018f*vignette,.021f+.025f*vignette,.045f+.045f*vignette};
        if(y>610 && (x%64==0 || y%32==0)) {rgb[1]+=.025f;rgb[2]+=.05f;}
        const float ink[3]={.2f+.65f*blue,.82f,.98f};
        for(int c=0;c<3;++c) {
            const float value=rgb[c]*(1-line)+ink[c]*line;
            bgra[(y*w+x)*4+(2-c)]=static_cast<unsigned char>(std::clamp(value*255.f,0.f,255.f));
        }
    }
    const std::string texture="runtime:gallery/orbital-test-card";
    if(!renderer.uploadDynamicFrame(texture,bgra.data(),w,h)) return false;
    RenderList scene;scene.textures.push_back(texture);
    scene.camera.x=kGameWidth*.5f;scene.camera.y=kGameHeight*.5f;
    DrawCmd cmd;cmd.texture=0;cmd.sw=w;cmd.sh=h;cmd.w=kGameWidth;cmd.h=kGameHeight;
    cmd.antialiasing=true;scene.cmds.push_back(cmd);
    auto defaults=[](fx::CreativeType type) {
        for(const auto& spec:fx::creativeCatalog()) if(spec.type==type) return fx::creativeDefaults(spec);
        return fx::CreativePass{};
    };
    auto bloom=defaults(fx::CreativeType::Bloom);
    bloom.params={{1.8f,18,.48f,.2f,1,0}};
    auto wide=bloom;wide.params[0]=3.6f;wide.params[1]=56;wide.params[2]=.3f;
    auto pink=defaults(fx::CreativeType::ColourWash);pink.color={{1,.07f,.42f}};pink.params[2]=0;
    auto blue=pink;blue.color={{.05f,.38f,1}};
    auto halo=wide;halo.params[5]=1;
    const std::vector<std::pair<std::string,std::vector<fx::CreativePass>>> views={
        {"01-base",{}},{"02-bloom-suave",{bloom}},{"03-bloom-amplio",{wide}},
        {"04-rosa",{pink,wide}},{"05-azul",{blue,wide}},{"06-solo-halo",{halo}}};
    std::vector<unsigned char> baseline;
    const auto render=[&](const auto& passes,std::vector<unsigned char>& pixels) {
        if(!renderer.beginOffscreenFrame(w,h)) return false;
        renderer.beginFrame(w,h,0,0,0);renderer.draw(scene,ViewportTransform{},w,h);
        bool ok=true;
        for(const auto& pass:passes) {
            GlRenderer::VisualizerPostProcess state;state.creative=pass;
            ok=renderer.applyVisualizerPostProcess(state,0,0,w,h,w,h) && ok;
        }
        return renderer.endOffscreenFrame(pixels) && ok;
    };
    for(const auto& view:views) {
        std::vector<unsigned char> rgba,replay;
        if(!render(view.second,rgba) || !render(view.second,replay) || rgba!=replay || rgba.size()!=w*h*4) return false;
        if(view.second.empty()) baseline=rgba;
        else if(rgba==baseline) return false;
        if(!stbi_write_png((folder/(view.first+".png")).u8string().c_str(),w,h,4,rgba.data(),w*4)) return false;
    }
    std::ofstream info(folder/"README.txt",std::ios::binary);
    info<<"FML GPU gallery - 1280 x 720\nActual offscreen output of GlRenderer. Procedural test card, not an imported song or mod.\n"
        <<"01 base; 02 Bloom (strength 1.8, radius 18, threshold .48); 03 Bloom (3.6, 56, .30).\n"
        <<"04 Colour Wash pink + wide Bloom; 05 Colour Wash blue + wide Bloom; 06 glow-only.\n"
        <<"Every frame was rendered twice and checked for identical pixels. This is not a screenshot of the editor UI.\n";
    return bool(info);
}
