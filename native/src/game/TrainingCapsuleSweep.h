#pragma once

// Experimental mathematical sphere-versus-capsule query. World geometry and
// collision-channel selection are supplied separately by the caller.
#include "TrainingSphereSweep.h"

namespace ogbg::game::training::collision {
struct Capsule {Vec3 a{},b{};float radius=0;};
inline SphereTriangleHit sweepSphereCapsule(Vec3 start,Vec3 end,float radius,const Capsule& capsule){
 using namespace detail;SphereTriangleHit best;auto p=v(start),velocity=sub(v(end),p),a=v(capsule.a),b=v(capsule.b);
 if(!finite(p)||!finite(velocity)||!finite(a)||!finite(b)||!std::isfinite(radius)||radius<0||!std::isfinite(capsule.radius)||capsule.radius<0)return best;
 auto axis=sub(b,a);double length2=dot(axis,axis),combined=double(radius)+capsule.radius,r2=combined*combined;
 auto closest=[&](DVec center){if(length2<1e-18)return a;double u=dot(sub(center,a),axis)/length2;return add(a,mul(axis,(std::max)(0.,(std::min)(1.,u))));};
 auto normal=[&](DVec center,DVec target){auto result=unit(sub(center,target));if(dot(result,result)<0.5)result=unit(mul(velocity,-1));return Vec3{float(result.x),float(result.y),float(result.z)};};
 auto atStart=closest(p);if(dot(sub(p,atStart),sub(p,atStart))<=r2+1e-9)return {true,true,0,normal(p,atStart)};
 auto consider=[&](double t){if(t<0||t>1||(best.hit&&t>=best.fraction))return;auto center=add(p,mul(velocity,t)),target=closest(center);double d2=dot(sub(center,target),sub(center,target));if(std::abs(d2-r2)>1e-5*(1+r2))return;best={true,false,t,normal(center,target)};};
 auto roots=[&](DVec m,DVec w,auto accept){double aa=dot(w,w);if(aa<1e-20)return;double bb=2*dot(m,w),cc=dot(m,m)-r2,disc=bb*bb-4*aa*cc;if(disc<0)return;double d=std::sqrt(disc);accept((-bb-d)/(2*aa));accept((-bb+d)/(2*aa));};
 roots(sub(p,a),velocity,consider);roots(sub(p,b),velocity,consider);
 if(length2>=1e-18){auto m=sub(p,a);auto mp=sub(m,mul(axis,dot(m,axis)/length2));auto vp=sub(velocity,mul(axis,dot(velocity,axis)/length2));roots(mp,vp,[&](double t){if(t<0||t>1)return;auto center=add(p,mul(velocity,t));double u=dot(sub(center,a),axis)/length2;if(u>=0&&u<=1)consider(t);});}
 return best;
}
}
