// Storage foundation exercised with actual GPU-produced transparent frames.
// This is a test adapter, NOT the editor's group replacement/playback path.
{
    VisualizerEditor scene;scene.resetProject(3000,false);scene.m_canvasWidth=320;scene.m_canvasHeight=180;
    scene.m_orderedEffects=true;scene.m_background={{0,0,0,0}};scene.addGradient();
    const int child=scene.m_layers.back().id;
    scene.m_layers.back().x=160;scene.m_layers.back().y=90;scene.m_layers.back().scaleX=.6f;scene.m_layers.back().scaleY=.6f;
    scene.m_layers.back().color={{1,.1f,.03f,.6f}};scene.m_layers.back().gradientColor={{.05f,.6f,1,.3f}};
    auto bloom=scene.makeEffect(EffectType::Bloom,0,3000);bloom.audioBand=EffectAudioBand::Off;bloom.beatSync=false;
    bloom.amount=.2f;bloom.bloomMultipass=true;bloom.params[1]=8;scene.m_layers.back().effects={bloom};
    check(scene.applyGroupMove({child},-1,true,"Editable baked test",true),"disk bake GPU fixture creates an editable compound");
    auto& group=scene.m_layers[scene.m_selected];group.rotation=12;
    auto hue=scene.makeEffect(EffectType::HSV,0,3000);hue.audioBand=EffectAudioBand::Off;hue.beatSync=false;
    hue.keys={{EffectProperty::ParameterA,1000,0,0},{EffectProperty::ParameterA,1100,180,0}};
    group.effects={hue};
    const auto snapshot=scene.serializeDocumentText();
    const auto root=std::filesystem::absolute(dir/"bake-gpu");std::error_code bakeError;
    const bool created=std::filesystem::create_directory(root,bakeError);
    viz::BakeJob job;const viz::BakeSpec spec{320,180,60,1,1000000,1050000};
    check(created && job.begin(root,"animated-compound",spec,snapshot),"GPU bake admits three lossless frames under the explicit budget");
    const auto identity=[&]{return scene.serializeDocumentText();};
    const auto render=[&](double at,std::uint32_t w,std::uint32_t h,std::vector<unsigned char>& pixels) {
        return scene.renderFrameRgba(host,float(at),int(w),int(h),pixels);
    };
    bool completed=true;
    for(int frame=0;frame<3;++frame)completed=(job.step(identity,render)==(frame<2?viz::BakeState::Pending:viz::BakeState::Complete))&&completed;
    check(completed && job.completedFrames()==3,"GPU bake yields between frames and publishes exactly once");
    viz::BakeReader stored;check(stored.open(root,"animated-compound",spec,snapshot),"GPU bake reopens after writer closure");
    std::vector<unsigned char> disk,live,first,last;
    bool parity=true;const auto timing=viz::planBake(spec,snapshot.size());
    for(int frame:{2,0,1}) {
        const bool ok=stored.read(frame,disk) && render(timing->timeMs(frame),320,180,live);
        parity=ok && disk==live && parity;
        if(frame==0)first=disk;if(frame==2)last=disk;
    }
    check(parity,"random-seek disk frames exactly match live Bloom and HSV animation");
    bool clear=false,translucent=false;
    for(std::size_t i=3;i<first.size();i+=4){clear=clear || first[i]==0;translucent=translucent || (first[i]>0 && first[i]<255);}
    check(clear && translucent,"GPU bake keeps transparent and partially transparent pixels");
    check(!first.empty() && first!=last,"bake stores genuinely different animated frames rather than a still");
    check(scene.serializeDocumentText()==snapshot,"disk baking test leaves source layers and effects editable and unchanged");
    check(!first.empty() && stbi_write_png((dir/"bake-alpha-first.png").u8string().c_str(),320,180,4,first.data(),320*4)!=0 &&
          !last.empty() && stbi_write_png((dir/"bake-alpha-last.png").u8string().c_str(),320,180,4,last.data(),320*4)!=0,
          "native transparent bake comparison images saved");
    stored.close();scene.releaseLayerResources(&renderer);
}
