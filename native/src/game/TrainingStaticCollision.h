#pragma once

// Experimental, incomplete Training collision fixture. This does not contain
// landscape, complex meshes or every actor and must not be used as full physics.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <istream>
#include <limits>
#include <vector>

namespace ogbg::game::training::collision {
struct Vec3 {float x=0,y=0,z=0;};
struct Plane {Vec3 normal;float offset=0;};
struct Hull {unsigned char kind=0,mode=0,objectType=0;std::array<unsigned char,32> responses{};Vec3 lo,hi;std::vector<Plane> planes;};
struct Hit {bool hit=false,startsInside=false;float fraction=1;Vec3 normal{};std::size_t hull=0;};

inline bool readBytes(std::istream& in,void* p,std::size_t size){return bool(in.read(static_cast<char*>(p),static_cast<std::streamsize>(size)));}
inline bool readU32(std::istream& in,std::uint32_t& v){unsigned char b[4]{};if(!readBytes(in,b,4))return false;v=std::uint32_t(b[0])|(std::uint32_t(b[1])<<8)|(std::uint32_t(b[2])<<16)|(std::uint32_t(b[3])<<24);return true;}
inline bool readFloat(std::istream& in,float& v){std::uint32_t bits=0;if(!readU32(in,bits))return false;std::memcpy(&v,&bits,4);return std::isfinite(v);}
inline bool readVec(std::istream& in,Vec3& v){return readFloat(in,v.x)&&readFloat(in,v.y)&&readFloat(in,v.z);}

class Fixture {
public:
 std::array<unsigned char,32> clientHash{},sourceHash{};
 std::uint32_t invalid=0,missingSpheres=0,missingCapsules=0;
 std::vector<Hull> hulls;
 bool load(std::istream& in,const std::array<unsigned char,32>& expectedClient){
  Fixture tmp;char magic[8]{};std::uint32_t version=0,count=0;
  if(!readBytes(in,magic,8)||std::memcmp(magic,"LTCOL1\0\0",8)||!readU32(in,version)||version!=1||
     !readBytes(in,tmp.clientHash.data(),32)||tmp.clientHash!=expectedClient||!readBytes(in,tmp.sourceHash.data(),32)||
     !readU32(in,count)||!readU32(in,tmp.invalid)||!readU32(in,tmp.missingSpheres)||!readU32(in,tmp.missingCapsules)||count==0||count>100000)return false;
  tmp.hulls.reserve(count);
  for(std::uint32_t i=0;i<count;++i){
   Hull h;std::uint32_t n=0;if(!readBytes(in,&h.kind,1)||!readBytes(in,&h.mode,1)||!readBytes(in,&h.objectType,1)||
      (h.kind!=1&&h.kind!=2)||(h.mode!=1&&h.mode!=3)||h.objectType>=32||!readBytes(in,h.responses.data(),32))return false;
   for(auto response:h.responses)if(response>2)return false;
   if(!readVec(in,h.lo)||!readVec(in,h.hi)||h.lo.x>h.hi.x||h.lo.y>h.hi.y||h.lo.z>h.hi.z||!readU32(in,n)||n<4||n>1024)return false;
   h.planes.reserve(n);for(std::uint32_t j=0;j<n;++j){Plane p;if(!readVec(in,p.normal)||!readFloat(in,p.offset))return false;
    const float mag=p.normal.x*p.normal.x+p.normal.y*p.normal.y+p.normal.z*p.normal.z;if(mag<0.98f||mag>1.02f)return false;h.planes.push_back(p);}
   tmp.hulls.push_back(std::move(h));
  }
  if(in.peek()!=std::char_traits<char>::eof())return false;
  *this=std::move(tmp);return true;
 }
 // A radius expands each plane and is conservative at hull edges/corners.
 // This is not an exact swept-sphere solver and does not test missing geometry.
 Hit sweep(const Vec3& start,const Vec3& end,float radius,unsigned projectileType,const std::array<unsigned char,32>& projectileResponses)const{
  Hit best;if(radius<0||!std::isfinite(radius)||projectileType>=32||!std::isfinite(start.x)||!std::isfinite(start.y)||!std::isfinite(start.z)||!std::isfinite(end.x)||!std::isfinite(end.y)||!std::isfinite(end.z))return best;
  for(std::size_t i=0;i<hulls.size();++i){const auto& h=hulls[i];if(h.responses[projectileType]!=2||projectileResponses[h.objectType]!=2)continue;
   // A small conservative margin accommodates serialized float roundoff.
   const float padding=radius+0.1f;
   if((std::max)(start.x,end.x)+padding<h.lo.x||(std::min)(start.x,end.x)-padding>h.hi.x||
      (std::max)(start.y,end.y)+padding<h.lo.y||(std::min)(start.y,end.y)-padding>h.hi.y||
      (std::max)(start.z,end.z)+padding<h.lo.z||(std::min)(start.z,end.z)-padding>h.hi.z)continue;
   float enter=0,leave=1;bool inside=true;Vec3 normal{};bool reject=false;
   for(const auto& p:h.planes){
    const float a=p.normal.x*start.x+p.normal.y*start.y+p.normal.z*start.z+p.offset-radius;
    const float b=p.normal.x*end.x+p.normal.y*end.y+p.normal.z*end.z+p.offset-radius;
    if(a>0)inside=false;
    if(a>0&&b>0){reject=true;break;}
    if(a>0&&b<=0){float t=a/(a-b);if(t>enter){enter=t;normal=p.normal;}}
    else if(a<=0&&b>0)leave=(std::min)(leave,a/(a-b));
    if(enter>leave){reject=true;break;}
   }
   if(!reject&&enter<=best.fraction){best={true,inside,enter,normal,i};}
  }
  return best;
 }
};
}
