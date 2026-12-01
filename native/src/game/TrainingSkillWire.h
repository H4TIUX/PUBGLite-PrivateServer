#pragma once
#include "net/UeBitStream.h"

namespace ogbg::game::training {
// UAESkillManagerComponent inherits two ActorComponent net fields, five
// UTSkillManagerComponent fields and one UAESkillManagerComponent field.
// Field 4 is UTSkillManagerComponent::ServerTriggerEvent(SkillID, EventType).
struct SkillTriggerEvent { int skillId=0; unsigned eventType=0; };
struct SkillRandomSeed { std::int32_t value=0; };

// UAESkillManagerComponent::ServerTriggerCurSkillEvent. Event 1 is the
// client's grenade-mode-change event; it does not carry the target mode.
inline bool readCurrentSkillEvent(net::BitReader& reader,unsigned& event) {
    if(reader.readIntWrapped(8)!=7 || reader.isError())return false;
    const auto count=reader.readIntPacked();
    if(reader.isError() || count>reader.bitsLeft())return false;
    const auto end=reader.posBits()+count;
    net::BitReader args=reader;args.setNumBits(end);
    event=args.readBit()?static_cast<unsigned>(args.readIntWrapped(11)):0;
    if(args.isError() || !args.atEnd() || event>=11)return false;
    reader.skipBits(count);
    return !reader.isError()&&reader.atEnd();
}

inline bool readSkillRandomSeed(net::BitReader& reader, SkillRandomSeed& seed) {
    if(reader.readIntWrapped(8)!=3 || reader.isError())return false;
    const auto count=reader.readIntPacked();
    if(reader.isError() || count>reader.bitsLeft())return false;
    const auto end=reader.posBits()+count;
    net::BitReader args=reader;args.setNumBits(end);
    seed.value=args.readBit()?args.readInt32():0;
    if(args.isError() || !args.atEnd())return false;
    reader.skipBits(count);
    return !reader.isError()&&reader.atEnd();
}

inline bool readSkillTriggerEvent(net::BitReader& reader, SkillTriggerEvent& event) {
    if(reader.readIntWrapped(8)!=4 || reader.isError())return false;
    const auto count=reader.readIntPacked();
    if(reader.isError() || count>reader.bitsLeft())return false;
    const auto end=reader.posBits()+count;
    net::BitReader args=reader;args.setNumBits(end);
    event.skillId=args.readBit()?args.readInt32():0;
    event.eventType=args.readBit()?static_cast<unsigned>(args.readIntWrapped(14)):0;
    if(args.isError() || !args.atEnd() || event.skillId<0 || event.eventType>=13)return false;
    reader.skipBits(count);
    return !reader.isError()&&reader.atEnd();
}
}
