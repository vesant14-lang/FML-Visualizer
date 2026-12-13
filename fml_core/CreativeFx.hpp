#pragma once

#include <array>
#include <cmath>
#include <vector>

namespace fml::fx {

// Stable append-only IDs, independent of the editor and of the rendering API.
enum class CreativeType {
    None, Bloom, RadialBlur, DirectionalBlur, Shockwave, Liquid,
    Kaleidoscope, Posterize, Duotone, Halftone, Exposure, Emboss, Swirl, Affine,
    ClassicFinish, TextShape,
    // Se anade al final: el numero entra en el nombre del programa de shader.
    Perspective, Vibrance, ChromaKey, LensDistortion,
    ColorBalance, Negative, Solarize, EdgeOutline, Crosshatch, TiltShift, HexMosaic, ColourWash, BlackBars, TubeTV,
    Blur2D, // Internal pass only; does not consume an editor effect ID.
    DropShadow, HSV, Smudge, Starburst
};
struct CreativeParam {
    const char* name = nullptr;
    float initial = 0, min = 0, max = 1, step = .01f;
    const char* format = "%.2f";
    bool basic = false;
};
struct CreativeSpec {
    CreativeType type;
    const char* id;
    const char* name;
    const char* category;
    const char* detail;
    std::array<CreativeParam, 6> params;
    const char* colorLabel = nullptr;
    bool animated = false;
};
inline const std::vector<CreativeSpec>& creativeCatalog() {
    static const std::vector<CreativeSpec> list = {
        {CreativeType::Bloom,"bloom-threshold","Bloom","Light",
         "Extracts bright areas and spreads their light. Radius, threshold and knee are independent.",{{
            {"Light strength",1.2f,0,5,.01f,"%.2fx",true}, {"Radius",16,1,120,.2f,"%.1f px",true},
            {"Threshold",.65f,0,1,.005f,"%.3f",true}, {"Soft knee",.25f,.01f,1,.005f,"%.3f",true},
            {"Original light colour",1,0,1,.01f}, {"Glow only",0,0,1,.01f}}},"Light colour"},
        {CreativeType::RadialBlur,"radial-blur","Radial Blur","Focus",
         "Zoom streaks toward an editable centre. Does not require previous frames.",{{
            {"Reach",.08f,0,.5f,.002f,"%.3f",true}, {"Centre X",.5f,0,1,.005f},
            {"Centre Y",.5f,0,1,.005f}, {"Bias",0,-1,1,.01f}}}},
        {CreativeType::DirectionalBlur,"directional-blur","Directional Blur","Focus",
         "Weighted streaks at any angle, with an adjustable leading or trailing bias.",{{
            {"Distance",18,0,160,.2f,"%.1f px",true}, {"Angle",25,-180,180,.5f,"%.1f deg",true},
            {"Bias",0,-1,1,.01f}}}},
        {CreativeType::Shockwave,"shockwave","Shockwave","Distort",
         "An expanding ring distorts the actual image. Key Radius or enable Travel for motion.",{{
            {"Radius",.3f,0,2,.005f,"%.3f",true}, {"Width",.12f,.005f,.8f,.005f},
            {"Displacement",18,-100,100,.2f,"%.1f px",true}, {"Centre X",.5f,0,1,.005f},
            {"Centre Y",.5f,0,1,.005f}, {"Travel",0,0,2,.01f,"radii/s"}}}},
        {CreativeType::Liquid,"liquid-distortion","Liquid Distortion","Distort",
         "Smooth two-axis refraction driven by timeline time, not playback history.",{{
            {"Displacement",12,0,100,.2f,"%.1f px",true}, {"Wave frequency",5,.1f,30,.1f,"%.1f",true},
            {"Detail",.35f,0,1,.01f}, {"X influence",1,0,2,.01f}, {"Y influence",1,0,2,.01f}}},nullptr,true},
        {CreativeType::Kaleidoscope,"kaleidoscope","Kaleidoscope","Distort",
         "Repeats mirrored angular sectors, with rotation, scale and a movable centre.",{{
            {"Sectors",6,2,24,1,"%.0f",true}, {"Rotation",0,-180,180,.5f,"%.1f deg",true},
            {"Scale",1,.1f,4,.01f}, {"Centre X",.5f,0,1,.005f}, {"Centre Y",.5f,0,1,.005f}}}},
        {CreativeType::Posterize,"posterize","Posterize","Finish",
         "Reduces colour levels; optional ordered dithering softens banding without random flicker.",{{
            {"Levels",5,2,32,1,"%.0f",true}, {"Dither",.25f,0,1,.01f,"%.2f",true}}}},
        {CreativeType::Duotone,"duotone","Duotone","Finish",
         "Maps luminance between a shadow colour and a highlight colour, with editable balance.",{{
            {"Balance",.5f,.05f,.95f,.005f,"%.2f",true}, {"Contrast",1,.1f,3,.01f},
            {"Shadow red",.04f,0,1,.005f}, {"Shadow green",.02f,0,1,.005f},
            {"Shadow blue",.12f,0,1,.005f}}},"Highlight colour"},
        {CreativeType::Halftone,"halftone","Print Halftone","Finish",
         "Luminance controls the area of print dots on a rotated screen, with optional colour ink.",{{
            {"Dot spacing",7,2,40,.1f,"%.1f px",true}, {"Angle",15,-90,90,.5f,"%.1f deg",true},
            {"Soft edge",.08f,.01f,.3f,.005f}, {"Colour ink",0,0,1,.01f}}}},
        {CreativeType::Exposure,"exposure-gamma","Exposure / Gamma","Finish",
         "Exposure in stops, gamma and a soft highlight shoulder, blended with the original.",{{
            {"Exposure",.7f,-5,5,.01f,"%+.2f stops",true}, {"Gamma",1.1f,.2f,4,.01f,"%.2f",true},
            {"Highlight shoulder",.15f,0,1,.005f}}}},
        {CreativeType::Emboss,"emboss","Emboss","Light",
         "Directional relief from image luminance, with depth and original-colour retention.",{{
            {"Depth",2,0,10,.05f,"%.2f",true}, {"Light angle",45,-180,180,.5f,"%.1f deg",true},
            {"Radius",2,.5f,12,.1f,"%.1f px"}, {"Keep colour",.25f,0,1,.01f}}}},
        {CreativeType::Swirl,"swirl-lens","Swirl Lens","Distort",
         "A local lens twists the scene smoothly inside its radius, leaving the exterior unchanged.",{{
            {"Twist",60,-360,360,.5f,"%.1f deg",true}, {"Radius",.65f,.05f,2,.005f,"%.2f",true},
            {"Centre X",.5f,0,1,.005f}, {"Centre Y",.5f,0,1,.005f}, {"Falloff",2,.2f,6,.01f}}}},
        // 2.5D: el cuadro como un plano inclinado en el espacio. No es una
        // camara 3D ni un lienzo infinito: lo que sale del plano es
        // transparente, y el pivote es un punto del lienzo.
        {CreativeType::Perspective,"perspective-3d","Perspective 3D","Distort",
         "Tilts the WHOLE composed frame as one flat plane. For real depth use the 3D section of each layer (tilt, depth) and the 3D Camera effect on MASTER.",{{
            {"Tilt X",25,-80,80,.5f,"%.1f deg",true}, {"Tilt Y",-20,-80,80,.5f,"%.1f deg",true},
            {"Turn",0,-180,180,.5f,"%.1f deg",true}, {"Distance",2,.6f,6,.01f,"%.2f",true},
            {"Centre X",.5f,0,1,.005f}, {"Centre Y",.5f,0,1,.005f}}}}
        ,{CreativeType::Vibrance,"vibrance","Vibrance","Finish",
         "Boosts muted colours while protecting already saturated areas.",{{
            {"Vibrance",.6f,-1,1,.01f,"%.2f",true}, {"Saturation",1,0,2,.01f,"%.2f",true}}}}
        ,{CreativeType::ChromaKey,"chroma-key","Chroma Key","Finish",
         "Removes a key colour with a soft edge and adjustable spill suppression.",{{
            {"Tolerance",.25f,0,1,.005f,"%.3f",true}, {"Edge softness",.12f,.001f,.5f,.005f,"%.3f",true},
            {"Spill suppression",.7f,0,1,.01f}}},"Key colour"}
        ,{CreativeType::LensDistortion,"lens-distortion","Lens Distortion","Distort",
         "Barrel or pincushion distortion with an adjustable centre and zoom.",{{
            {"Distortion",.35f,-.8f,.8f,.01f,"%.2f",true}, {"Zoom",1,.5f,2,.01f,"%.2f",true},
            {"Centre X",.5f,0,1,.005f}, {"Centre Y",.5f,0,1,.005f}}}}
        ,{CreativeType::ColorBalance,"color-balance","Colour Balance","Finish",
         "Adjusts red, green and blue independently in exposure stops.",{{
            {"Red stops",.25f,-3,3,.01f,"%.2f",true}, {"Green stops",0,-3,3,.01f,"%.2f",true},
            {"Blue stops",-.25f,-3,3,.01f,"%.2f",true}}}}
        ,{CreativeType::Negative,"negative","Negative","Finish",
         "Inverts colour while preserving transparency.",{{
            {"Strength",1,0,1,.01f,"%.2f",true}}}}
        ,{CreativeType::Solarize,"solarize","Solarize","Finish",
         "Inverts tones above an adjustable threshold with a soft transition.",{{
            {"Threshold",.45f,0,1,.005f,"%.3f",true}, {"Softness",.08f,.001f,.5f,.005f,"%.3f",true}}}}
        ,{CreativeType::EdgeOutline,"edge-outline","Edge Outline","Light",
         "Detects image edges with a Sobel filter and blends a coloured outline.",{{
            {"Strength",2,0,6,.01f,"%.2f",true}, {"Radius",1,.5f,6,.1f,"%.1f px",true},
            {"Keep image",.25f,0,1,.01f}}},"Edge colour"}
        ,{CreativeType::Crosshatch,"crosshatch","Crosshatch","Finish",
         "Crossed ink strokes become denser in darker areas of the image.",{{
            {"Spacing",8,3,40,.1f,"%.1f px",true}, {"Ink width",1.2f,.5f,5,.05f,"%.2f px",true},
            {"Keep colour",.25f,0,1,.01f}}}}
        ,{CreativeType::TiltShift,"tilt-shift","Tilt Shift","Focus",
         "Keeps an adjustable focus band sharp and blurs the areas outside it.",{{
            {"Radius",12,0,60,.2f,"%.1f px",true}, {"Focus centre",.5f,0,1,.005f,"%.3f",true},
            {"Focus width",.18f,.01f,1,.005f}, {"Feather",.18f,.001f,1,.005f},
            {"Angle",0,-180,180,.5f,"%.1f deg",true}}}}
        ,{CreativeType::HexMosaic,"hex-mosaic","Hexagonal Mosaic","Distort",
         "Samples the image on a hexagonal grid with an adjustable cell size.",{{
            {"Cell size",12,2,100,.2f,"%.1f px",true}}}}
        ,{CreativeType::ColourWash,"colour-wash","Colour Wash","Finish",
         "Colours the whole image while retaining luminance detail. Animate the RGB channels to move from pink to blue.",{{
            {"Colour strength",1,0,1,.01f,"%.2f",true}, {"Detail contrast",1,.1f,3,.01f,"%.2f",true},
            {"Lift",.1f,0,1,.005f}}},"Wash colour"}
        ,{CreativeType::BlackBars,"black-bars","Black Bars","Finish",
         "Animated cinema bars: top and bottom, sides, or both. Amount controls coverage, not opacity.",{{
            {"Bar layout",0,0,2,1,"%.0f",true}, {"Bar opacity",1,0,1,.01f,"%.2f",true},
            {"Bar softness",0,0,120,.5f,"%.1f px"}, {"Opening offset X",0,-1,1,.01f},
            {"Opening offset Y",0,-1,1,.01f}, {"Side coverage ratio",1,.1f,3,.01f}}},"Bar colour"}
        ,{CreativeType::TubeTV,"tube-tv","Tube TV / Wave","Distort",
         "CRT signal wave, curvature and RGB drift, adapted from Apocalypse CRT. Timeline-driven and alpha-safe.",{{
            {"TV wave displacement",14,0,160,.2f,"%.1f px",true}, {"TV wave frequency",2,.1f,20,.05f,"%.2f",true},
            {"TV wave duty",1,.05f,1,.01f}, {"TV curvature",.12f,0,1,.005f,"%.3f",true},
            {"TV RGB drift",1.2f,0,20,.1f,"%.1f px"}, {"TV scanline strength",.15f,0,1,.01f}}},nullptr,true}
        ,{CreativeType::DropShadow,"drop-shadow","Drop Shadow","Light",
         "Casts a coloured shadow from layer or group transparency. Use on a cutout, not an opaque full-frame image.",{{
            {"Shadow distance",24,0,300,.5f,"%.1f px",true}, {"Shadow angle",45,-36000,36000,.5f,"%.1f deg",true},
            {"Shadow softness",10,0,80,.5f,"%.1f px",true}, {"Shadow spread",0,0,40,.2f,"%.1f px"},
            {"Shadow opacity",.7f,0,1,.01f,"%.2f",true}, {"Shadow only",0,0,1,.01f}}},"Shadow colour"}
        ,{CreativeType::HSV,"hsv-adjust","HSV Colour","Finish",
         "Rotates hue and adjusts saturation and value. Narrow the source hue range for selective recolouring.",{{
            {"Hue shift",30,-36000,36000,.5f,"%.1f deg",true}, {"Saturation",1,0,3,.01f,"%.2fx",true},
            {"Value gain",1,0,4,.01f,"%.2fx",true}, {"Source hue",0,0,360,.5f,"%.1f deg"},
            {"Hue range",180,0,180,.5f,"%.1f deg"}, {"Hue feather",15,.1f,90,.5f,"%.1f deg"}}}}
        ,{CreativeType::Smudge,"smudge","Smudge","Distort",
         "Drags brighter details in one direction. Persistence changes the streak; detail protection keeps the source readable.",{{
            {"Smudge reach",40,0,300,.5f,"%.1f px",true}, {"Angle",0,-36000,36000,.5f,"%.1f deg",true},
            {"Smudge persistence",.8f,0,1,.01f,"%.2f",true}, {"Detail protection",.25f,0,1,.01f}}}}
        ,{CreativeType::Starburst,"starburst","Starburst","Light",
         "Adds coloured rays to bright highlights, with independent arms, reach and threshold. No frame history.",{{
            {"Ray strength",.8f,0,4,.01f,"%.2f",true}, {"Ray reach",48,0,240,.5f,"%.1f px",true},
            {"Threshold",.65f,0,1,.005f,"%.3f",true}, {"Ray arms",4,2,8,1,"%.0f",true},
            {"Angle",0,-36000,36000,.5f,"%.1f deg"}, {"Ray falloff",2,.2f,6,.02f}}},"Ray colour"}
    };
    return list;
}
struct CreativePass {
    CreativeType type = CreativeType::None;
    float mix = 0;
    std::array<float,6> params{};
    std::array<float,6> detail{};
    float variant=0;
    std::array<float,3> color{{1,1,1}};
    float time = 0;
    float pixelScale = 1;
    bool active() const { return type != CreativeType::None && std::isfinite(mix) && mix > .00001f; }
};
inline CreativePass creativeDefaults(const CreativeSpec& spec) {
    CreativePass p; p.type=spec.type; p.mix=1;
    for (int i=0;i<6;++i) p.params[i]=spec.params[i].initial;
    if (spec.type==CreativeType::Duotone) p.color={{1,.75f,.35f}};
    if (spec.type==CreativeType::ChromaKey) p.color={{0,1,0}};
    if (spec.type==CreativeType::ColourWash) p.color={{1,.08f,.42f}};
    if (spec.type==CreativeType::BlackBars) {p.color={{0,0,0}};p.mix=.22f;}
    if (spec.type==CreativeType::TubeTV) p.detail={{2.5f,3,.015f,.12f,0,0}};
    if (spec.type==CreativeType::DropShadow) p.color={{0,0,0}};
    return p;
}
} // namespace fml::fx
