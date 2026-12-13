#include "Visualizer.hpp"
#include <algorithm>
#include <cmath>
namespace fml {
void VisualizerEditor::groupCanvasGeometry(int index,const ImVec2& origin,float fit,float atMs,
        std::vector<CanvasHit>* hits,CanvasSelection* selection) const {
    const auto state=evaluateCanvasLayer(m_layers[index],atMs);
    const ImVec2 pivot(origin.x+state.x*fit,origin.y+state.y*fit);
    const float angle=state.rotation*.01745329252f,c=std::cos(angle),s=std::sin(angle);
    const float halfW=m_canvasWidth*fit*state.scaleX*.5f,halfH=m_canvasHeight*fit*state.scaleY*.5f;
    const auto point=[&](float x,float y){return ImVec2(pivot.x+x*c-y*s,pivot.y+x*s+y*c);};
    CanvasSelection box;box.valid=true;box.center=box.position=pivot;box.radians=angle;
    box.unitW=m_canvasWidth*fit;box.unitH=m_canvasHeight*fit;box.scaleX=state.scaleX;box.scaleY=state.scaleY;
    box.corners[0]=point(-halfW,-halfH);box.corners[1]=point(halfW,-halfH);
    box.corners[2]=point(halfW,halfH);box.corners[3]=point(-halfW,halfH);
    box.sides[0]=point(0,-halfH);box.sides[1]=point(halfW,0);
    box.sides[2]=point(0,halfH);box.sides[3]=point(-halfW,0);
    box.rotateHandle=point(0,-halfH-26);
    ImVec2 lo=box.corners[0],hi=lo;
    for(const auto& p:box.corners) {lo.x=std::min(lo.x,p.x);lo.y=std::min(lo.y,p.y);hi.x=std::max(hi.x,p.x);hi.y=std::max(hi.y,p.y);}
    if(hits) hits->push_back({index,lo,hi,pivot});
    if(selection && index==m_selected) *selection=box;
}
void VisualizerEditor::transformGroupGeometry(const viz::Affine2D& matrix,std::vector<CanvasHit>* hits,CanvasSelection* selection) const {
    const auto move=[&](ImVec2 p){const auto v=matrix.point(p.x,p.y);return ImVec2(v[0],v[1]);};
    if(hits) for(auto& hit:*hits) {
        const ImVec2 corners[]={move(hit.minimum),move({hit.maximum.x,hit.minimum.y}),move(hit.maximum),move({hit.minimum.x,hit.maximum.y})};
        hit.pivot=move(hit.pivot);hit.minimum=hit.maximum=corners[0];
        for(const auto& p:corners) {hit.minimum.x=std::min(hit.minimum.x,p.x);hit.minimum.y=std::min(hit.minimum.y,p.y);hit.maximum.x=std::max(hit.maximum.x,p.x);hit.maximum.y=std::max(hit.maximum.y,p.y);}
        hit.parentTransform=matrix*hit.parentTransform;
    }
    if(selection && selection->valid) {
        selection->center=move(selection->center);selection->position=move(selection->position);
        selection->rotateHandle=move(selection->rotateHandle);
        for(auto& p:selection->corners) p=move(p);
        for(auto& p:selection->sides) p=move(p);
        selection->parentTransform=matrix*selection->parentTransform;
    }
}
VisualizerEditor::CanvasSelection VisualizerEditor::localCanvasSelection(const CanvasSelection& source) const {
    auto result=source;const auto inverse=source.parentTransform.inverse();
    if(!inverse) {result.valid=false;return result;}
    transformGroupGeometry(*inverse,nullptr,&result);return result;
}
std::array<float,2> VisualizerEditor::canvasLayerDelta(int id,float x,float y,float atMs,bool inverse) const {
    viz::Affine2D matrix;
    const auto cached=m_canvasParentTransforms.find(id);
    if(cached!=m_canvasParentTransforms.end() && std::abs(m_compositionAtMs-atMs)<.01f) matrix=cached->second;
    else {
        const int index=layerIndexById(id);int parent=index>=0 ? m_layers[index].parentGroupId : -1;
        for(int depth=0;parent>=0 && depth<16;++depth) {
            const int i=layerIndexById(parent);if(i<0) return {{0,0}};
            const auto s=evaluateCanvasLayer(m_layers[i],atMs);
            matrix=viz::Affine2D::around(m_canvasWidth*.5f,m_canvasHeight*.5f,s.x-m_canvasWidth*.5f,s.y-m_canvasHeight*.5f,
                s.scaleX,s.scaleY,s.rotation*.01745329252f)*matrix;
            parent=m_layers[i].parentGroupId;
        }
    }
    if(inverse) {
        const auto inv=matrix.inverse();if(!inv) return {{0,0}};
        const auto legacy=viz::compositionDelta(x,y,m_compositionScale,m_compositionRotation,true);
        return inv->vector(legacy[0],legacy[1]);
    }
    const auto p=matrix.vector(x,y);
    return viz::compositionDelta(p[0],p[1],m_compositionScale,m_compositionRotation,false);
}
int VisualizerEditor::pickCanvasLayer(const std::vector<CanvasHit>& hits,ImVec2 mouse,bool deep) const {
    const auto contains=[&](const auto& h){return mouse.x>=h.minimum.x && mouse.x<=h.maximum.x && mouse.y>=h.minimum.y && mouse.y<=h.maximum.y;};
    for(auto it=hits.rbegin();it!=hits.rend();++it) {
        if(!contains(*it)) continue;
        const auto& layer=m_layers[it->index];
        if(!compoundScopeContains(layer.id)) continue;
        if(layer.type==LayerType::Group) {
            if(deep) continue; // Alt reaches a child without breaking the group.
            if(m_selected>=0 && descendantOf(m_layers[m_selected].id,layer.id))
                for(const auto& selected:hits) if(selected.index==m_selected && contains(selected)) return m_selected;
        }
        return it->index;
    }
    return -1;
}
} // namespace fml
