#pragma once
#include <map>
#include "game/InventoryWire.h"
namespace ogbg::game::weapon {
struct State {std::uint32_t actor=0,archetype=0,pawn=4,mesh=0;inventory::ItemId id;std::string playerName,slot="MainSlot1";int magazineCapacity=30,fireModes=5,fireMode=1,operation=1;bool shootWeapon=true,autoUse=true,heldAttachment=true;};
inline void content(net::BitWriter&w,const net::BitWriter&body,bool replication){w.writeBit(replication);w.writeBit(1);w.writeIntPacked(static_cast<std::uint32_t>(body.numBits()));w.serializeBits(body.data(),body.numBits());}
inline void attachmentSocket(net::BitWriter& w,const std::string& socket){
 // The held socket uses the original numbered hand attachment. Back/holster
 // names are unnumbered: adding the hand suffix leaves the old gun attached
 // to its previous socket instead of stowing it.
 w.writeBit(0);w.writeString(socket);w.writeUInt32(socket=="WeaponSocket"?2u:0u);
}
inline const char* backAttachmentSocket(const std::string& slot) {
 if(slot=="MainSlot1")return "MainWeaponBackSocketR";
 if(slot=="SubSlot")return "SubWeaponBackSocket";
 if(slot=="MeleeSlot")return "MeleeWeapon";
 return "MainWeaponBackSocketL";
}
inline void initial(net::BitWriter&w,const State&s){
 w.writeIntPacked(s.actor);w.writeIntPacked(s.archetype);
 for(int i=0;i<4;++i)w.writeBit(0); // location, rotation, scale and velocity use CDO defaults
 net::BitWriter body(128);body.writeBit(0);
 body.writeIntPacked(11);body.writeIntPacked(s.pawn); // Instigator
 body.writeIntPacked(12);body.writeIntPacked(s.pawn); // Owner
 body.writeIntPacked(0);content(w,body,true);
}
inline void attachment(net::BitWriter&w,std::uint32_t mesh,std::uint32_t pawn,const std::string& socket,std::uint16_t pitch=0){
 w.writeBit(0);w.writeIntPacked(1);w.writeIntPacked(mesh);w.writeIntPacked(2);w.writeIntPacked(pawn);
 w.writeIntPacked(3);attachmentSocket(w,socket);
 w.writeIntPacked(5);w.writeIntWrapped(6,30);for(int i=0;i<3;++i)w.writeIntWrapped(228,256);
 if(pitch){
   w.writeIntPacked(6); // AttachmentReplication.RotationOffset
   w.writeBit(1);w.writeIntWrapped(pitch,65536);
   w.writeBit(0);w.writeBit(0);
 }
 w.writeIntPacked(0);
}
inline void properties(net::BitWriter&w,const State&s){
 w.writeBit(0);
 w.writeIntPacked(1);w.writeIntPacked(s.mesh); // AttachmentReplication.AttachComponent
 w.writeIntPacked(2);w.writeIntPacked(s.pawn);
 w.writeIntPacked(3);attachmentSocket(w,s.heldAttachment?"WeaponSocket":backAttachmentSocket(s.slot));
 w.writeIntPacked(5);w.writeIntWrapped(6,30);for(int i=0;i<3;++i)w.writeIntWrapped(228,256); // NetQuantize100 scale=(1,1,1)
 w.writeIntPacked(16);w.writeBit(s.autoUse); // OwnerClientCreateWeaponData.bAutoUse
 w.writeIntPacked(17);w.writeBit(1); // bIsValid
 w.writeIntPacked(19);w.writeBit(s.shootWeapon); // bResetBulletNum
 if(s.id.avatar){w.writeIntPacked(20);w.writeInt32(s.id.avatar);}
 w.writeIntPacked(21);w.writeBit(s.id.validInstance);
 w.writeIntPacked(22);w.writeBit(s.id.validItem);
 w.writeIntPacked(23);inventory::u64(w,s.id.instance);
 w.writeIntPacked(24);w.writeInt32(s.id.type);
 w.writeIntPacked(25);w.writeInt32(s.id.specific);
 w.writeIntPacked(26);inventory::name(w,s.slot);
 w.writeIntPacked(27);w.writeInt32(s.operation);
 w.writeIntPacked(28);w.writeIntPacked(s.pawn);
 w.writeIntPacked(29);w.writeString(s.playerName);
 w.writeIntPacked(30);w.writeIntPacked(s.actor);
 w.writeIntPacked(31);w.writeIntPacked(s.pawn);
 w.writeIntPacked(32);w.writeIntPacked(s.pawn);
 if(s.id.avatar){w.writeIntPacked(33);w.writeInt32(s.id.avatar);}
 if(s.shootWeapon&&s.magazineCapacity>0){w.writeIntPacked(55);w.writeInt32(s.magazineCapacity);}
 if(s.shootWeapon&&s.fireModes>=0){w.writeIntPacked(56);w.writeUInt8(static_cast<unsigned char>(s.fireMode));w.writeIntPacked(63);w.writeInt32(s.fireModes);}
 w.writeIntPacked(0);
}
// Experimental throwable: only properties inherited from STExtraWeapon.
inline void throwableProperties(net::BitWriter&w,const State&s,const char* logicalSlot="GrenadeSlot",bool attached=false,bool autoUse=false){
 w.writeBit(0);w.writeIntPacked(1);w.writeIntPacked(attached?s.mesh:0);w.writeIntPacked(2);w.writeIntPacked(attached?s.pawn:0);
 w.writeIntPacked(3);attachmentSocket(w,attached?"WeaponSocket":"None");
 w.writeIntPacked(5);w.writeIntWrapped(6,30);for(int i=0;i<3;++i)w.writeIntWrapped(228,256);
 if(!attached){w.writeIntPacked(8);w.writeBit(1);} // The selected inventory actor is hidden until held.
 w.writeIntPacked(16);w.writeBit(autoUse);w.writeIntPacked(17);w.writeBit(1);w.writeIntPacked(19);w.writeBit(0);
 w.writeIntPacked(21);w.writeBit(s.id.validInstance);w.writeIntPacked(22);w.writeBit(s.id.validItem);
 w.writeIntPacked(23);inventory::u64(w,s.id.instance);w.writeIntPacked(24);w.writeInt32(s.id.type);w.writeIntPacked(25);w.writeInt32(s.id.specific);
 w.writeIntPacked(26);inventory::name(w,logicalSlot);w.writeIntPacked(27);w.writeInt32(1);w.writeIntPacked(28);w.writeIntPacked(s.pawn);
 w.writeIntPacked(29);w.writeString(s.playerName);w.writeIntPacked(30);w.writeIntPacked(s.actor);w.writeIntPacked(31);w.writeIntPacked(s.pawn);w.writeIntPacked(32);w.writeIntPacked(s.pawn);w.writeIntPacked(0);
}
inline void combatState(net::BitWriter&w,int capacity,int fireMode,bool compensator,bool flashHider,bool silencer,int fireModes=-1){
 w.writeBit(0);
 w.writeIntPacked(55);w.writeInt32(capacity); // CurMaxBulletNumInOneClip
 w.writeIntPacked(56);w.writeUInt8(static_cast<unsigned char>(fireMode)); // FireMode
 w.writeIntPacked(58);w.writeBit(compensator); // IsEquipCompensator
 w.writeIntPacked(59);w.writeBit(flashHider); // IsEquipFiringSuppressor
 w.writeIntPacked(60);w.writeBit(silencer); // IsEquipSilencer
 if(fireModes>=0){w.writeIntPacked(63);w.writeInt32(fireModes);} // AvailableFireModes bitmask
 w.writeIntPacked(0);
}
inline void freshState(net::BitWriter&w,unsigned state,int modulus=32){
 net::BitWriter rpc(32);rpc.writeIntWrapped(11,modulus);rpc.writeIntPacked(5);rpc.writeBit(1);rpc.writeIntWrapped(state,16);content(w,rpc,false);
}
inline void throwableFreshState(net::BitWriter&w,unsigned state){
 net::BitWriter rpc(32);rpc.writeIntWrapped(11,20);rpc.writeIntPacked(5);rpc.writeBit(1);rpc.writeIntWrapped(state,16);content(w,rpc,false);
}
inline void rpc(net::BitWriter&w,int field,const net::BitWriter&args){
 net::BitWriter body(256);body.writeIntWrapped(field,38);body.writeIntPacked(static_cast<std::uint32_t>(args.numBits()));body.serializeBits(args.data(),args.numBits());content(w,body,false);
}
inline void ammunition(net::BitWriter&w,int clip,std::uint32_t clipId){
 net::BitWriter count(64);count.writeBit(1);count.writeInt32(clip);rpc(w,32,count);
 net::BitWriter notify(128);notify.writeBit(1);notify.writeInt32(clip);notify.writeBit(1);notify.writeUInt32(clipId);rpc(w,21,notify);
 net::BitWriter props(128);props.writeBit(0);props.writeIntPacked(54);props.writeInt32(clip);props.writeIntPacked(0);content(w,props,true);
}
using AttachmentItems=std::map<int,inventory::ItemId>;
inline AttachmentItems factoryAttachments(int weaponId,std::uint64_t weaponInstance) {
    AttachmentItems items;
    // VSS's ShootWeaponEntity.DefaultScopeID in Lite 1.4.2.681.
    // The client's skeletal scope is a separate asset on the optical socket.
    if(weaponId==103005){
        inventory::ItemId scope;
        scope.type=2;
        scope.specific=203011;
        scope.instance=(std::uint64_t{1}<<63)|weaponInstance;
        items.emplace(4,scope);
    }
    return items;
}

// The same item array and mesh-sync delta serve owning and observing clients.
inline void attachments(net::BitWriter&w,const AttachmentItems& current,int socket,const inventory::ItemId& changed,bool removed){
 net::BitWriter array(4096);array.writeBit(0);array.writeIntPacked(52);inventory::u16(array,static_cast<std::uint16_t>(current.size()));unsigned index=0;
 for(const auto& entry:current){for(unsigned field=0;field<6;++field){array.writeIntPacked(index*6+field+1);inventory::idField(array,entry.second,field);}++index;}
 array.writeIntPacked(0);array.writeIntPacked(0);content(w,array,true);
 net::BitWriter model(1024);model.writeBit(0);model.writeIntPacked(62);inventory::u16(model,10);
 for(unsigned field=0;field<8;++field){model.writeIntPacked(socket*8+field+1);if(field<6)inventory::idField(model,changed,field);else if(field==6)model.writeInt32(0);else model.writeIntWrapped(removed?1:0,4);}
 model.writeIntPacked(0);model.writeIntPacked(0);content(w,model,true);
}
inline void initialAttachments(net::BitWriter& w,int weaponId,std::uint64_t weaponInstance) {
    const auto items=factoryAttachments(weaponId,weaponInstance);
    for(const auto& item:items)attachments(w,items,item.first,item.second,false);
}
}
