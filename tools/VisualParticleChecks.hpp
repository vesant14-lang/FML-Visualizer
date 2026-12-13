#pragma once
#include "../fml_core/VisualParticles.hpp"
#include <array>
#include <cmath>
#include <limits>

namespace fml::viz {
// Call from an existing core check with check(bool, const char*). No app dependencies.
template<class Check> void runVisualParticleChecks(Check check) {
    const auto near=[](float a,float b,float epsilon=.0002f) {
        return std::abs(a-b)<=epsilon;
    };
    const auto finite=[](const std::vector<ParticlePoint>& points) {
        if(points.size()>2048) return false;
        for(const auto& p:points)
            for(float value:{p.x,p.y,p.size,p.alpha,p.birthSeconds,p.phase,p.angle,p.velocityX,p.velocityY})
                if(!std::isfinite(value)) return false;
        return true;
    };
    const auto equal=[](const std::vector<ParticlePoint>& a,const std::vector<ParticlePoint>& b) {
        if(a.size()!=b.size()) return false;
        for(std::size_t i=0;i<a.size();++i) {
            const auto& p=a[i];const auto& q=b[i];
            if(p.x!=q.x || p.y!=q.y || p.size!=q.size || p.alpha!=q.alpha ||
               p.birthSeconds!=q.birthSeconds || p.phase!=q.phase || p.angle!=q.angle ||
               p.velocityX!=q.velocityX || p.velocityY!=q.velocityY) return false;
        }
        return true;
    };
    // Frozen pre-v3 algorithm: compare all original floats exactly, including order.
    // Only called with the small finite fixtures below, never hostile input.
    const auto legacy=[](float time,const ParticleSettings& s) {
        std::vector<ParticlePoint> out;
        const float rate=std::clamp(s.rate,1.f,256.f),life=std::clamp(s.life,.05f,10.f);
        const float period=s.continuous ? 1.f/rate : std::max(.05f,s.period);
        const int perBirth=s.continuous ? 1 : int(rate);
        const int64_t first=std::max<int64_t>(0,int64_t(std::floor((time-life)/period)));
        const int64_t last=int64_t(std::floor(time/period));
        for(int64_t birth=last;birth>=first && out.size()<2048;--birth) {
            const float age=time-float(double(birth)*period);if(age<0 || age>=life) continue;
            for(int i=0;i<perBirth && out.size()<2048;++i) {
                const uint32_t seed=s.seed+uint32_t(birth)*3266489917u+uint32_t(i)*2246822519u;
                const float angle=s.direction+(particleRandom(seed)-.5f)*s.spread;
                const float speed=s.speed*(1.f+s.speedRange*(2*particleRandom(seed+17)-1));
                const float radius=s.radius*std::sqrt(particleRandom(seed+41)),theta=particleRandom(seed+71)*6.2831853f;
                const float damping=std::max(0.f,s.damping);
                const float travel=damping>.0001f ? (1-std::exp(-damping*age))/damping : age;
                const float gravity=damping>.0001f ? (age-travel)/damping : age*age*.5f;
                const float phase=age/life;
                const float fadeIn=std::min(1.f,age/.035f),fadeOut=std::pow(std::max(0.f,1-phase),std::max(.2f,s.fade));
                out.push_back({std::cos(theta)*radius+std::cos(angle)*speed*travel,
                    std::sin(theta)*radius+std::sin(angle)*speed*travel+s.gravity*gravity,
                    s.size*(.6f+.8f*particleRandom(seed+31))*(1-.6f*phase),fadeIn*fadeOut});
            }
        }
        return out;
    };
    ParticleSettings s;
    bool compatible=true;
    for(int variant=0;variant<5;++variant) {
        s=ParticleSettings{};
        if(variant==1) {s.continuous=false;s.rate=7.5f;s.period=.125f;s.seed=22;}
        if(variant==2) {s.damping=0;s.speedRange=.9f;s.fade=2;s.seed=0;}
        if(variant==3) {s.rate=0;s.life=.7f;s.damping=.0001f;s.size=11;}
        if(variant==4) {s.continuous=false;s.rate=256;s.life=10;s.period=.05f;}
        // All design fields, even corrupt floats, must be ignored when disabled.
        s.design.shape=2;s.design.emitterShape=3;s.design.delay=40;s.design.duration=.1f;
        s.design.endSize=4;s.design.lifeVariation=1;
        s.design.wind=std::numeric_limits<float>::quiet_NaN();
        for(float time:{0.f,.0175f,.5f,1.f,4.f,100.f})
            compatible=equal(particlesAt(time,s),legacy(time,s)) && compatible;
    }
    check(compatible,"particles v3 disabled preserves exact legacy numeric output and appended defaults");
    s=ParticleSettings{};s.rate=1;s.life=2;s.seed=0;s.radius=0;s.spread=0;
    s.direction=0;s.speed=8;s.speedRange=0;s.gravity=8;s.damping=0;s.size=10;
    auto points=particlesAt(.5f,s);
    check(points.size()==1 && near(points[0].x,4) && near(points[0].y,1) &&
        near(points[0].size,5.15874958f) && near(points[0].alpha,.75f),
        "legacy fixed numeric fixture retains .6+.8 size randomness and fade");
    ParticlePoint aggregate{1,2,3,4};
    check(aggregate.birthSeconds==0 && aggregate.phase==0 && aggregate.angle==0 &&
        aggregate.velocityX==0 && aggregate.velocityY==0,"four-field particle aggregates stay compatible");

    s=ParticleSettings{};s.design.enabled=true;s.rate=40;s.life=2;
    s.design.lifeVariation=.65f;s.design.spin=90;s.design.wind=70;s.design.shape=1;
    const auto first=particlesAt(4,s);
    (void)particlesAt(8,s);(void)particlesAt(.1f,s);
    check(!first.empty() && equal(first,particlesAt(4,s)),"v3 particles support deterministic seek and replay");
    ++s.seed;
    check(!equal(first,particlesAt(4,s)),"v3 seed changes deterministic particle output");
    s.rate=0;
    check(particlesAt(4,s).empty(),"v3 zero rate emits nothing");
    s.rate=-10;
    check(particlesAt(4,s).empty(),"v3 negative rate emits nothing");
    s.design.enabled=false;s.rate=0;
    check(!particlesAt(.5f,s).empty(),"legacy zero rate retains the one-per-second minimum");

    s=ParticleSettings{};s.design.enabled=true;s.rate=4;s.life=1;
    s.design.delay=2;s.design.duration=.5f;s.design.lifeVariation=0;
    check(particlesAt(1.99f,s).empty(),"v3 delay suppresses early births");
    points=particlesAt(2,s);
    check(points.size()==1 && points[0].birthSeconds==2 && points[0].phase==0,
        "v3 birth at delay starts at zero phase");
    points=particlesAt(2.5f,s);
    check(points.size()==2 && points[0].birthSeconds==2.25f && points[1].birthSeconds==2,
        "v3 duration excludes end-boundary birth and retains earlier particles");
    check(particlesAt(3,s).size()==1 && particlesAt(3.25f,s).empty(),
        "v3 tails finish at each particle lifetime after emission ends");
    s.continuous=false;s.rate=3;s.period=.25f;
    check(particlesAt(2.5f,s).size()==6 && particlesAt(3,s).size()==3 && particlesAt(3.25f,s).empty(),
        "v3 burst emission uses the same delay and tail gates");
    s.design.duration=0;
    check(!particlesAt(20,s).empty(),"v3 zero duration permits unlimited births");
    s.continuous=true;s.rate=.25f;s.design.delay=0;
    points=particlesAt(4,s);
    check(particlesAt(2,s).empty() && points.size()==1 && points[0].birthSeconds==4,
        "v3 fractional rates preserve their full emission interval");

    s=ParticleSettings{};s.design.enabled=true;s.continuous=false;s.rate=32;s.period=1;
    s.speed=0;s.gravity=0;s.radius=12;
    bool shapes=true;
    for(int shape=0;shape<4;++shape) {
        s.design.emitterShape=shape;points=particlesAt(0,s);
        shapes=shapes && points.size()==32;
        bool spreadX=false,spreadY=false;
        for(const auto& p:points) {
            const float radius=std::hypot(p.x,p.y);
            if(shape==0) shapes=shapes && radius<=12.0001f;
            if(shape==1) shapes=shapes && near(radius,12);
            if(shape==2) shapes=shapes && std::abs(p.x)<=12 && std::abs(p.y)<=12;
            if(shape==3) shapes=shapes && std::abs(p.x)<=12 && p.y==0;
            spreadX=spreadX || std::abs(p.x)>1;
            spreadY=spreadY || std::abs(p.y)>1;
        }
        shapes=shapes && spreadX && (shape==3 || spreadY) && equal(points,particlesAt(0,s));
    }
    check(shapes,"v3 disk ring box and horizontal line emitters are bounded and deterministic");

    s=ParticleSettings{};s.design.enabled=true;s.rate=1;s.life=2;s.radius=0;
    s.spread=0;s.direction=0;s.speed=10;s.gravity=8;s.damping=0;s.size=8;
    s.design.speedVariation=0;s.design.sizeVariation=0;s.design.wind=4;s.design.endSize=2;
    points=particlesAt(.5f,s);
    check(points.size()==1 && near(points[0].x,5.5f) && near(points[0].y,1) &&
        near(points[0].velocityX,12) && near(points[0].velocityY,4) &&
        near(points[0].phase,.25f) && near(points[0].size,10) && near(points[0].alpha,.75f),
        "v3 undamped acceleration velocity size ratio phase and fade match analytic values");
    s.design.shape=1;s.design.spin=90;
    points=particlesAt(.5f,s);
    check(points.size()==1 && near(points[0].angle,std::atan2(4.f,12.f)+.785398163f),
        "v3 spark aligns to instantaneous velocity plus degrees-per-second spin");
    s.design.shape=2;
    points=particlesAt(.5f,s);
    check(points.size()==1 && near(points[0].angle,.785398163f),"v3 diamond receives spin without velocity alignment");
    s.damping=2;
    points=particlesAt(.5f,s);
    const double travel=(1-std::exp(-1.0))/2,accelerationTravel=(.5-travel)/2;
    check(points.size()==1 && near(points[0].x,float(10*travel+4*accelerationTravel)) &&
        near(points[0].y,float(8*accelerationTravel)) &&
        near(points[0].velocityX,float(10*std::exp(-1.0)+4*travel)) &&
        near(points[0].velocityY,float(8*travel)),"v3 damped gravity and wind match the analytic solution");
    s.damping=1e-8f;points=particlesAt(.5f,s);
    check(points.size()==1 && near(points[0].x,5.5f) && near(points[0].y,1),
        "v3 near-zero damping has a stable ballistic limit");
    s.damping=-1;points=particlesAt(.5f,s);
    check(points.size()==1 && near(points[0].x,5.5f),"v3 negative damping uses the undamped limit");
    s.design.wind=-4;points=particlesAt(.5f,s);
    check(points.size()==1 && near(points[0].x,4.5f) && near(points[0].velocityX,8),
        "v3 negative wind accelerates along negative X");
    s.design.wind=0;s.gravity=0;s.design.spin=0;s.design.speedVariation=.5f;
    s.design.sizeVariation=.75f;s.design.endSize=1;
    points=particlesAt(.5f,s);
    const float variedSpeed=10*(1+.5f*(2*particleRandom(s.seed+17)-1));
    const float variedSize=8*(1+.75f*(2*particleRandom(s.seed+31)-1));
    check(points.size()==1 && near(points[0].velocityX,variedSpeed) && near(points[0].size,variedSize),
        "v3 speed and size variation use independent deterministic random samples");
    const auto variation=points;s.speedRange=0;
    check(equal(variation,particlesAt(.5f,s)),"v3 design speed variation is independent of legacy speedRange");
    s.design.endSize=0;s.design.sizeVariation=0;s.design.speedVariation=0;
    points=particlesAt(.5f,s);
    check(points.size()==1 && near(points[0].size,6),"v3 endSize zero shrinks linearly toward zero");
    s.design.endSize=4;points=particlesAt(.5f,s);
    check(points.size()==1 && near(points[0].size,14),"v3 endSize is a ratio of randomized birth size");

    s=ParticleSettings{};s.design.enabled=true;s.continuous=false;s.rate=64;s.period=10;
    s.life=2;s.design.lifeVariation=1;
    const auto newborn=particlesAt(0,s),midlife=particlesAt(1,s);
    bool shortened=!midlife.empty() && midlife.size()<newborn.size();
    std::size_t survivor=0;
    for(int i=0;i<64;++i) {
        const uint32_t seed=s.seed+uint32_t(i)*2246822519u;
        const double lifetime=2.0*(1.0-particleRandom(seed+101));
        if(lifetime<=1) continue;
        if(survivor>=midlife.size()) {shortened=false;break;}
        shortened=shortened && near(midlife[survivor].phase,float(1.0/lifetime));
        ++survivor;
    }
    check(shortened && survivor==midlife.size() && particlesAt(2,s).empty(),
        "v3 lifetime variation only shortens life and phase follows individual lifetime");

    const float nan=std::numeric_limits<float>::quiet_NaN();
    const float inf=std::numeric_limits<float>::infinity();
    const float huge=std::numeric_limits<float>::max();
    ParticleDesign bad;bad.enabled=true;bad.shape=99;bad.emitterShape=-9;
    bad.speedVariation=2;bad.lifeVariation=-1;bad.sizeVariation=3;bad.endSize=9;
    bad.stretch=99;bad.spin=-999;bad.wind=huge;bad.delay=-2;bad.duration=100;
    bad.endColor={{-1,2,nan,inf}};bad.leaveTrail=true;bad.colorOverLife=true;
    auto clean=sanitizeParticleDesign(bad);
    check(clean.enabled && clean.shape==2 && clean.emitterShape==0 && clean.speedVariation==1 &&
        clean.lifeVariation==0 && clean.sizeVariation==1 && clean.endSize==4 && clean.stretch==12 &&
        clean.spin==-720 && clean.wind==2000 && clean.delay==0 && clean.duration==60 &&
        clean.endColor==std::array<float,4>{{0,1,1,0}} && clean.leaveTrail && clean.colorOverLife,
        "particle design sanitizer clamps finite UI ranges and color channels");
    bad.stretch=-1;bad.spin=999;bad.wind=-huge;bad.delay=100;bad.duration=-1;bad.endSize=-1;
    clean=sanitizeParticleDesign(bad);
    check(clean.stretch==1 && clean.spin==720 && clean.wind==-2000 && clean.delay==60 &&
        clean.duration==0 && clean.endSize==0,"particle design sanitizer enforces both range endpoints");
    bool safe=true;
    const std::array<float ParticleSettings::*,12> baseFields{{&ParticleSettings::rate,&ParticleSettings::life,
        &ParticleSettings::speed,&ParticleSettings::speedRange,&ParticleSettings::spread,&ParticleSettings::direction,
        &ParticleSettings::radius,&ParticleSettings::gravity,&ParticleSettings::damping,&ParticleSettings::size,
        &ParticleSettings::fade,&ParticleSettings::period}};
    const std::array<float ParticleDesign::*,9> designFields{{&ParticleDesign::speedVariation,
        &ParticleDesign::lifeVariation,&ParticleDesign::sizeVariation,&ParticleDesign::endSize,
        &ParticleDesign::stretch,&ParticleDesign::spin,&ParticleDesign::wind,&ParticleDesign::delay,&ParticleDesign::duration}};
    for(bool enabled:{false,true}) {
        for(float value:{nan,inf,-inf}) {
            s=ParticleSettings{};s.design.enabled=enabled;
            safe=particlesAt(value,s).empty() && safe;
            for(auto field:baseFields) {
                s=ParticleSettings{};s.design.enabled=enabled;s.*field=value;
                safe=particlesAt(.5f,s).empty() && safe;
            }
        }
        s=ParticleSettings{};s.design.enabled=enabled;
        safe=particlesAt(-1,s).empty() && particlesAt(huge,s).empty() && safe;
        for(auto field:baseFields) {
            for(float value:{huge,-huge}) {
                s=ParticleSettings{};s.design.enabled=enabled;s.*field=value;
                safe=finite(particlesAt(.5f,s)) && safe;
            }
        }
    }
    check(safe,"particle base settings reject all nonfinite values and guard huge finite time and arithmetic");
    safe=true;
    for(float value:{nan,inf,-inf}) {
        for(auto field:designFields) {
            ParticleDesign design;design.enabled=true;design.*field=value;
            clean=sanitizeParticleDesign(design);
            const ParticleDesign defaults;
            safe=(clean.*field==defaults.*field) && safe;
            s=ParticleSettings{};s.design=design;
            safe=finite(particlesAt(.5f,s)) && !particlesAt(.5f,s).empty() && safe;
        }
        for(std::size_t i=0;i<4;++i) {
            ParticleDesign design;design.endColor[i]=value;
            clean=sanitizeParticleDesign(design);
            safe=clean.endColor[i]==ParticleDesign{}.endColor[i] && safe;
        }
    }
    check(safe,"particle design sanitizes every nonfinite float to its finite default");
    s=ParticleSettings{};s.design.enabled=true;s.rate=256;s.life=10;
    check(particlesAt(100,s).size()==2048,"v3 continuous particles obey the 2048 output cap");
    s.continuous=false;s.period=.05f;
    check(particlesAt(100,s).size()==2048,"v3 burst particles obey the 2048 output cap");
    s.design.lifeVariation=1;
    check(finite(particlesAt(100,s)),"v3 candidate scanning remains bounded with lifetime variation");
    s=ParticleSettings{};s.design.enabled=true;s.rate=std::numeric_limits<float>::denorm_min();
    check(finite(particlesAt(huge,s)) && particlesAt(huge,s).empty(),
        "v3 tiny positive rates and huge times cannot overflow birth indexing");
    s=ParticleSettings{};s.design.enabled=true;
    const auto ordinary=particlesAt(.5f,s);
    s.design.leaveTrail=true;s.design.colorOverLife=true;s.design.endColor={{1,0,0,1}};s.design.stretch=12;
    check(equal(ordinary,particlesAt(.5f,s)),"v3 renderer design fields preserve core trajectories and scalar size");
}
}
