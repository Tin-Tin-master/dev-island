#pragma once
// C++ adaptation of Louis Raillé's MIT windows/src/core/anim.ts at
// 202082ee0204bbc4fb78d8178cea3f0c6fcc34e4. Original and license: third_party/coucou.
#include <algorithm>
#include <cmath>
#include <numbers>
namespace Coucou {
inline double out(double t){return 1-std::pow(1-t,3);}
inline double inOut(double t){return t<.5?4*t*t*t:1-std::pow(-2*t+2,3)/2;}
inline double back(double t){return 1+2.7*std::pow(t-1,3)+1.7*std::pow(t-1,2);}
inline double linear(double t){return t;}
inline double easeIn(double t){return t*t*t;}
inline double lerp(double a,double b,double t){return a+(b-a)*t;}
inline double clamp(double v,double lo,double hi){return std::clamp(v,lo,hi);}
inline double seg(double t,double a,double b){return clamp((t-a)/(b-a),0,1);}
inline double cubicBezier(double x,double x1,double y1,double x2,double y2){
    const auto curve=[](double t,double a,double b){return (1-t)*(1-t)*3*t*a+3*(1-t)*t*t*b+t*t*t;};
    double lo=0,hi=1,t=x;for(int i=0;i<12;++i){if(curve(t,x1,x2)<x)lo=t;else hi=t;t=(lo+hi)/2;}return curve(t,y1,y2);
}
inline double closeCurve(double t){return cubicBezier(t,.45,0,.2,1);}
struct Spring {
    double value=0,target=0,velocity=0,omega=2*std::numbers::pi/.5,zeta=.72;
    explicit Spring(double value=0):value(value),target(value){}
    void configure(double response,double damping){omega=2*std::numbers::pi/response;zeta=damping;}
    void set(double v){value=target=v;velocity=0;}
    bool settled()const{return std::abs(target-value)<.01&&std::abs(velocity)<.05;}
    void step(double dt){const int steps=std::max(1,int(std::ceil(dt/(1./240))));const double h=dt/steps;for(int i=0;i<steps;++i){const double acc=omega*omega*(target-value)-2*zeta*omega*velocity;velocity+=acc*h;value+=velocity*h;}}
};
class Tracked {
public:
    enum Mode {Idle,Springing,Curve};
    explicit Tracked(double value=0):spring(value){}
    double value()const{return spring.value;}
    bool animating()const{return mode!=Idle;}
    void jump(double value){spring.set(value);mode=Idle;}
    void springTo(double value,double response=.5,double damping=.72){spring.configure(response,damping);spring.target=value;mode=Springing;}
    void curveTowards(double value,double durationMs,double now,bool cubicIn=false){from=spring.value;to=value;start=now;duration=durationMs;spring.target=value;spring.velocity=0;easeInCurve=cubicIn;mode=Curve;}
    void step(double dt,double now){
        if(mode==Springing){spring.step(dt);if(spring.settled()){spring.set(spring.target);mode=Idle;}}
        else if(mode==Curve){const double p=clamp((now-start)/duration,0,1);spring.value=lerp(from,to,easeInCurve?easeIn(p):closeCurve(p));if(p>=1){spring.set(to);mode=Idle;}} // Snap endpoint so no invisible window survives a subpixel residual.
    }
private:
    Spring spring;Mode mode=Idle;double from=0,to=0,start=0,duration=340;bool easeInCurve=false;
};
}
