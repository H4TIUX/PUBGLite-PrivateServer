#pragma once

// Experimental subset of uniformly scaled static capsule collision only.
#include "TrainingCapsuleSweep.h"

namespace ogbg::game::training::collision {
struct CapsuleObject {unsigned char mode=0,type=0;std::array<unsigned char,32> responses{};Capsule shape;};
class CapsuleFixture {
public:
 std::array<unsigned char,32> clientHash{},sourceHash{};std::vector<CapsuleObject> capsules;
 bool load(std::istream& in,const std::array<unsigned char,32>& expected){
  CapsuleFixture out;char magic[8]{};std::uint32_t version=0,count=0;
  if(!readBytes(in,magic,8)||std::memcmp(magic,"LTCAP1\0\0",8)||!readU32(in,version)||version!=1||!readBytes(in,out.clientHash.data(),32)||out.clientHash!=expected||!readBytes(in,out.sourceHash.data(),32)||!readU32(in,count)||count>100000)return false;
  out.capsules.reserve(count);
  for(unsigned i=0;i<count;++i){CapsuleObject o;if(!readBytes(in,&o.mode,1)||!readBytes(in,&o.type,1)||(o.mode!=1&&o.mode!=3)||o.type>=32||!readBytes(in,o.responses.data(),32))return false;
   for(auto response:o.responses)if(response>2)return false;
   if(!readVec(in,o.shape.a)||!readVec(in,o.shape.b)||!readFloat(in,o.shape.radius)||o.shape.radius<=0)return false;
   out.capsules.push_back(o);
  }
  if(in.peek()!=std::char_traits<char>::eof())return false;
  *this=std::move(out);return true;
 }
 SphereTriangleHit sweep(Vec3 start,Vec3 end,float radius,unsigned type,const std::array<unsigned char,32>& responses)const{
  SphereTriangleHit best;if(type>=32)return best;
  for(const auto& o:capsules){if(o.responses[type]!=2||responses[o.type]!=2)continue;auto hit=sweepSphereCapsule(start,end,radius,o.shape);if(hit.hit&&(!best.hit||hit.fraction<best.fraction))best=hit;}
  return best;
 }
};
}
