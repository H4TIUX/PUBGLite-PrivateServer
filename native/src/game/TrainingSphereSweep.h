#pragma once

// Experimental mathematical primitive. It is not connected to gameplay and
// does not supply the level geometry or a complete physics simulation.
#include "TrainingStaticCollision.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace ogbg::game::training::collision {
struct Triangle {Vec3 a,b,c;};
struct SphereTriangleHit {bool hit=false,startsOverlapping=false;double fraction=1;Vec3 normal{};float penetrationDepth=0;};
namespace detail {
struct DVec {double x,y,z;};
inline DVec v(Vec3 a){return {a.x,a.y,a.z};}
inline DVec add(DVec a,DVec b){return {a.x+b.x,a.y+b.y,a.z+b.z};}
inline DVec sub(DVec a,DVec b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
inline DVec mul(DVec a,double b){return {a.x*b,a.y*b,a.z*b};}
inline double dot(DVec a,DVec b){return a.x*b.x+a.y*b.y+a.z*b.z;}
inline DVec cross(DVec a,DVec b){return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
inline bool finite(DVec a){return std::isfinite(a.x)&&std::isfinite(a.y)&&std::isfinite(a.z);}
inline DVec unit(DVec a){double n=std::sqrt(dot(a,a));return n>1e-12?mul(a,1/n):DVec{0,0,0};}
inline DVec closestTriangle(DVec p,DVec a,DVec b,DVec c){
 const auto ab=sub(b,a),ac=sub(c,a),ap=sub(p,a);double d1=dot(ab,ap),d2=dot(ac,ap);
 if(d1<=0&&d2<=0)return a;
 const auto bp=sub(p,b);double d3=dot(ab,bp),d4=dot(ac,bp);
 if(d3>=0&&d4<=d3)return b;
 double vc=d1*d4-d3*d2;
 if(vc<=0&&d1>=0&&d3<=0)return add(a,mul(ab,d1/(d1-d3)));
 const auto cp=sub(p,c);double d5=dot(ab,cp),d6=dot(ac,cp);
 if(d6>=0&&d5<=d6)return c;
 double vb=d5*d2-d1*d6;
 if(vb<=0&&d2>=0&&d6<=0)return add(a,mul(ac,d2/(d2-d6)));
 double va=d3*d6-d5*d4;if(va<=0&&(d4-d3)>=0&&(d5-d6)>=0)return add(b,mul(sub(c,b),(d4-d3)/((d4-d3)+(d5-d6))));
 double denom=va+vb+vc;if(std::abs(denom)<1e-18)return a;
 return add(a,add(mul(ab,vb/denom),mul(ac,vc/denom)));
}
}

// Exact continuous sphere against one nondegenerate, double-sided triangle,
// including face, edge and vertex contacts. Coordinates are evaluated in
// double precision to retain accuracy far from the world origin.
inline SphereTriangleHit sweepSphereTriangle(Vec3 start,Vec3 end,float radius,const Triangle& triangle){
 using namespace detail;SphereTriangleHit hit;
 const auto p=v(start),velocity=sub(v(end),p),a=v(triangle.a),b=v(triangle.b),c=v(triangle.c);
 if(!finite(p)||!finite(velocity)||!finite(a)||!finite(b)||!finite(c)||!std::isfinite(radius)||radius<0)return hit;
 const auto n0=cross(sub(b,a),sub(c,a));if(dot(n0,n0)<1e-18)return hit;
 const auto n=unit(n0);const double r=radius,r2=r*r,tol=1e-9;
 auto normalAt=[&](DVec point,DVec closest){auto diff=sub(point,closest);auto normal=unit(diff);if(dot(normal,normal)<0.5)normal=dot(velocity,n)>0?mul(n,-1):n;return Vec3{float(normal.x),float(normal.y),float(normal.z)};};
 const auto nearest=closestTriangle(p,a,b,c);if(dot(sub(p,nearest),sub(p,nearest))<=r2+tol){hit={true,true,0,normalAt(p,nearest)};return hit;}
 auto record=[&](double t,DVec point,DVec closest){if(t>=-tol&&t<=1+tol&&t<hit.fraction+tol){t=(std::max)(0.,(std::min)(1.,t));if(!hit.hit||t<hit.fraction){hit={true,false,t,normalAt(point,closest)};}}};
 const double d=dot(sub(p,a),n),dn=dot(velocity,n);
 if(std::abs(dn)>1e-15)for(double side:{-1.,1.}){double t=(side*r-d)/dn;if(t<-tol||t>1+tol)continue;auto center=add(p,mul(velocity,t));auto projected=sub(center,mul(n,side*r));auto q=closestTriangle(projected,a,b,c);if(dot(sub(projected,q),sub(projected,q))<1e-10)record(t,center,q);}
 auto roots=[&](DVec m,DVec w,auto accept){double aa=dot(w,w);if(aa<1e-20)return;double bb=2*dot(m,w),cc=dot(m,m)-r2,disc=bb*bb-4*aa*cc;if(disc<-tol)return;double root=std::sqrt((std::max)(0.,disc));accept((-bb-root)/(2*aa));accept((-bb+root)/(2*aa));};
 for(auto vertex:{a,b,c})roots(sub(p,vertex),velocity,[&](double t){if(t>=-tol&&t<=1+tol)record(t,add(p,mul(velocity,t)),vertex);});
 for(auto edge: {std::pair<DVec,DVec>{a,b},{b,c},{c,a}}){auto axis=sub(edge.second,edge.first);double len2=dot(axis,axis);if(len2<1e-18)continue;auto m=sub(p,edge.first);auto mp=sub(m,mul(axis,dot(m,axis)/len2));auto vp=sub(velocity,mul(axis,dot(velocity,axis)/len2));
  roots(mp,vp,[&](double t){if(t<-tol||t>1+tol)return;auto center=add(p,mul(velocity,t));double u=dot(sub(center,edge.first),axis)/len2;if(u>=-tol&&u<=1+tol)record(t,center,add(edge.first,mul(axis,(std::max)(0.,(std::min)(1.,u)))));});}
 return hit;
}
}
