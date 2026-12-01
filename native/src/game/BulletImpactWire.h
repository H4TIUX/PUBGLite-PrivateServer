#pragma once
#include "net/ObjectReferenceWire.h"
#include "game/TrainingMovementWire.h"
#include <array>
#include <vector>
#include <cmath>
namespace ogbg::game::impact {
struct Part{std::string name;std::uint32_t checksum=0;};
struct Object{std::uint32_t guid=0,tailGuid=0;std::vector<Part> path;};
struct Hit{float time=1,point[3]{},location[3]{},normal[3]{},traceStart[3]{},traceEnd[3]{};Object material,actor,component;std::string bone="None";};
struct Event{std::uint32_t attack=0;bool pellet=false;Hit hit;float direction[3]{},speedLoss=0,distance=0;};
inline bool object(net::BitReader&r,Object&o){net::ClientObjectReference ref;if(!net::readClientObjectReference(r,ref))return false;o.guid=ref.guid;for(auto*p=&ref;p;p=p->outer.get()){if(p->path.empty()){if(p->guid>1)o.tailGuid=p->guid;break;}o.path.push_back({p->path,p->checksum});}return true;}
inline bool normal(net::BitReader&r,float(&v)[3]){double length=0;for(float&x:v){x=(int(r.readIntWrapped(65536))-32768)/32767.f;length+=double(x)*x;}return !r.isError()&&length<1.05;}
inline bool fname(net::BitReader&r,std::string&n){if(r.readBit()){if(r.readIntWrapped(410)!=0)return false;n="None";}else{n=r.readString();if(n.empty()||n.size()>128||r.readUInt32()!=0)return false;}return !r.isError();}
inline bool hit(net::BitReader&r,Hit&h){unsigned flags=0;for(int i=0;i<7;++i)flags|=r.readBit()<<i;h.time=r.readFloat();if(!std::isfinite(h.time)||h.time<0||h.time>1.01)return false;
 if(!movement::packedVector(r,20,1,h.location)||!normal(r,h.normal))return false;
 if(flags&4)std::copy(h.location,h.location+3,h.point);else if(!movement::packedVector(r,20,1,h.point))return false;
 if(!(flags&8)){float impactNormal[3]{};if(!normal(r,impactNormal))return false;std::copy(impactNormal,impactNormal+3,h.normal);}
 if(!movement::packedVector(r,20,1,h.traceStart)||!movement::packedVector(r,20,1,h.traceEnd))return false;
 if(!(flags&64)){const auto depth=r.readFloat();if(!std::isfinite(depth))return false;}if(!(flags&16))r.readInt32();
 if(!object(r,h.material)||!object(r,h.actor)||!object(r,h.component)||!fname(r,h.bone))return false;if(!(flags&32))r.readInt32();return !r.isError();}
inline bool list(net::BitReader r,std::vector<Event>&out){const auto field=r.readIntWrapped(18);const auto bits=r.readIntPacked();if(r.isError()||bits!=r.bitsLeft()||field!=4||!r.readBit())return false;const auto lo=r.readUInt8(),hi=r.readUInt8();const auto count=lo|(hi<<8);if(count>16)return false;
 std::vector<Event>events;for(unsigned i=0;i<count;++i){Event e;e.attack=r.readUInt32();e.pellet=r.readBit()!=0;if(!hit(r,e.hit)||!normal(r,e.direction))return false;e.speedLoss=r.readFloat();e.distance=r.readFloat();if(!std::isfinite(e.speedLoss)||!std::isfinite(e.distance)||e.distance<0||e.distance>2000000)return false;events.push_back(std::move(e));}if(r.isError()||!r.atEnd())return false;out=std::move(events);return true;}
inline bool vector(net::BitWriter&w,const float(&v)[3]){int p[3]{};unsigned maximum=0;for(int i=0;i<3;++i){if(!std::isfinite(v[i])||std::abs(v[i])>=1048576)return false;p[i]=int(std::floor(v[i]+.5f));maximum=(std::max)(maximum,unsigned(std::abs(p[i])));}unsigned bits=0;while(bits<19&&(1u<<(bits+1))<=maximum)++bits;const int bias=1<<(bits+1);w.writeIntWrapped(bits,20);for(int x:p)w.writeIntWrapped(x+bias,1<<(bits+2));return !w.isError();}
inline bool normal(net::BitWriter&w,const float(&v)[3]){for(float x:v){if(!std::isfinite(x)||std::abs(x)>1)return false;w.writeIntWrapped(int(std::floor(x*32767.f+.5f))+32768,65536);}return !w.isError();}
inline bool hit(net::BitWriter&w,const Hit&h,std::uint32_t material,std::uint32_t actor,std::uint32_t component){const bool separate=std::hypot(h.point[0]-h.location[0],h.point[1]-h.location[1],h.point[2]-h.location[2])>.1f;const unsigned flags=separate?0x79:0x7d;for(int i=0;i<7;++i)w.writeBit((flags>>i)&1);w.writeFloat(h.time);if(!vector(w,h.location)||!normal(w,h.normal)||(separate&&!vector(w,h.point))||!vector(w,h.traceStart)||!vector(w,h.traceEnd))return false;w.writeIntPacked(material);w.writeIntPacked(actor);w.writeIntPacked(component);w.writeBit(0);w.writeString(h.bone);w.writeUInt32(0);return !w.isError();}

}
