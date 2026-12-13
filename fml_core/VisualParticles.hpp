#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>
namespace fml::viz {
struct ParticleDesign {
    bool enabled=false;
    int shape=0; // Soft disc=0, spark=1, diamond=2.
    int emitterShape=0; // Disk=0, ring=1, box=2, horizontal line=3.
    float speedVariation=.45f,lifeVariation=0,sizeVariation=.4f,endSize=.4f;
    float stretch=1,spin=0,wind=0,delay=0,duration=0;
    float turbulence=0,turbulenceHz=1;
    bool leaveTrail=false,colorOverLife=false;
    std::array<float,4> endColor{{.3f,.6f,1,0}};
};
// Returns a sanitized copy; nonfinite values use the corresponding defaults.
inline ParticleDesign sanitizeParticleDesign(ParticleDesign d) {
    const auto finiteRange=[](float value,float fallback,float low,float high) {
        return std::isfinite(value) ? std::clamp(value,low,high) : fallback;
    };
    d.shape=std::clamp(d.shape,0,2);
    d.emitterShape=std::clamp(d.emitterShape,0,3);
    d.speedVariation=finiteRange(d.speedVariation,.45f,0,1);
    d.lifeVariation=finiteRange(d.lifeVariation,0,0,1);
    d.sizeVariation=finiteRange(d.sizeVariation,.4f,0,1);
    d.endSize=finiteRange(d.endSize,.4f,0,4);
    d.stretch=finiteRange(d.stretch,1,1,12);
    d.spin=finiteRange(d.spin,0,-720,720);
    d.wind=finiteRange(d.wind,0,-2000,2000);
    d.turbulence=finiteRange(d.turbulence,0,0,400);d.turbulenceHz=finiteRange(d.turbulenceHz,1,.05f,12);
    d.delay=finiteRange(d.delay,0,0,60);
    d.duration=finiteRange(d.duration,0,0,60);
    const ParticleDesign defaults;
    for(std::size_t i=0;i<d.endColor.size();++i)
        d.endColor[i]=finiteRange(d.endColor[i],defaults.endColor[i],0,1);
    return d;
}
struct ParticleSettings {
    float rate=24,life=1.5f,speed=180,speedRange=.45f,spread=6.2831853f,direction=-1.5707963f;
    float radius=12,gravity=20,damping=.6f,size=4,fade=1;
    bool continuous=true;float period=.5f;uint32_t seed=1;
    ParticleDesign design;
};
struct ParticlePoint {
    float x,y,size,alpha;
    // Absolute birth time in seconds, normalized age, angle in radians, px/sec.
    float birthSeconds=0,phase=0,angle=0,velocityX=0,velocityY=0;
};
inline float particleRandom(uint32_t x) {
    x^=x>>16;x*=0x7feb352du;x^=x>>15;x*=0x846ca68bu;x^=x>>16;
    return float(x&0xffffff)/float(0xffffff);
}
inline std::vector<ParticlePoint> particlesAt(float time,const ParticleSettings& s) {
    std::vector<ParticlePoint> out;
    if(!std::isfinite(time) || time<0) return out;
    // Reject corrupt base settings before division, integer conversion or math.
    for(float value : {s.rate,s.life,s.speed,s.speedRange,s.spread,s.direction,
                       s.radius,s.gravity,s.damping,s.size,s.fade,s.period})
        if(!std::isfinite(value)) return out;
    const auto finitePoint=[](const ParticlePoint& p) {
        return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.size) &&
            std::isfinite(p.alpha) && std::isfinite(p.birthSeconds) &&
            std::isfinite(p.phase) && std::isfinite(p.angle) &&
            std::isfinite(p.velocityX) && std::isfinite(p.velocityY);
    };
    // Also bounds timestamp precision, well before an int64_t conversion overflows.
    constexpr double maxBirthIndex=4503599627370496.0; // 2^52, exclusive.
    constexpr int maxBirthChecks=4096; // More than the maximum 10s * 256Hz window.
    if(s.design.enabled) {
        const ParticleDesign d=sanitizeParticleDesign(s.design);
        const double rate=std::clamp(double(s.rate),0.0,256.0);
        const double life=std::clamp(double(s.life),.05,10.0);
        const double elapsed=double(time)-d.delay;
        if(rate==0 || elapsed<0 || (d.duration>0 && elapsed>=double(d.duration)+life))
            return out;
        const double period=s.continuous ? 1.0/rate : std::max(.05,double(s.period));
        const int perBirth=s.continuous ? 1 : std::max(1,int(rate));
        const double latest=d.duration>0 ? std::min(elapsed,double(d.duration)) : elapsed;
        const double lastIndex=std::floor(latest/period);
        const double firstIndex=std::floor(std::max(0.0,elapsed-life)/period);
        if(lastIndex>=maxBirthIndex || firstIndex>=maxBirthIndex) return out;
        const int64_t first=int64_t(firstIndex),last=int64_t(lastIndex);
        const double damping=std::max(0.0,double(s.damping));
        constexpr double pi=3.14159265358979323846;
        int examined=0;
        for(int64_t birth=last;birth>=first && out.size()<2048 && examined<maxBirthChecks;
            --birth,++examined) {
            const double offset=double(birth)*period;
            // Birth interval is [delay, delay+duration); duration=0 means unlimited.
            if(d.duration>0 && offset>=d.duration) continue;
            const double birthSeconds=double(d.delay)+offset;
            const double age=double(time)-birthSeconds;
            if(age<0 || age>=life) continue;
            for(int i=0;i<perBirth && out.size()<2048;++i) {
                const uint32_t seed=s.seed+uint32_t(birth)*3266489917u+uint32_t(i)*2246822519u;
                const double lifetime=life*(1.0-double(d.lifeVariation)*particleRandom(seed+101));
                if(lifetime<=0 || age>=lifetime) continue;
                const double phase=age/lifetime;
                const double launchAngle=double(s.direction)+(particleRandom(seed)-.5)*s.spread;
                const double speed=double(s.speed)*(1.0+d.speedVariation*(2.0*particleRandom(seed+17)-1.0));
                const double vx=std::cos(launchAngle)*speed,vy=std::sin(launchAngle)*speed;
                const double radius=std::max(0.0,double(s.radius));
                const double theta=particleRandom(seed+71)*2.0*pi;
                double x=0,y=0;
                if(d.emitterShape==2 || d.emitterShape==3) {
                    x=radius*(2.0*particleRandom(seed+41)-1.0);
                    if(d.emitterShape==2) y=radius*(2.0*particleRandom(seed+71)-1.0);
                } else {
                    const double r=d.emitterShape==1 ? radius : radius*std::sqrt(particleRandom(seed+41));
                    x=std::cos(theta)*r;y=std::sin(theta)*r;
                }
                // Exact solution of dv/dt = acceleration - damping*v.
                // A series avoids cancellation in the near-zero damping limit.
                const double z=damping*age;
                double travel=age,accelerationTravel=.5*age*age;
                if(z<.001) {
                    travel=age*(1.0-z/2.0+z*z/6.0-z*z*z/24.0);
                    accelerationTravel=age*age*(.5-z/6.0+z*z/24.0-z*z*z/120.0);
                } else {
                    travel=-std::expm1(-z)/damping;
                    accelerationTravel=(age-travel)/damping;
                }
                const double decay=std::exp(-z);
                double velocityX=vx*decay+d.wind*travel;
                double velocityY=vy*decay+double(s.gravity)*travel;
                x+=vx*travel+d.wind*accelerationTravel;
                y+=vy*travel+double(s.gravity)*accelerationTravel;
                // Analytic seeded flow. Position and tangent depend only on age,
                // never on integration steps or the order of preview requests.
                if(d.turbulence>0) {
                    const double frequency=2*pi*d.turbulenceHz,seedPhase=particleRandom(seed+157)*2*pi;
                    const double attack=1-std::exp(-age*3),derivative=3*std::exp(-age*3);
                    const double a=frequency*age+seedPhase,b=frequency*.731*age+seedPhase*1.37;
                    const double dx=std::sin(a)-std::sin(seedPhase),dy=std::cos(b)-std::cos(seedPhase*1.37);
                    x+=d.turbulence*attack*dx;y+=d.turbulence*attack*dy;
                    velocityX+=d.turbulence*(derivative*dx+attack*frequency*std::cos(a));
                    velocityY+=d.turbulence*(derivative*dy-attack*frequency*.731*std::sin(b));
                }
                const double size=std::max(0.0,double(s.size))*
                    (1.0+d.sizeVariation*(2.0*particleRandom(seed+31)-1.0))*
                    (1.0+(double(d.endSize)-1.0)*phase);
                const double alpha=std::min(1.0,age/.035)*
                    std::pow(std::max(0.0,1.0-phase),std::max(.2,double(s.fade)));
                const double alignment=d.shape==1 ?
                    ((velocityX!=0 || velocityY!=0) ? std::atan2(velocityY,velocityX) : launchAngle) : 0.0;
                const double angle=std::remainder(alignment+double(d.spin)*(pi/180.0)*age,2.0*pi);
                // Extreme finite base settings can exceed the float output domain.
                const double limit=std::numeric_limits<float>::max();
                if(std::abs(x)>limit || std::abs(y)>limit || size>limit ||
                   std::abs(velocityX)>limit || std::abs(velocityY)>limit) continue;
                ParticlePoint point{float(x),float(y),float(size),float(alpha),float(birthSeconds),
                    std::min(float(phase),std::nextafter(1.f,0.f)),float(angle),float(velocityX),float(velocityY)};
                if(finitePoint(point)) out.push_back(point);
            }
        }
        return out;
    }
    // Legacy arithmetic and ordering are intentionally unchanged for finite output.
    const float rate=std::clamp(s.rate,1.f,256.f),life=std::clamp(s.life,.05f,10.f);
    const float period=s.continuous ? 1.f/rate : std::max(.05f,s.period);
    const int perBirth=s.continuous ? 1 : int(rate);
    if(double(time/period)>=maxBirthIndex) return out;
    const int64_t first=std::max<int64_t>(0,int64_t(std::floor((time-life)/period)));
    const int64_t last=int64_t(std::floor(time/period));
    int examined=0;
    for(int64_t birth=last;birth>=first && out.size()<2048 && examined<maxBirthChecks;--birth,++examined) {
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
            const ParticlePoint point{std::cos(theta)*radius+std::cos(angle)*speed*travel,
                std::sin(theta)*radius+std::sin(angle)*speed*travel+s.gravity*gravity,
                s.size*(.6f+.8f*particleRandom(seed+31))*(1-.6f*phase),fadeIn*fadeOut};
            if(finitePoint(point)) out.push_back(point);
        }
    }
    return out;
}
}
