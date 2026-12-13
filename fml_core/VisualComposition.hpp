#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <vector>

namespace fml::viz {
struct VisualBounds {
    int id=-1;
    float left=0,top=0,right=0,bottom=0;
    // Donde cae la POSICION del objeto dentro de su caja. En una imagen es el
    // centro; en un personaje no, porque el frame lleva su desplazamiento.
    // Escalar alrededor de la posicion y no del centro de la caja es lo que
    // hace que encuadrar deje la caja donde se calculo. NaN = usar el centro.
    float pivotX=std::numeric_limits<float>::quiet_NaN(),pivotY=std::numeric_limits<float>::quiet_NaN();
    bool valid() const { return std::isfinite(left) && std::isfinite(top) && std::isfinite(right) && std::isfinite(bottom) && right>=left && bottom>=top; }
    float width() const { return right-left; }
    float height() const { return bottom-top; }
    float pivotOrCentreX() const { return std::isfinite(pivotX) ? pivotX : (left+right)*.5f; }
    float pivotOrCentreY() const { return std::isfinite(pivotY) ? pivotY : (top+bottom)*.5f; }
};
// Escala y desplazamiento que meten `boxes` en `target` con un margen -una
// fraccion del lado-, manteniendo la proporcion y centrando el conjunto.
// Devuelve el factor; `moves` trae, por objeto, a donde va su posicion.
struct VisualFrameMove { int id=-1; float x=0,y=0; };
inline float frameVisualBounds(const std::vector<VisualBounds>& boxes,const VisualBounds& target,float margin,std::vector<VisualFrameMove>& moves) {
    moves.clear();
    if(!std::isfinite(margin)) margin=0;
    margin=std::clamp(margin,0.0f,0.45f);
    VisualBounds all; bool first=true;
    for(const auto& b:boxes) if(b.valid()) {
        if(first) { all=b; first=false; }
        else { all.left=std::min(all.left,b.left);all.top=std::min(all.top,b.top);all.right=std::max(all.right,b.right);all.bottom=std::max(all.bottom,b.bottom); }
    }
    if(first || !target.valid() || all.width()<=0.001f || all.height()<=0.001f) return 1.0f;
    const float roomW=target.width()*(1-2*margin),roomH=target.height()*(1-2*margin);
    if(roomW<=0.001f || roomH<=0.001f) return 1.0f;
    const float k=std::min(roomW/all.width(),roomH/all.height());
    if(!std::isfinite(k) || k<=0) return 1.0f;
    const float cx=(all.left+all.right)*.5f,cy=(all.top+all.bottom)*.5f;
    const float tx=(target.left+target.right)*.5f,ty=(target.top+target.bottom)*.5f;
    for(const auto& b:boxes) if(b.valid())
        moves.push_back({b.id,tx+(b.pivotOrCentreX()-cx)*k,ty+(b.pivotOrCentreY()-cy)*k});
    return k;
}
struct VisualMove { int id=-1; float x=0,y=0; };
inline std::array<float,2> canvasAnchorOffset(int anchor,float width,float height) {
    if(anchor<1 || anchor>9 || !std::isfinite(width) || !std::isfinite(height) || width<=0 || height<=0) return {{0,0}};
    const int index=anchor-1;
    return {{width*(index%3)*.5f,height*(index/3)*.5f}};
}
inline float visualGainDb(float gain) {
    return std::isfinite(gain) && gain>0 ? std::max(-96.0f,20.0f*std::log10(gain)) : -96.0f;
}
inline float visualGainFromDb(float db) {
    if(!std::isfinite(db) || db<=-96) return 0;
    return std::min(2.0f,std::pow(10.0f,db/20));
}
enum class VisualAlign { Left,CenterX,Right,Top,CenterY,Bottom,DistributeX,DistributeY };
inline float workspacePaneHeight(float available,float ratio,float minimumFirst,float minimumSecond) {
    if(!std::isfinite(available) || available<=0) return 0;
    if(!std::isfinite(ratio)) ratio=.5f;
    if(available<minimumFirst+minimumSecond)
        return available*minimumFirst/std::max(1.0f,minimumFirst+minimumSecond);
    return std::clamp(available*ratio,minimumFirst,available-minimumSecond);
}
inline VisualBounds boundsUnion(const std::vector<VisualBounds>& boxes) {
    VisualBounds result; bool first=true;
    for (const auto& b:boxes) if (b.valid()) {
        if (first) { result=b;first=false; }
        else { result.left=std::min(result.left,b.left);result.top=std::min(result.top,b.top);
            result.right=std::max(result.right,b.right);result.bottom=std::max(result.bottom,b.bottom); }
    }
    return result;
}
inline std::vector<VisualMove> alignVisualBounds(std::vector<VisualBounds> boxes,VisualBounds target,VisualAlign action) {
    std::vector<VisualMove> moves;
    if (!target.valid()) return moves;
    boxes.erase(std::remove_if(boxes.begin(),boxes.end(),[](const auto& b){return !b.valid();}),boxes.end());
    if (boxes.empty()) return moves;
    if (action==VisualAlign::DistributeX || action==VisualAlign::DistributeY) {
        if (boxes.size()<3) return moves;
        const bool x=action==VisualAlign::DistributeX;
        std::stable_sort(boxes.begin(),boxes.end(),[=](const auto& a,const auto& b){return x ? a.left<b.left : a.top<b.top;});
        float occupied=0;for(const auto& b:boxes) occupied+=x ? b.width() : b.height();
        const float gap=((x ? target.width() : target.height())-occupied)/(boxes.size()-1);
        float position=x ? target.left : target.top;
        for(const auto& b:boxes) {
            moves.push_back({b.id,x ? position-b.left : 0,x ? 0 : position-b.top});
            position+=(x ? b.width() : b.height())+gap;
        }
        return moves;
    }
    for(const auto& b:boxes) {
        VisualMove m; m.id=b.id;
        switch(action) {
            case VisualAlign::Left:m.x=target.left-b.left;break;
            case VisualAlign::CenterX:m.x=(target.left+target.right-b.left-b.right)*.5f;break;
            case VisualAlign::Right:m.x=target.right-b.right;break;
            case VisualAlign::Top:m.y=target.top-b.top;break;
            case VisualAlign::CenterY:m.y=(target.top+target.bottom-b.top-b.bottom)*.5f;break;
            case VisualAlign::Bottom:m.y=target.bottom-b.bottom;break;
            default:break;
        }
        moves.push_back(m);
    }
    return moves;
}
enum class VisualKeyArea { Timeline,Canvas,Patterns,Inspector,PatternRoll,Curves };
enum class VisualArrowAction { None,Seek,Nudge };
inline std::array<float,2> compositionDelta(float x,float y,float scale,float degrees,bool inverse) {
    if (!std::isfinite(scale) || std::abs(scale)<0.00001f || !std::isfinite(degrees)) return {{0,0}};
    const float angle=degrees*0.01745329252f*(inverse ? -1.0f : 1.0f);
    const float factor=inverse ? 1.0f/scale : scale;
    return {{(x*std::cos(angle)-y*std::sin(angle))*factor,(x*std::sin(angle)+y*std::cos(angle))*factor}};
}
inline VisualArrowAction visualArrowAction(VisualKeyArea area,bool horizontal,bool alt,bool typing) {
    if (typing) return VisualArrowAction::None;
    if (horizontal && (alt || area==VisualKeyArea::Timeline)) return VisualArrowAction::Seek;
    if (!alt && area==VisualKeyArea::Canvas) return VisualArrowAction::Nudge;
    return VisualArrowAction::None;
}

// ---------------------------------------------------------------------------
// 2.5D DE VERDAD. Cada capa es una TARJETA en el espacio: se inclina
// alrededor de su propio centro (tilt X/Y), vive a una profundidad Z, y una
// camara con orbita, dolly y paneo mira el montaje desde delante del lienzo.
// Lo que sale de aqui es la posicion en pantalla de cualquier punto local de
// la capa, ya con perspectiva: lo lejano se hace pequeno, lo cercano grande,
// y al mover la camara las capas a distinta profundidad se desplazan a
// distinto ritmo (paralaje). Un montaje sin nada de esto -sin inclinar, sin
// profundidad, sin camara- pasa por la identidad EXACTA, bit a bit, porque
// hay un atajo que ni siquiera toca las cuentas.
//
// No es el efecto «Perspectiva 3D» de MASTER: aquel inclina el FOTOGRAMA
// entero como un plano. Esto inclina cada capa por separado y las coloca a
// distinta distancia, que es lo que hace que algo parezca tener volumen.
struct Camera3D {
    float yawDeg=0,pitchDeg=0;   // orbita alrededor del centro del lienzo
    float dolly=0;               // px: positivo acerca la camara al montaje
    float panX=0,panY=0;         // px: desplazamiento de la camara
    float distance=0;            // px del documento; 0 = automatica
    float rollDeg=0;             // giro alrededor del eje de la mirada; positivo, horario
};
struct Card3D {
    float tiltXDeg=0,tiltYDeg=0; // inclinacion propia, alrededor del centro
    float depth=0;               // px: positivo aleja
};
struct Projection3D {
    float cx=0,cy=0;             // centro del lienzo, en pantalla
    float distance=1000;         // px de pantalla
    float yaw=0,pitch=0,roll=0;  // radianes
    float dollyZ=0,panX=0,panY=0;// px de pantalla
    float tiltX=0,tiltY=0,depth=0;
    bool flat=true;              // identidad exacta: ni camara ni tarjeta
    // La distancia automatica: 1.4 alturas de lienzo, un campo de vision
    // vertical de unos 40 grados, que es lo que hace natural una foto.
    static float autoDistance(float canvasHeight) { return std::max(1.0f,canvasHeight)*1.4f; }
    static Projection3D make(const Camera3D& camera,const Card3D& card,float canvasCentreX,float canvasCentreY,float fit,float canvasHeight) {
        Projection3D p;
        p.cx=canvasCentreX; p.cy=canvasCentreY;
        const float documentDistance=camera.distance>0 && std::isfinite(camera.distance) ? camera.distance : autoDistance(canvasHeight);
        p.distance=std::max(1.0f,documentDistance*fit);
        const auto finite=[](float v){return std::isfinite(v) ? v : 0.0f;};
        p.yaw=finite(camera.yawDeg)*0.01745329252f; p.pitch=finite(camera.pitchDeg)*0.01745329252f;
        p.roll=finite(camera.rollDeg)*0.01745329252f;
        p.dollyZ=finite(camera.dolly)*fit; p.panX=finite(camera.panX)*fit; p.panY=finite(camera.panY)*fit;
        p.tiltX=finite(card.tiltXDeg)*0.01745329252f; p.tiltY=finite(card.tiltYDeg)*0.01745329252f;
        p.depth=finite(card.depth)*fit;
        p.flat=p.yaw==0 && p.pitch==0 && p.roll==0 && p.dollyZ==0 && p.panX==0 && p.panY==0 && p.tiltX==0 && p.tiltY==0 && p.depth==0;
        return p;
    }
    // Hace falta subdividir la textura: un trapecio de una pieza se pliega por
    // la diagonal porque la interpolacion de UV es afin por triangulo.
    bool projective() const { return !flat && (tiltX!=0 || tiltY!=0 || yaw!=0 || pitch!=0); }
    // (lx,ly): punto local de la capa, ya girado en 2D y en px de pantalla,
    // relativo al centro (centreX,centreY) de la capa en pantalla.
    std::array<float,2> map(float centreX,float centreY,float lx,float ly) const {
        if (flat) return {{centreX+lx,centreY+ly}};
        // La tarjeta, inclinada alrededor de su centro.
        // Positivo en X aleja la parte de arriba; positivo en Y aleja la
        // derecha. Es el «echarse hacia atras» de un rotulo de cine.
        const float y1=ly*std::cos(tiltX), z1=-ly*std::sin(tiltX);
        const float x2=lx*std::cos(tiltY)-z1*std::sin(tiltY);
        const float z2=lx*std::sin(tiltY)+z1*std::cos(tiltY);
        // En el mundo, relativo al centro del lienzo, con la camara ya restada.
        float wx=centreX-cx+x2-panX, wy=centreY-cy+y1-panY, wz=depth+z2-dollyZ;
        // La orbita de la camara: girar el mundo al reves.
        if (yaw!=0) { const float c=std::cos(yaw),s=std::sin(yaw); const float x=wx*c+wz*s; wz=-wx*s+wz*c; wx=x; }
        if (pitch!=0) { const float c=std::cos(pitch),s=std::sin(pitch); const float y=wy*c-wz*s; wz=wy*s+wz*c; wy=y; }
        // El balanceo: la camara gira sobre su eje de mirada, asi que todo el
        // montaje gira en el plano de la pantalla (y hacia abajo: positivo es
        // horario, como la rotacion de una capa).
        if (roll!=0) { const float c=std::cos(roll),s=std::sin(roll); const float x=wx*c-wy*s; wy=wx*s+wy*c; wx=x; }
        // Perspectiva: lo que se acerca demasiado a la camara se sujeta, no
        // explota.
        const float scale=distance/std::max(distance+wz,distance*0.05f);
        return {{cx+wx*scale,cy+wy*scale}};
    }
    // Cuanto se agranda o encoge el centro de la tarjeta: sirve para que el
    // arrastre en el lienzo mueva la capa lo que el raton recorre.
    float scaleAt(float centreX,float centreY) const {
        if (flat) return 1.0f;
        const auto a=map(centreX,centreY,0,0),b=map(centreX,centreY,100,0);
        const float d=std::hypot(b[0]-a[0],b[1]-a[1])/100.0f;
        return std::isfinite(d) && d>0.0001f ? d : 1.0f;
    }
};
} // namespace fml::viz
