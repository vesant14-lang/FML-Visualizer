#include "Visualizer.hpp"
#include "UiText.hpp"
#include "../fml_core/VisualSoftFilters.hpp"

namespace fml {
bool VisualizerEditor::usesClipMotion() const {
    const auto newParticles=[](const auto& e){return e.particleDesign.turbulence!=0 || e.particleDesign.turbulenceHz!=1 || std::any_of(e.keys.begin(),e.keys.end(),[](const auto& k){return int(k.property)>=39;}) || std::any_of(e.parameterAudio.begin(),e.parameterAudio.end(),[](const auto& p){return p.property>=39;}) || std::any_of(e.patternLinks.begin(),e.patternLinks.end(),[](const auto& p){return p.property>=39;});};
    for(const auto& e:m_masterEffects)if(newParticles(e))return true;
    for(const auto& l:m_layers)for(const auto& e:l.effects)if(newParticles(e))return true;
    const auto routed=[](const auto& links){return std::any_of(links.begin(),links.end(),[](const auto& p){return p.sourceMode!=0;});};
    for(const auto& l:m_layers)if(l.videoTime.rate<0 || std::any_of(l.videoTime.keys.begin(),l.videoTime.keys.end(),[](const auto& k){return k.easing!=0 || k.rate<0;}))return true;
    for(const auto& e:m_masterEffects)if(routed(e.parameterAudio))return true;
    for(const auto& l:m_layers){if(routed(l.parameterAudio))return true;for(const auto& e:l.effects)if(routed(e.parameterAudio))return true;}
    return std::any_of(m_layers.begin(),m_layers.end(),[](const auto& l){return l.clipMotion.active() || l.clipMotion.fixedEnvelope || l.transition.type;});
}
const char* VisualizerEditor::transitionError(const Layer& target) const {
    const int source=layerIndexById(target.transition.sourceId),index=layerIndexById(target.id);
    if(source<0)return "Choose the outgoing clip for this transition.";
    const auto& l=m_layers[source];
    if(source>=index || l.parentGroupId!=target.parentGroupId)return "The outgoing clip must be below this clip and share its parent.";
    if(l.type==LayerType::Audio || l.audioGroup || l.maskOnly || !l.visible || l.blend!=BlendMode::Normal || target.blend!=BlendMode::Normal)
        return "Transitions require visible video layers with Normal blending.";
    if(l.startMs>target.startMs || l.endMs<=target.startMs || target.endMs<=target.startMs)
        return "The clips need an overlap. Move the incoming clip earlier or create an overlap.";
    return nullptr;
}
float VisualizerEditor::transitionEnd(const Layer& l) const {
    const int i=layerIndexById(l.transition.sourceId);
    return i<0?l.startMs:std::min({l.startMs+l.transition.durationMs,l.endMs,m_layers[i].endMs});
}
bool VisualizerEditor::createTransitionOverlap(int id) {
    const int i=layerIndexById(id);if(i<0 || layerEditingLocked(id))return false;
    auto& l=m_layers[i];const int s=layerIndexById(l.transition.sourceId);
    if(s<0 || s>=i || m_layers[s].parentGroupId!=l.parentGroupId)return false;
    if(l.type==LayerType::Group && std::any_of(m_layers.begin(),m_layers.end(),[&](const auto& x){return descendantOf(x.id,id) && layerEditingLocked(x.id);}))return false;
    const auto& source=m_layers[s];
    const float overlap=std::min({l.transition.durationMs,l.endMs-l.startMs,source.endMs-source.startMs});
    const float start=source.endMs-overlap,delta=start-l.startMs;
    const int parent=layerIndexById(l.parentGroupId);
    if(overlap<1 || start<0 || (parent>=0 && (start<m_layers[parent].startMs || l.endMs+delta>m_layers[parent].endMs)))return false;
    pushUndoSnapshot(uiText("Edit"));l.startMs+=delta;l.endMs+=delta;shiftLayerContent(l,delta);
    markDirty();pushUndoSnapshot(uiText("Create transition overlap"));m_changedSinceSnapshot=false;return true;
}
bool VisualizerEditor::canSplitTransition(int index,float at) {
    const auto& target=m_layers[index];
    for(const auto& l:m_layers)if(l.transition.type && (l.id==target.id || l.transition.sourceId==target.id)) {
        if(at>l.startMs && at<transitionEnd(l)) {
            m_status=uiText("Split outside the transition overlap, or disable the transition first.");return false;
        }
    }return true;
}
void VisualizerEditor::appendClipMotion(VisualizerHost& host,ImDrawList* draw,const Layer& l,
        const ImVec2& origin,float fit,float at,int width,int height,std::vector<CanvasHit>* hits,CanvasSelection* selection) {
    if(!host.renderer)return;
    const bool audition=m_phasePreviewRendering && l.id==m_phasePreviewOwner;
    auto weights=viz::motionWeights(l.clipMotion,l.startMs,l.endMs,at);
    auto phases=l.clipMotion.phases;
    if(audition){weights={};if(m_phasePreviewPart>=0 && m_phasePreviewPart<3){phases[m_phasePreviewPart]=m_phasePreviewSample;weights[m_phasePreviewPart]=m_phasePreviewProgress;}}
    float x=0,y=0,scale=1,rotation=0,opacity=1;
    PostProcessState post;post.preserveAlpha=true;
    const auto look=[&](const viz::PhaseLook& p,float weight) {
        if(weight<=0)return;
        if(p.blur>0)post.creative.push_back(fx::normalizedBlurPass(p.blur*weight,1,1,1,0));
        if(p.bloom>0)post.creative.push_back(fx::softGlowPass(24,p.bloom*weight,.5f,.25f,1,1,p.color));
        if(p.flash>0){fx::CreativePass flash;flash.type=fx::CreativeType::ColourWash;flash.mix=p.flash*weight;flash.params={{1,1,1,0,0,0}};flash.color=p.color;post.creative.push_back(flash);}
        post.chromaticPx+=p.chromatic*weight;
    };
    for(int i=0;i<3;++i)if(weights[i]>0) {
        const auto& p=phases[i];const float w=weights[i];
        x+=p.x*w;y+=p.y*w;scale*=1+(p.scale-1)*w;rotation+=p.rotation*w;opacity*=1+(p.opacity-1)*w;
        look(p.look,w);
    }
    const int transition=audition?(m_phasePreviewPart==3?m_phasePreviewTransition:0):l.transition.type;
    if(transition && (audition || !transitionError(l))) {
        const float progress=audition?m_phasePreviewProgress:std::clamp((at-l.startMs)/std::max(1.f,transitionEnd(l)-l.startMs),0.f,1.f);
        const float t=viz::motionEase(progress,audition?m_phasePreviewSample.easing:l.transition.easing),w=1-t;
        if(transition==1)opacity*=t;
        if(transition==2)x+=w*m_canvasWidth;
        if(transition==3)y+=w*m_canvasHeight;
        if(transition==4){scale*=1+.35f*w;opacity*=t;}
        // Transition effects peak at the join and are neutral at either end.
        look(l.transition.look,4*t*(1-t));
    }
    const bool transform=std::abs(x)+std::abs(y)+std::abs(scale-1)+std::abs(rotation)+std::abs(opacity-1)>.00001f;
    if(transform) {
        const auto base=evaluateCanvasLayer(l,at);
        fx::CreativePass p;p.type=fx::CreativeType::Affine;p.mix=1;
        p.params={{x,y,std::max(.01f,scale),rotation*.01745329252f,base.x/std::max(1,m_canvasWidth),base.y/std::max(1,m_canvasHeight)}};p.color={{opacity,1,1}};
        // Transform last, so a fully transparent entrance cannot leak bloom.
        post.creative.push_back(p);
        const auto matrix=viz::Affine2D::around(origin.x+base.x*fit,origin.y+base.y*fit,x*fit,y*fit,scale,scale,p.params[3]);
        if(hits)for(auto& hit:*hits)if(m_layers[hit.index].id==l.id || descendantOf(m_layers[hit.index].id,l.id)) {
            std::vector<CanvasHit> one{hit};transformGroupGeometry(matrix,&one,nullptr);hit=one.front();
        }
        if(selection && m_selected>=0 && (m_layers[m_selected].id==l.id || descendantOf(m_layers[m_selected].id,l.id)))transformGroupGeometry(matrix,nullptr,selection);
    }
    if(post.creative.empty() && post.chromaticPx<=0)return;
    post.active=true;m_layerPostContexts.emplace_back();auto& ctx=m_layerPostContexts.back();ctx.state=std::move(post);
    configurePostContext(host,ctx,origin,fit,width,height);
    draw->AddCallback(postProcessDrawCallback,&ctx);draw->AddCallback(ImDrawCallback_ResetRenderState,nullptr);
}
void VisualizerEditor::drawClipMotionTimeline(const Layer& l,ImDrawList* draw,float left,float right,float top,float bottom,float pxMs) {
    if(!l.clipMotion.active() && !l.transition.type)return;
    const auto w=viz::motionWindow(l.clipMotion,l.startMs,l.endMs);
    draw->PushClipRect({left,top},{right,bottom},true);
    const auto strip=[&](float a,float b,ImU32 color,float offset){if(b>a)draw->AddRectFilled({left+(a-l.startMs)*pxMs,bottom-offset-3},{left+(b-l.startMs)*pxMs,bottom-offset},color);};
    if(l.clipMotion.phases[0].enabled)strip(w.start,w.inEnd,IM_COL32(87,216,174,255),0);
    if(l.clipMotion.phases[1].enabled)strip(w.inEnd,w.outStart,IM_COL32(134,174,255,255),0);
    if(l.clipMotion.phases[2].enabled)strip(w.outStart,w.end,IM_COL32(238,162,104,255),0);
    if(l.transition.type)strip(l.startMs,transitionError(l)?std::min(l.endMs,l.startMs+l.transition.durationMs):transitionEnd(l),transitionError(l)?IM_COL32(255,85,80,255):IM_COL32(225,128,248,255),4);
    draw->PopClipRect();
}
}
