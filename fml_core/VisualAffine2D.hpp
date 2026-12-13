#pragma once
#include <array>
#include <cmath>
#include <optional>
namespace fml::viz {
// Column vectors: A*B means apply B first, then A. Translation never affects
// deltas. Keeps nested nonuniform scale/rotation (including resulting shear).
struct Affine2D {
    float a=1,b=0,c=0,d=1,x=0,y=0;
    std::array<float,2> point(float u,float v) const {return {{a*u+c*v+x,b*u+d*v+y}};}
    std::array<float,2> vector(float u,float v) const {return {{a*u+c*v,b*u+d*v}};}
    Affine2D operator*(const Affine2D& r) const {
        return {a*r.a+c*r.b,b*r.a+d*r.b,a*r.c+c*r.d,b*r.c+d*r.d,a*r.x+c*r.y+x,b*r.x+d*r.y+y};
    }
    std::optional<Affine2D> inverse() const {
        const float det=a*d-b*c;
        if(!std::isfinite(det) || std::abs(det)<1e-8f || !std::isfinite(x) || !std::isfinite(y)) return {};
        Affine2D r{d/det,-b/det,-c/det,a/det,0,0};
        r.x=-r.a*x-r.c*y;r.y=-r.b*x-r.d*y;return r;
    }
    static Affine2D around(float px,float py,float dx,float dy,float sx,float sy,float radians) {
        const float sn=std::sin(radians),cs=std::cos(radians);
        return {cs*sx,sn*sx,-sn*sy,cs*sy,px+dx-cs*sx*px+sn*sy*py,py+dy-sn*sx*px-cs*sy*py};
    }
};
} // namespace fml::viz
