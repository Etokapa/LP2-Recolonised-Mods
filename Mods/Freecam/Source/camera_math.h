#pragma once
#include <cmath>
#include <algorithm>

namespace freecam {
constexpr float pi=3.14159265358979323846f, radians=pi/180.0f;
struct Vec { float x,y,z; };
inline Vec operator+(Vec a,Vec b){return {a.x+b.x,a.y+b.y,a.z+b.z};}
inline Vec operator-(Vec a,Vec b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
inline Vec operator*(Vec a,float b){return {a.x*b,a.y*b,a.z*b};}
inline float Dot(Vec a,Vec b){return a.x*b.x+a.y*b.y+a.z*b.z;}
inline Vec Cross(Vec a,Vec b){return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
inline bool Finite(Vec a){return std::isfinite(a.x)&&std::isfinite(a.y)&&std::isfinite(a.z);}
inline bool Normalize(Vec& v){float n=Dot(v,v);if(!std::isfinite(n)||n<1e-12f)return false;v=v*(1/std::sqrt(n));return true;}
struct Pose { Vec position;float yaw=0,pitch=0,roll=0,fov=55; };
struct Basis { Vec forward,right,up; };
inline Basis Axes(const Pose& p) {
    const float sy=std::sin(p.yaw),cy=std::cos(p.yaw),sp=std::sin(p.pitch),cp=std::cos(p.pitch);
    const Vec f={sy*cp,sp,-cy*cp},r={cy,0,sy},u=Cross(r,f);
    const float c=std::cos(p.roll),s=std::sin(p.roll);
    return {f,r*c+u*s,u*c-r*s};
}
inline bool Capture(Pose& p,Vec position,Vec target,Vec up,float fov) {
    Vec f=target-position;
    if(!Finite(position)||!Finite(target)||!Finite(up)||!Normalize(f)||!Normalize(up)||
       !std::isfinite(fov)||fov<1||fov>175)return false;
    Vec side=Cross(f,up);if(!Normalize(side))return false;
    Pose result;result.position=position;result.fov=fov;
    result.yaw=std::atan2(f.x,-f.z);
    result.pitch=std::asin(std::clamp(f.y,-1.0f,1.0f));
    const auto b=Axes(result);
    result.roll=std::atan2(-Dot(up,b.right),Dot(up,b.up));
    p=result;return true;
}
inline void Turn(Pose& p,float yaw,float pitch,float roll) {
    p.yaw=std::remainder(p.yaw+yaw,2*pi);
    p.pitch=std::clamp(p.pitch+pitch,-89.5f*radians,89.5f*radians);
    p.roll=std::remainder(p.roll+roll,2*pi);
}
inline void Move(Pose& p,float forward,float right,float vertical,float distance) {
    const auto b=Axes(p);Vec d=b.forward*forward+b.right*right+Vec{0,vertical,0};
    if(Normalize(d))p.position=p.position+d*distance;
}
// Same right-handed, row-vector layout as the game's look-at helper.
inline void View(const Pose& p,float* m) {
    const auto b=Axes(p);const Vec back=b.forward*-1;
    m[0]=b.right.x;m[1]=b.up.x;m[2]=back.x;m[3]=0;
    m[4]=b.right.y;m[5]=b.up.y;m[6]=back.y;m[7]=0;
    m[8]=b.right.z;m[9]=b.up.z;m[10]=back.z;m[11]=0;
    m[12]=-Dot(p.position,b.right);m[13]=-Dot(p.position,b.up);m[14]=-Dot(p.position,back);m[15]=1;
}
}
