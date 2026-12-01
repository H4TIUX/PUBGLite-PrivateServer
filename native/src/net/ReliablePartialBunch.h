#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

namespace ogbg::net {
// Receives an already ordered reliable fragment chain. Nonfinal fragments
// are byte-aligned in the original protocol; the final one can end in bits.
// Each channel owns one bounded chain. Package-map exports are handled by
// the caller and must never be concatenated into actor-content data.
class ReliablePartialBunch {
public:
    enum class Result { Waiting, Ready, Rejected };
    static constexpr std::size_t maxBits=256u*1024u*8u;
    Result append(std::int32_t sequence,bool initial,bool final,
                  const std::vector<unsigned char>& data,std::size_t bits){
        if(initial)reset();
        if(bits>data.size()*8u||bits>maxBits||(!final&&(bits&7u))||
           (!initial&&(!active_||sequence!=lastSequence_+1))||bits_>maxBits-bits){reset();return Result::Rejected;}
        if(initial)active_=true;
        lastSequence_=sequence;
        const auto bytes=(bits+7u)/8u;
        data_.insert(data_.end(),data.begin(),data.begin()+bytes);
        bits_+=bits;
        if(!final)return Result::Waiting;
        active_=false;
        if(bits_&7u)data_.back()&=static_cast<unsigned char>((1u<<(bits_&7u))-1u);
        return Result::Ready;
    }
    void reset(){active_=false;bits_=0;data_.clear();}
    const std::vector<unsigned char>& data()const{return data_;}
    std::size_t bits()const{return bits_;}
private:
    bool active_=false;
    std::int32_t lastSequence_=0;
    std::size_t bits_=0;
    std::vector<unsigned char> data_;
};
}
