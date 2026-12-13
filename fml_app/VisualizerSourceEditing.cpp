#include "Visualizer.hpp"
#include "UiText.hpp"
#include <filesystem>
#include <cmath>
namespace fml {
bool VisualizerEditor::placeSourceRange(VisualizerHost& host,const std::string& source,bool video,int audio,const viz::SourceRange& range) {
    if(m_export.running||!range.valid()||range.length()<1 || (video&&audio>=0)){
        m_status=uiText("Choose a valid source range of at least 1 ms.");return false;
    }
    if(audio>=0 && audio>=int(m_audioTrackNames.size()))return false;
    if(audio<0 && !video)return false;
    if(video&&!validateMediaImport(source))return false;
    const float start=std::max(0.f,m_playheadMs),end=start+float(range.length());
    if(!std::isfinite(end)||end>viz::PatternProject::maxTimeMs)return false;
    const int parent=compoundScope(),parentIndex=layerIndexById(parent);
    if(parentIndex>=0){
        const auto& p=m_layers[parentIndex];
        if(layerEditingLocked(parent)||p.audioGroup!=(audio>=0)||start<p.startMs || end>p.endMs){
            m_status=uiText("The selected source range does not fit this unlocked compound. Return to the main timeline or shorten the range.");return false;
        }
    }
    Layer layer;layer.id=m_nextId;layer.type=video?LayerType::Video:LayerType::Audio;
    layer.parentGroupId=parent;layer.startMs=start;layer.endMs=end;layer.audioSourceMs=float(range.inMs);
    layer.x=m_canvasWidth*.5f;layer.y=m_canvasHeight*.5f;layer.channel=video?1:0;
    auto library=m_mediaLibrary;
    if(video){
        layer.name=std::filesystem::u8path(source).stem().u8string();layer.source=source;layer.videoDurationMs=range.durationMs;layer.autoFit=true;
        layer.videoTexture="fml-visualizer-video://"+std::to_string(layer.id);layer.audioTrack=-1;
        if(!library.remember(source,true))return false;
    }else{layer.name=m_audioTrackNames[audio];layer.audioTrack=audio;}
    m_layers.reserve(m_layers.size()+1);
    pushUndoSnapshot(uiText("Edit"));m_layers.push_back(std::move(layer));++m_nextId;m_mediaLibrary=std::move(library);
    if(audio>=0)m_editorSourceBounds[audio]=range.durationMs;
    m_durationMs=std::max(m_durationMs,double(end));selectLayer(int(m_layers.size())-1);markDirty();
    pushUndoSnapshot(uiText("Insert selected source range"));m_changedSinceSnapshot=false;
    m_status=uiText("Selected source range placed at the playhead. The original file is unchanged.");return true;
}
}
