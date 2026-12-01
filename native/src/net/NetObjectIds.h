#pragma once
#include <cstdint>
#include <limits>
#include <map>
#include <string>
#include <utility>
#include <vector>
#include "net/UeBitStream.h"

namespace ogbg::net {
// Per-connection identifiers for objects added after the recorded bootstrap.
// Reserve the entire bootstrap first (including outer references), not just the
// exports that have already been sent: later recorded vehicles also own GUIDs.
class NetObjectIds {
public:
    bool useFreshNamespace(){if(!names_.empty())return false;next_=2;return true;}
    void reserveThrough(std::uint32_t guid) {
        if (guid >= next_) next_ = static_cast<std::uint64_t>(guid) + 1;
    }
    bool reserveExports(const unsigned char* data, std::size_t bits) {
        BitReader r(data, bits);
        if (r.readBit()) return !r.isError(); // RepLayout exports have no object GUIDs
        auto count = r.readUInt32();
        if (r.isError() || count > 8192) return false;
        for (std::uint32_t i=0;i<count;++i) if(!readReference(r,0)) return false;
        return !r.isError();
    }
    std::uint32_t named(std::uint32_t outer, const std::string& name, bool dynamic) {
        auto key = std::make_pair(outer,name);
        auto found = names_.find(key);
        if (found != names_.end()) return found->second;
        // Unreal uses even IDs for dynamic objects, odd for static level objects.
        auto id = next_;
        if ((id & 1) != (dynamic ? 0u : 1u)) ++id;
        if (id > (std::numeric_limits<std::uint32_t>::max)()) return 0;
        next_ = id+1;
        paths_.emplace(static_cast<std::uint32_t>(id),key);
        names_.emplace(std::move(key),static_cast<std::uint32_t>(id));
        return static_cast<std::uint32_t>(id);
    }
    // Once an exported scene object is known, clients send only its GUID.
    // Recover its complete component-to-package identity from our own registry.
    bool hierarchy(std::uint32_t guid,std::vector<std::string>& names)const{
        names.clear();
        for(unsigned depth=0;guid&&depth<32;++depth){
            const auto found=paths_.find(guid);
            if(found==paths_.end()){names.clear();return false;}
            names.push_back(found->second.second);guid=found->second.first;
        }
        if(guid){names.clear();return false;}
        return !names.empty();
    }
private:
    bool readReference(BitReader& r, unsigned depth) {
        if (depth > 32) return false;
        auto guid = r.readIntPacked();
        if (r.isError()) return false;
        reserveThrough(guid);
        if (!guid) return true;
        auto flags = r.readUInt8();
        if (flags & ~7u) return false;
        if (flags & 1u) {
            if (!readReference(r,depth+1)) return false;
            r.readString();
            if (flags & 4u) r.readUInt32();
        }
        return !r.isError();
    }
    std::uint64_t next_=50000;
    std::map<std::pair<std::uint32_t,std::string>,std::uint32_t> names_;
    std::map<std::uint32_t,std::pair<std::uint32_t,std::string>> paths_;
};
}
