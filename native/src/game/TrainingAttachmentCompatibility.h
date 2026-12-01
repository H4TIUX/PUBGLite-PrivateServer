#pragma once
#include <cstdint>
#include <initializer_list>
#include <string_view>
#include "game/MagazineCapacityBonuses.h"
#include "game/MagazineReloadRates.h"

namespace ogbg::game::training {
inline bool trainingOpticPickupSupported(int id){
    return id==203001||id==203002||id==203003||id==203004||id==203005||id==203014||id==203015;
}
inline int attachmentSocket(int id){
    if(id>=201001&&id<=201012)return 0;
    if(id>=202001&&id<=202006)return 1;
    if(id>=204001&&id<=204013&&id!=204010)return 2;
    if(id==204010||id==204014||(id>=205001&&id<=205003))return 3;
    if(trainingOpticPickupSupported(id))return 4;
    if(id==203017)return 5;
    if(id==205004)return 1;
    return -1;
}
inline const char* attachmentSocketName(int socket){
    static const char* names[]={"GunPoint","Grip","Magazine","Gunstock","OpticalSight","SideRail"};
    return socket>=0&&socket<6?names[socket]:nullptr;
}
inline bool attachmentCompatible(int attachmentId,int weaponId){
    // Original WeaponAttachments.csv uses its row key; QBZ's KeyID aliases SCAR-L.
    struct Row {int weapon;std::initializer_list<int> attachments;};
    static const Row rows[]={
        {101001,{204011,204012,204013,201009,201010,201011,203001,203002,203003,203004,203014,203015,203017}},
        {101002,{204011,204012,204013,205002,201009,201010,201011,203001,203002,203003,203004,203014,203015,203017}},
        {101003,{204011,204012,204013,201009,201010,201011,203001,203002,203003,203004,203014,203015,202001,202002,202004,202005,202006,203017}},
        {101004,{204011,204012,204013,205002,201009,201010,201011,203001,203002,203003,203004,203014,203015,202001,202002,202004,202005,202006,203017}},
        {101005,{204011,204012,204013,201011,203001,203002,203003,203004,203014,203015}},
        {101006,{204011,204012,204013,201009,201010,201011,203001,203002,203003,203004,203014,203015,202001,202002,202004,202005,202006,203017}},
        {101007,{204011,204012,204013,201009,201010,201011,203001,203002,203003,203004,203014,203015,202001,202002,202004,202005,202006,203017}},
        {101008,{204011,204012,204013,201009,201010,201011,203001,203002,203003,203004,203014,203015,202001,202002,202004,202005,202006,203017}},
        {101009,{204011,204012,204013,205002,201009,201010,201011,203001,203002,203003,203004,203014,203015,202001,202002,202004,202005,202006,203017}},
        {101010,{204011,204012,204013,201009,201010,201011,203001,203002,203003,203004,203014,203015,202001,202002,202004,202005,202006,203017}},
        {102001,{204004,204005,204006,205001,201002,201004,201006,203001,203002}},
        {102002,{204004,204005,204006,201002,201004,201006,203001,203002,203003,203004,203014,203015,202001,202002,202004,202005,202006,203017}},
        {102003,{204004,204005,204006,205002,201002,201004,201006,203001,203002,203003,203004,203014,203015,202002,202004,202005,203017}},
        {102004,{204004,204005,204006,201006,202002}},
        {103001,{204014,205003,201003,201005,201007,203001,203002,203003,203004,203005,203014,203015,203017}},
        {103002,{204007,204008,204009,205003,201003,201005,201007,203001,203002,203003,203004,203005,203014,203015,203017}},
        {103003,{204007,204008,204009,205003,201003,201005,201007,203001,203002,203003,203004,203005,203014,203015,203017}},
        {103004,{204007,204008,204009,204011,204012,204013,205003,201003,201005,201007,201009,201010,201011,203001,203002,203003,203004,203005,203014,203015,202001,202002,202004,202005,202006,203017}},
        {103005,{204007,204008,204009,204011,204012,204013,205003}},
        {103006,{204007,204008,204009,204011,204012,204013,201003,201005,201007,201009,201010,201011,203001,203002,203003,203004,203005,203014,203015,203017}},
        {103007,{204007,204008,204009,204011,204012,204013,205003,201003,201005,201007,201009,201010,201011,203001,203002,203003,203004,203005,203014,203015,203017}},
        {103008,{204014}},
        {103009,{204007,204008,204009,204011,204012,204013,205003,201003,201005,201007,201009,201010,201011,203001,203002,203003,203004,203005,203014,203015,203017}},
        {103010,{204007,204008,204009,204011,204012,204013,201003,201005,201007,201009,201010,201011,203001,203002,203003,203004,203005,203014,203015,203017}},
        {104001,{204010,204014,201001}},
        {104002,{204010,204014,201001,201012}},
        {104003,{204011,204012,204013,201009,201010,201011,203001,203002,203003,203004,203014,203015,203017}},
        {105001,{203001,203002,203003,203004,203014,203015,203017}},
        {105002,{203001,203002,203003,203004,203014,203015}},
        {106001,{204001,204002,204003,204004,204005,204006,201008,201006,203001,203002}},
        {106002,{204001,204002,204003,204004,204005,204006,201008,201006,203001,203002}},
        {106003,{201008,201006}},
        {106004,{204001,204002,204003,204004,204005,204006,201008,201006,203001,203002}},
        {106005,{203001,203002}},
        {106009,{204004,205001,201006,203001,203002,202002,202004,202005}},
        {107001,{203001,203002,203003,203004,203014,203015,205004}}
    };
    for(const auto& row:rows)if(row.weapon==weaponId){for(int id:row.attachments)if(id==attachmentId)return true;return false;}
    return false;
}
template<class Weapons>
std::uint32_t automaticAttachmentTarget(const Weapons& weapons,int itemId,std::uint32_t heldActor){
    const int socket=attachmentSocket(itemId);
    const bool bulletLoops=itemId==204010||itemId==204014;
    if(socket<0||bulletLoops||itemId==205004)return 0;

    std::uint32_t firstAvailable=0;
    for(const auto& entry:weapons){
        const auto& weapon=entry.second;
        if(!weapon.actor||weapon.attachments.count(socket)||!attachmentCompatible(itemId,weapon.itemId))continue;
        if(weapon.actor==heldActor)return heldActor;
        if(!firstAvailable)firstAvailable=weapon.actor;
    }
    return firstAvailable;
}

inline bool magazineQuickDraw(int id){return magazineReloadPlayRate(id)>0.0f;}
inline int magazineCapacityBonus(int attachmentId,int weaponId){
    const bool extended=attachmentId==204001||attachmentId==204003||attachmentId==204004||attachmentId==204006||attachmentId==204007||attachmentId==204009||attachmentId==204011||attachmentId==204013;
    if(!extended||!attachmentCompatible(attachmentId,weaponId))return 0;
    const int configured=weaponExtendedMagazineBonus(weaponId);
    if(configured>=0)return configured;
    // Unresolved fallback inherited from v0.0.2; not yet verified against
    // the original weapon entity defaults.
    const bool isAR=(weaponId>=101001&&weaponId<=101010)||(weaponId>=105001&&weaponId<=105002);
    const bool isDMR=(weaponId>=103004&&weaponId<=103010);
    const bool isSR=(weaponId>=103001&&weaponId<=103003);
    const bool isSMG=(weaponId>=102001&&weaponId<=102004);
    const bool isPistol=(weaponId>=106001&&weaponId<=106009);
    const bool isSG=(weaponId==104003); // S12K only takes large mags
    // Large mag (AR,DMR,S12K): 204011=ExtMag, 204013=ExtQD
    if((attachmentId==204011||attachmentId==204013)&&(isAR||isSG))return 10;
    if((attachmentId==204011||attachmentId==204013)&&(isDMR||isSR))return 5;
    // Mid mag (SMG,pistol): 204004=ExtMag, 204006=ExtQD
    if((attachmentId==204004||attachmentId==204006)&&(isSMG||isPistol))return 5;
    // Sniper mag (DMR,SR): 204007=ExtMag, 204009=ExtQD
    if((attachmentId==204007||attachmentId==204009)&&(isDMR||isSR))return 5;
    // Small mag (pistol): 204001=ExtMag, 204003=ExtQD
    if((attachmentId==204001||attachmentId==204003)&&isPistol)return 3;
    return 0;
}
inline bool trainingGroundOpticCompatible(int attachmentId,int weaponId,std::string_view slot){
    return (slot=="MainSlot1"||slot=="MainSlot2"||slot=="SubSlot")&&
           trainingOpticPickupSupported(attachmentId)&&attachmentCompatible(attachmentId,weaponId);
}
}
