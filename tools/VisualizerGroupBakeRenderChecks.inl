// Included in workspaceCaptureSelfCheck: actual OpenGL export path, not a mock.
{
    VisualizerEditor demo;demo.resetProject(10000,false);demo.m_canvasWidth=640;demo.m_canvasHeight=360;
    demo.m_orderedEffects=true;demo.m_background={{.06f,.025f,.1f,1}};
    const auto source=outputDirectory/"bake-source.png";
    std::vector<unsigned char> pixels(80*60*4);
    for(int y=0;y<60;++y)for(int x=0;x<80;++x) {
        const size_t p=(y*80+x)*4;pixels[p]=240;pixels[p+1]=static_cast<unsigned char>(60+x*2);
        pixels[p+2]=static_cast<unsigned char>(25+y);pixels[p+3]=(x/10+y/10)%2 ? 160:255;
    }
    verify(stbi_write_png(source.string().c_str(),80,60,4,pixels.data(),80*4)!=0,"write textured alpha bake fixture");
    Layer image;image.type=LayerType::Image;image.id=demo.m_nextId++;image.source=source.u8string();
    image.x=280;image.y=170;image.naturalWidth=80;image.naturalHeight=60;image.endMs=10000;
    const int first=image.id;demo.m_layers.push_back(image);image.id=demo.m_nextId++;image.x+=40;image.y+=24;image.opacity=.65f;
    const int second=image.id;demo.m_layers.push_back(image);
    demo.applyGroupMove({first,second},-1,true,"Translation bake / overlapping alpha");
    const int id=demo.m_layers[demo.m_selected].id;
    demo.m_layers[demo.m_selected].x+=32;demo.m_layers[demo.m_selected].y-=16;
    const auto original=demo.serializeDocumentText();
    std::vector<unsigned char> before,after;
    verify(demo.renderFrameRgba(host,2500,640,360,before),"render group before translation bake");
    demo.ungroupSelected();
    verify(demo.layerIndexById(id)<0,"GPU fixture actually removes the translated group");
    verify(demo.renderFrameRgba(host,2500,640,360,after),"render images after translation bake");
    int maximum=255;double mean=255;
    if(!before.empty() && before.size()==after.size()) {
        maximum=0;mean=0;
        for(size_t i=0;i<before.size();++i){const int d=std::abs(int(before[i])-int(after[i]));maximum=std::max(maximum,d);mean+=d;}
        mean/=before.size();
    }
    std::printf("BAKE PIXELS: max=%d mean=%.6f at 640x360\n",maximum,mean);
    verify(maximum<=2,"translation bake preserves native pixels within RGBA8 compositing tolerance");
    verify(before.size()==640*360*4 && stbi_write_png((outputDirectory/"bake-before.png").string().c_str(),640,360,4,before.data(),640*4)!=0,"save bake before image");
    verify(after.size()==640*360*4 && stbi_write_png((outputDirectory/"bake-after.png").string().c_str(),640,360,4,after.data(),640*4)!=0,"save bake after image");
    const auto baked=demo.serializeDocumentText();
    for(float at:{0.f,4999.f,9999.f}) {
        demo.applyDocumentText(original);verify(demo.renderFrameRgba(host,at,640,360,before),"bake original timeline sample");
        demo.applyDocumentText(baked);verify(demo.renderFrameRgba(host,at,640,360,after),"bake flattened timeline sample");
        int difference=255;if(before.size()==after.size() && !before.empty()) {
            difference=0;for(size_t i=0;i<before.size();++i)difference=std::max(difference,std::abs(int(before[i])-int(after[i])));
        }
        verify(difference<=2,"translation bake is stable after seek and document reload");
    }
    demo.releaseLayerResources(&renderer);
}
