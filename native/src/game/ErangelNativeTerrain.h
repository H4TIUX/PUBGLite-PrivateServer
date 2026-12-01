#pragma once

#include "game/ErangelBattleRoyale.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <istream>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace ogbg::game::erangel {

class NativeTerrain {
public:
    bool load(std::istream& input) {
        std::string header;
        if (!std::getline(input,header) || header != "OGBG_ERANGEL_H3") return false;

        NativeTerrain loaded;
        loaded.samples_.resize(kPatchCount*kPatchCount*kSamplesPerPatch);
        for (std::size_t patch=0; patch<kPatchCount*kPatchCount; ++patch) {
            const auto first=patch*kSamplesPerPatch;
            auto* heights=loaded.samples_.data()+first;
            if (!input.read(reinterpret_cast<char*>(heights),kSamplesPerPatch*sizeof(*heights))) return false;

            std::uint16_t irregularCount=0;
            if (!readWord(input,irregularCount) || irregularCount>=kSamplesPerPatch) return false;
            for (unsigned i=0; i<irregularCount; ++i) {
                std::uint16_t index=0;
                if (!readWord(input,index) || index/kSamplesPerSide>=kQuadsPerSide ||
                    index%kSamplesPerSide>=kQuadsPerSide) return false;
                const auto flags=input.get();
                if (flags<=0 || flags>7 || !loaded.regularExceptions_.emplace(first+index,flags).second)
                    return false;
            }
        }
        if (input.peek()!=std::char_traits<char>::eof()) return false;
        *this=std::move(loaded);
        return true;
    }

    bool available() const { return !samples_.empty(); }

    std::optional<float> height(float x,float y) const {
        if (!available() || !std::isfinite(x) || !std::isfinite(y) ||
            x<0.f || y<0.f || x>=kMapWidth || y>=kMapWidth) return {};

        const auto patchX=static_cast<int>(x/kPatchWorldSize);
        const auto patchY=static_cast<int>(y/kPatchWorldSize);
        // PhysX rows run toward decreasing world X on the baked Landscape proxy.
        const float localRow=std::clamp(((patchX+1)*kPatchWorldSize-x)/kSampleSpacing,0.f,float(kQuadsPerSide));
        const float localColumn=std::clamp((y-patchY*kPatchWorldSize)/kSampleSpacing,0.f,float(kQuadsPerSide));
        const auto row=(std::min)(int(kQuadsPerSide-1),static_cast<int>(localRow));
        const auto column=(std::min)(int(kQuadsPerSide-1),static_cast<int>(localColumn));
        const float r=localRow-row, c=localColumn-column;
        const auto index=(patchX*kPatchCount+patchY)*kSamplesPerPatch+row*kSamplesPerSide+column;
        const float h00=samples_[index], h01=samples_[index+1];
        const float h10=samples_[index+kSamplesPerSide], h11=samples_[index+kSamplesPerSide+1];

        const auto exception=regularExceptions_.find(index);
        const unsigned flags=exception==regularExceptions_.end()?0:exception->second;
        const bool sameDiagonal=(flags&1u)!=0;
        const bool secondTriangle=sameDiagonal ? c>r : r+c>1.f;
        if (flags & (secondTriangle ? 4u : 2u)) return {};

        float result;
        if (sameDiagonal) {
            result=secondTriangle ? h00*(1.f-c)+h01*(c-r)+h11*r
                                  : h00*(1.f-r)+h10*(r-c)+h11*c;
        } else {
            result=secondTriangle ? h11*(r+c-1.f)+h10*(1.f-c)+h01*(1.f-r)
                                  : h00*(1.f-r-c)+h10*r+h01*c;
        }
        return result*(100.f/128.f);
    }

private:
    static bool readWord(std::istream& input,std::uint16_t& value) {
        const auto highLow=input.get();
        const auto high=input.get();
        if (highLow<0 || high<0) return false;
        value=static_cast<std::uint16_t>(highLow|(high<<8));
        return true;
    }

    static constexpr std::size_t kPatchCount=32;
    static constexpr std::size_t kQuadsPerSide=126;
    static constexpr std::size_t kSamplesPerSide=kQuadsPerSide+1;
    static constexpr std::size_t kSamplesPerPatch=kSamplesPerSide*kSamplesPerSide;
    static constexpr float kSampleSpacing=200.f;
    static constexpr float kPatchWorldSize=kQuadsPerSide*kSampleSpacing;
    std::vector<std::int16_t> samples_;
    std::map<std::size_t,unsigned> regularExceptions_;
};

}
