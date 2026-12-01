#pragma once
#include <cstdint>
#include "net/ObjectReferenceWire.h"

namespace ogbg::game::training {
// The M416 uses distinct client graphs for an empty magazine and a tactical
// reload. Their authority validation nodes must continue at the corresponding
// OWNER confirmation node, not at the server node sent in the request.
// Verified against the game's loaded effect definitions (2026-11-09).
inline std::int32_t reloadOwnerConfirmation(std::int32_t graph,std::int32_t authorityNode) {
    if(graph==944322513 && authorityNode==918583722) return 672847097;
    if(graph==738323140 && authorityNode==-267916189) return -1268500623;
    // The S1897's authority end node -1758239318 calls owner completion 1844411677.
    if ((graph == 741511526 || graph == -471478957) && authorityNode == -436845503) return 1844411677;
    return 0;
}
inline bool tacticalReloadGraph(std::int32_t graph) {
    return graph == 738323140 || graph == -471478957;
}
struct ReloadRequest {
    std::int32_t graph=0,uid=0,authorityNode=0,ownerNode=0;
    std::uint32_t source=0,target=0;
};
inline bool readReloadRequest(net::BitReader& r,ReloadRequest& request) {
    request.graph=r.readBit()?r.readInt32():0;
    request.uid=r.readBit()?r.readInt32():0;
    request.authorityNode=r.readBit()?r.readInt32():0;
    const auto object=[&](){net::ClientObjectReference ref;
        if(!r.readBit())return std::uint32_t(0);
        return net::readClientObjectReference(r,ref)&&ref.guid!=1?ref.guid:0;
    };
    request.source=object();request.target=object();
    const bool hasData=r.readBit()!=0;
    request.ownerNode=reloadOwnerConfirmation(request.graph,request.authorityNode);
    return !r.isError()&&r.atEnd()&&!hasData&&request.uid>0&&request.source&&request.target&&request.ownerNode;
}
}
