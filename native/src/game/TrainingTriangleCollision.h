#pragma once

// Experimental partial static collision. Kinds 3 and 4 contain unclosed
// triangle meshes; kind 4 uses front faces for ray and sphere sweeps.
#include "TrainingSphereSweep.h"

namespace ogbg::game::training::collision {
struct TriangleHull {
 unsigned char kind=0,mode=0,objectType=0;std::array<unsigned char,32> responses{};
 Vec3 lo{},hi{},centroid{};std::vector<Triangle> triangles;
};
class TriangleFixture {
public:
 std::array<unsigned char,32> clientHash{},sourceHash{};std::uint32_t missingSpheres=0,missingCapsules=0;
 std::vector<TriangleHull> hulls;
 bool load(std::istream& in,const std::array<unsigned char,32>& expectedClient){
  TriangleFixture out;char magic[8]{};std::uint32_t version=0,count=0;
  if(!readBytes(in,magic,8)||std::memcmp(magic,"LTTRI1\0\0",8)||!readU32(in,version)||version!=1||!readBytes(in,out.clientHash.data(),32)||out.clientHash!=expectedClient||!readBytes(in,out.sourceHash.data(),32)||!readU32(in,count)||count==0||count>100000||!readU32(in,out.missingSpheres)||!readU32(in,out.missingCapsules))return false;
  out.hulls.reserve(count);
  for(unsigned i=0;i<count;++i){TriangleHull hull;std::uint32_t triangles=0;
   if(!readBytes(in,&hull.kind,1)||!readBytes(in,&hull.mode,1)||!readBytes(in,&hull.objectType,1)||(hull.kind<1||hull.kind>4)||(hull.mode!=1&&hull.mode!=3)||hull.objectType>=32||!readBytes(in,hull.responses.data(),32))return false;
   for(auto r:hull.responses)if(r>2)return false;
   if(!readVec(in,hull.lo)||!readVec(in,hull.hi)||hull.lo.x>hull.hi.x||hull.lo.y>hull.hi.y||hull.lo.z>hull.hi.z||!readU32(in,triangles)||triangles==0||(hull.kind<=2&&triangles<4)||triangles>10000)return false;
   detail::DVec sum{0,0,0};hull.triangles.reserve(triangles);
   for(unsigned j=0;j<triangles;++j){Triangle t;if(!readVec(in,t.a)||!readVec(in,t.b)||!readVec(in,t.c))return false;
    auto n=detail::cross(detail::sub(detail::v(t.b),detail::v(t.a)),detail::sub(detail::v(t.c),detail::v(t.a)));if(detail::dot(n,n)<1e-18)return false;
    for(auto v:{t.a,t.b,t.c}){if(v.x<hull.lo.x-0.1f||v.x>hull.hi.x+0.1f||v.y<hull.lo.y-0.1f||v.y>hull.hi.y+0.1f||v.z<hull.lo.z-0.1f||v.z>hull.hi.z+0.1f)return false;sum=detail::add(sum,detail::v(v));}hull.triangles.push_back(t);
   }
   sum=detail::mul(sum,1.0/(3*triangles));hull.centroid={float(sum.x),float(sum.y),float(sum.z)};out.hulls.push_back(std::move(hull));
  }
  if(in.peek()!=std::char_traits<char>::eof())return false;
  *this=std::move(out);return true;
 }
 SphereTriangleHit sweep(Vec3 start,Vec3 end,float radius,unsigned type,const std::array<unsigned char,32>& responses,bool anyHit=false)const{
  SphereTriangleHit best;if(radius<0||!std::isfinite(radius)||type>=32||!detail::finite(detail::v(start))||!detail::finite(detail::v(end)))return best;
  const double padding=double(radius)+.1;
  const double minX=(std::min)(start.x,end.x)-padding,maxX=(std::max)(start.x,end.x)+padding;
  const double minY=(std::min)(start.y,end.y)-padding,maxY=(std::max)(start.y,end.y)+padding;
  const double minZ=(std::min)(start.z,end.z)-padding,maxZ=(std::max)(start.z,end.z)+padding;
  for(const auto& hull:hulls){if(hull.responses[type]!=2||responses[hull.objectType]!=2)continue;
   if(maxX<hull.lo.x||minX>hull.hi.x||maxY<hull.lo.y||minY>hull.hi.y||maxZ<hull.lo.z||minZ>hull.hi.z)continue;
   bool inside=hull.kind<=2;if(inside)for(const auto& t:hull.triangles){auto a=detail::v(t.a);auto n=detail::cross(detail::sub(detail::v(t.b),a),detail::sub(detail::v(t.c),a));if(detail::dot(n,detail::sub(detail::v(hull.centroid),a))>0)n=detail::mul(n,-1);if(detail::dot(n,detail::sub(detail::v(start),a))>1e-4*std::sqrt(detail::dot(n,n))){inside=false;break;}}
   if(inside)return {true,true,0,{}};
   for(const auto& t:hull.triangles){
    if(maxZ<(std::min)({t.a.z,t.b.z,t.c.z})||minZ>(std::max)({t.a.z,t.b.z,t.c.z})||
       maxX<(std::min)({t.a.x,t.b.x,t.c.x})||minX>(std::max)({t.a.x,t.b.x,t.c.x})||
       maxY<(std::min)({t.a.y,t.b.y,t.c.y})||minY>(std::max)({t.a.y,t.b.y,t.c.y}))continue;
    if(hull.kind==4){const auto n=detail::cross(detail::sub(detail::v(t.b),detail::v(t.a)),detail::sub(detail::v(t.c),detail::v(t.a)));const auto facing=detail::dot(n,detail::sub(detail::v(end),detail::v(start)));if(facing>0||(facing==0&&radius==0))continue;}auto hit=sweepSphereTriangle(start,end,radius,t);
    if(hull.kind==4&&hit.startsOverlapping&&radius>0){
     // One-sided level meshes resolve initial overlap towards the front face.
     // The graphical host reports that normal even when the sphere centre is
     // just behind the triangle; a nearest-point normal would point backwards.
     using namespace detail;const auto a=v(t.a),p=v(start),front=unit(cross(sub(v(t.b),a),sub(v(t.c),a)));
     const auto closest=closestTriangle(p,a,v(t.b),v(t.c)),difference=sub(p,closest);
     const double signedDistance=dot(sub(p,a),front),distance=std::sqrt(dot(difference,difference));
     if(signedDistance<0){hit.normal={float(front.x),float(front.y),float(front.z)};hit.penetrationDepth=float(radius-signedDistance);}
     else hit.penetrationDepth=float((std::max)(0.,double(radius)-distance));
    }
    if(hit.hit&&anyHit)return hit;
    if(hit.hit&&(!best.hit||hit.fraction<best.fraction))best=hit;}
  }
  return best;
 }
};
}
