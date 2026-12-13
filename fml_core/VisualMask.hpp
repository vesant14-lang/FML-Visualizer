#pragma once
namespace fml::viz {
// Persistent editor parameters, independent of OpenGL. Modes are append-only.
struct LayerMask {
    int mode=0; // Off, layer alpha, layer luminance, ellipse, rectangle
    int sourceId=-1;
    bool inverted=false;
    float feather=0,amount=1;
    float centerX=.5f,centerY=.5f,width=.7f,height=.7f,rotation=0;
};
}
