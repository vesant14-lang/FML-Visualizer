// Included inside groupEditingSelfCheck, sharing its reporting callback.
{
    resetProject(10000,false);m_canvasWidth=640;m_canvasHeight=360;m_orderedEffects=true;
    Layer image;image.id=m_nextId++;image.type=LayerType::Image;image.source="translation-check.png";
    image.x=240;image.y=150;image.naturalWidth=80;image.naturalHeight=60;image.endMs=10000;
    const int imageId=image.id;m_layers.push_back(image);
    image.id=m_nextId++;image.x=290;image.opacity=.65f;const int secondId=image.id;m_layers.push_back(image);
    applyGroupMove({imageId,secondId},-1,true,"Static images");
    const int id=m_layers[m_selected].id;m_layers[m_selected].x+=32;m_layers[m_selected].y-=16;
    resetHistory();const auto original=serializeDocumentText();
    ungroupSelected();
    check(layerIndexById(id)<0 && m_layers[layerIndexById(imageId)].x==272 &&
          m_layers[layerIndexById(imageId)].y==134 && m_layers[layerIndexById(secondId)].x==322,
          "static group translation transfers to every image exactly once");
    const auto baked=serializeDocumentText();undo();
    check(serializeDocumentText()==original,"visual translation bake is one undo transaction");
    redo();check(serializeDocumentText()==baked,"visual translation bake redo restores images");
    check(applyDocumentText(baked) && serializeDocumentText()==baked,"baked image positions survive save and reopen");
    const auto reject=[&](const auto& configure,const char* name) {
        applyDocumentText(original);selectLayer(layerIndexById(id));
        configure(m_layers[m_selected],m_layers[layerIndexById(imageId)]);
        const auto before=serializeDocumentText();ungroupSelected();
        check(serializeDocumentText()==before,name);
    };
    reject([](auto& g,auto&){g.x+=.5f;},"fractional group movement stays grouped");
    reject([](auto& g,auto&){g.rotation=15;},"rotated group requires future raster bake");
    reject([](auto& g,auto&){g.scaleX=2;},"nonuniform group scale stays grouped");
    reject([](auto& g,auto&){g.opacity=.5f;},"group opacity is not distributed over overlapping images");
    reject([](auto&,auto& c){c.x=20;},"bake rejects pixels clipped before moving");
    reject([](auto&,auto& c){c.x=590;},"bake rejects pixels clipped after moving");
    reject([](auto&,auto& c){c.naturalWidth=0;},"bake requires known source dimensions");
    reject([](auto&,auto& c){c.autoFit=true;},"autofit bounds are included in bake validation");
    reject([](auto&,auto& c){c.canvasAnchor=1;},"anchored image cannot silently change reference frame");
    reject([](auto&,auto& c){c.tracks[int(LayerProperty::X)].keys={{0,240,0},{500,300,0}};},"animated child rejects the entire bake");
    reject([&](auto&,auto& c){c.effects={makeEffect(EffectType::Bloom,0,10000)};},"child bloom cannot cross a removed clipping boundary");
    reject([](auto&,auto& c){c.mask.mode=3;},"masked child retains its parent canvas");
    reject([](auto&,auto& c){c.depth=10;},"projected child stays grouped");
    reject([](auto&,auto& c){c.locked=true;},"bake respects child locks");
    reject([&](auto&,auto&){m_masterEffects={makeEffect(EffectType::Camera3D,0,10000)};},"master camera prevents incorrect screen-space baking");
    reject([&](auto& g,auto& c){g.x=320;g.y=180;c.blend=BlendMode::Screen;},"identity ungroup retains isolated child blending");
    reject([&](auto& g,auto&){g.x=320;g.y=180;m_channels[g.channel].enabled=false;},"identity ungroup cannot reveal a disabled group channel");
    reject([&](auto&,auto&){m_orderedEffects=false;},"legacy rendering refuses translation bake");
    reject([&](auto& g,auto&){Layer target;target.id=m_nextId++;target.transition.type=1;target.transition.sourceId=g.id;m_layers.push_back(target);},
           "ungroup does not leave a dangling transition source");
}
