#pragma once
#include <memory>
#include <string>
#include "net/UeBitStream.h"
namespace ogbg::net {
// Client PackageMap references use NetGUID_Default (1) for objects for which
// the authority has not yet assigned a GUID. The outer is itself a reference,
// including its path when the entire level hierarchy is still unknown.
struct ClientObjectReference {
    std::uint32_t guid=0,checksum=0;
    unsigned flags=0;
    std::string path;
    std::unique_ptr<ClientObjectReference> outer;
};
inline bool readClientObjectReference(BitReader&r,ClientObjectReference&ref,unsigned depth=0){
    if(depth>=16)return false;
    ref.guid=r.readIntPacked();
    if(r.isError())return false;
    if(ref.guid!=1)return true;
    ref.flags=r.readUInt8();
    if(!(ref.flags&1)||(ref.flags&~7u))return false;
    ref.outer=std::make_unique<ClientObjectReference>();
    if(!readClientObjectReference(r,*ref.outer,depth+1))return false;
    ref.path=r.readString();
    if(ref.path.empty()||ref.path.size()>1024)return false;
    if(ref.flags&4)ref.checksum=r.readUInt32();
    return !r.isError();
}
}
