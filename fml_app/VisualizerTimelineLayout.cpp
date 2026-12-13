#include "Visualizer.hpp"
#include "UiText.hpp"
#include "../fml_core/VisualTimelineScope.hpp"
#include "../../third_party/json.hpp"
namespace fml {
viz::TimelineLayout VisualizerEditor::timelineLayout(float rowHeight,float effectHeight) const {
    std::vector<viz::ScopedTimelineLayer> all;all.reserve(m_layers.size());
    std::vector<int> indices;
    for(int i=0;i<int(m_layers.size());++i) {
        const auto& l=m_layers[i];all.push_back({{l.id,l.parentGroupId,l.track,int(l.effects.size()),
            l.type==LayerType::Group && !l.compound,l.compound || l.groupCollapsed,l.timelineExpanded},l.compound});
    }
    const auto nodes=viz::timelineScope(all,m_compoundScope,indices);
    auto separated=nodes;std::map<std::pair<int,bool>,int> trackIds;
    for(size_t i=0;i<separated.size();++i)if(separated[i].track>=0){
        const auto& l=m_layers[indices[i]];const auto key=std::make_pair(separated[i].track,l.type==LayerType::Audio||l.audioGroup);
        const auto inserted=trackIds.emplace(key,int(trackIds.size()));separated[i].track=inserted.first->second;
    }
    auto layout=viz::timelineLayout(separated,rowHeight,effectHeight);
    for(auto& row:layout.rows) row.index=indices[row.index];
    return layout;
}
void VisualizerEditor::drawTimelineNavigation() {
    drawCompoundNavigation();
    bool first=true;
    const auto button=[&](const char* caption) {
        const char* label=uiText(caption);
        const float width=ImGui::CalcTextSize(label).x+2*ImGui::GetStyle().FramePadding.x;
        if(!first && ImGui::GetItemRectMax().x+ImGui::GetStyle().ItemSpacing.x+width<=
            ImGui::GetWindowPos().x+ImGui::GetWindowContentRegionMax().x) ImGui::SameLine();
        first=false;return ImGui::SmallButton(label);
    };
    if(button("Fit document")) {
        m_timelineZoom=std::clamp(float(m_timelineViewWidth/std::max(1.,m_durationMs*.001)/85.),minTimelineZoom(),24.f);
        m_timelineFocusMs=0;
    }
    if(button("Go to playhead")) m_timelineFocusMs=m_playheadMs;
    const bool groups=std::any_of(m_layers.begin(),m_layers.end(),[](const auto& l){return l.type==LayerType::Group;});
    if(groups) {
        if(button("Fold groups")) {for(auto& l:m_layers) if(l.type==LayerType::Group) l.groupCollapsed=true;markDirty();}
        if(button("Unfold groups")) {for(auto& l:m_layers) if(l.type==LayerType::Group) l.groupCollapsed=false;markDirty();}
    }
    ImGui::BeginDisabled(m_selectedKeys.empty());
    if(button("Key timing")) {m_keyTimingOffset=0;m_keyTimingScale=1;m_keyTimingOpen=true;}
    ImGui::EndDisabled();
}
int VisualizerEditor::editingPhaseSelfCheck(std::string* report) {
    int failures=0;std::string log;
    const auto check=[&](bool ok,const char* name){log+=(ok ? "PASS: " : "FAIL: ")+std::string(name)+"\n";failures+=!ok;};
    resetProject(10000,false);m_canvasWidth=1280;m_canvasHeight=720;
    Layer group;group.type=LayerType::Group;group.id=m_nextId++;group.x=640;group.y=360;
    group.scaleX=.5f;group.scaleY=.25f;group.rotation=90;m_layers.push_back(group);m_selected=0;
    CanvasSelection box;std::vector<CanvasHit> hits;
    groupCanvasGeometry(0,{0,0},1,0,&hits,&box);
    check(box.valid && std::abs(box.corners[0].x-730)<.01f && std::abs(box.corners[0].y-40)<.01f &&
        box.unitW==1280 && box.scaleX==.5f,"group handles match anisotropic scale and rotation");
    m_layers[0].groupCollapsed=true;
    const auto folded=serializeDocumentText();
    check(applyDocumentText(folded) && m_layers[0].groupCollapsed,"group folding persists");
    resetProject(10000,false);addText();addText();
    const int first=m_layers[0].id,second=m_layers[1].id,property=int(LayerProperty::X);
    m_layers[0].tracks[property].keys={{100,12,1},{300,42,8}};
    m_layers[1].tracks[property].keys={{100,1,0},{400,2,0}};
    auto fx=makeEffect(EffectType::Bloom,0,10000);fx.keys={{EffectProperty::Amount,100,.4f,1}};
    m_masterEffects={fx};m_selectedKeys={{first,-1,property,100},{first,-1,property,300},{-1,fx.id,int(EffectProperty::Amount),100}};
    resetHistory();
    check(retimeSelectedKeys(100,2),"batch key timing across a layer and MASTER");
    check(m_layers[0].tracks[property].keys[0].atMs==200 && m_layers[0].tracks[property].keys[1].atMs==600 &&
        m_layers[0].tracks[property].keys[1].value==42 && m_layers[0].tracks[property].keys[1].easing==8 &&
        m_masterEffects[0].keys[0].atMs==200,"retiming preserves values, curves and relative timing");
    undo();check(m_layers[0].tracks[property].keys[0].atMs==100 && m_masterEffects[0].keys[0].atMs==100,"one undo restores every retimed owner");
    m_selectedKeys={{second,-1,property,100}};const auto before=serializeDocumentText();
    check(!retimeSelectedKeys(300,1) && serializeDocumentText()==before,"retiming collisions leave document untouched");
    m_layers[1].locked=true;const auto locked=serializeDocumentText();
    m_selectedKeys={{first,-1,property,100},{second,-1,property,100}};
    check(!retimeSelectedKeys(20,1) && serializeDocumentText()==locked,"locked owner cancels entire batch");
    m_layers[1].locked=false;m_layers[0].text="Keep this title";m_layers[0].fontSource="mod://font.ttf";
    const auto original=serializeDocumentText();const auto oldKeys=m_layers[0].tracks[property].keys;
    for(int style=0;style<5;++style) {
        resetHistory();
        check(applyTextStyle(first,style),"text style is applicable");
        check(m_layers[0].text=="Keep this title" && m_layers[0].fontSource=="mod://font.ttf" &&
            m_layers[0].tracks[property].keys[0].atMs==oldKeys[0].atMs &&
            m_layers[0].tracks[property].keys[1].value==oldKeys[1].value,"text style preserves content, font and keys");
        undo();check(serializeDocumentText()==original,"one undo restores text style");
    }
    addImage("missing-original.png");
    const auto missing=serializeDocumentText();
    replaceMediaSource("missing-original.png",false,"");
    check(serializeDocumentText()==missing,"invalid relink preserves document and media library");
    #include "../tools/VisualizerEditorOperationChecks.inl"
    if(report) *report=log;return failures;
}
}
