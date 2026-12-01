#pragma once
#include <string>
#include <vector>
#include <cstdint>
namespace ogbg::game::impact {
template<class Registry> inline auto materialHierarchy(const Registry& registry,
    std::uint32_t guid,std::vector<std::string>& path,int)
    -> decltype(registry.hierarchy(guid,path)) { return registry.hierarchy(guid,path); }
template<class Registry> inline bool materialHierarchy(const Registry&,
    std::uint32_t,std::vector<std::string>&,long) { return false; }
// Exact package names indexed from the unmodified Lite 1.4.2.681 client.
inline bool nativeMaterial(const std::string& package,const std::string& leaf){
 static const char* const packages[]={
  "/Game/Arts/PhysicalMaterial/PhysicalMaterial_Asphalt",
  "/Game/Arts/PhysicalMaterial/PhysicalMaterial_Cloth",
  "/Game/Arts/PhysicalMaterial/PhysicalMaterial_Concrete",
  "/Game/Arts/PhysicalMaterial/PhysicalMaterial_Dirt",
  "/Game/Arts/PhysicalMaterial/PhysicalMaterial_Flesh",
  "/Game/Arts/PhysicalMaterial/PhysicalMaterial_Glass",
  "/Game/Arts/PhysicalMaterial/PhysicalMaterial_Grass",
  "/Game/Arts/PhysicalMaterial/PhysicalMaterial_Ice",
  "/Game/Arts/PhysicalMaterial/PhysicalMaterial_Leaf",
  "/Game/Arts/PhysicalMaterial/PhysicalMaterial_Metal",
  "/Game/Arts/PhysicalMaterial/PhysicalMaterial_Sand",
  "/Game/Arts/PhysicalMaterial/PhysicalMaterial_Snow",
  "/Game/Arts/PhysicalMaterial/PhysicalMaterial_Steel",
  "/Game/Arts/PhysicalMaterial/PhysicalMaterial_Steel_NoDecal",
  "/Game/Arts/PhysicalMaterial/PhysicalMaterial_Stone",
  "/Game/Arts/PhysicalMaterial/PhysicalMaterial_Water",
  "/Game/Arts/PhysicalMaterial/PhysicalMaterial_Wood",
  "/Game/LitePC/PhysicalMaterials/M_BodyDamage",
  "/Game/LitePC/PhysicalMaterials/M_Concrete",
  "/Game/LitePC/PhysicalMaterials/PhysMat_Asphalt",
  "/Game/LitePC/PhysicalMaterials/PhysMat_Cactus",
  "/Game/LitePC/PhysicalMaterials/PhysMat_Concrete",
  "/Game/LitePC/PhysicalMaterials/PhysMat_Crops",
  "/Game/LitePC/PhysicalMaterials/PhysMat_Default",
  "/Game/LitePC/PhysicalMaterials/PhysMat_Dirt",
  "/Game/LitePC/PhysicalMaterials/PhysMat_DirtRoad",
  "/Game/LitePC/PhysicalMaterials/PhysMat_Fabric",
  "/Game/LitePC/PhysicalMaterials/PhysMat_Flesh",
  "/Game/LitePC/PhysicalMaterials/PhysMat_Glass",
  "/Game/LitePC/PhysicalMaterials/PhysMat_Grass",
  "/Game/LitePC/PhysicalMaterials/PhysMat_Grenade",
  "/Game/LitePC/PhysicalMaterials/PhysMat_Ice",
  "/Game/LitePC/PhysicalMaterials/PhysMat_Metal",
  "/Game/LitePC/PhysicalMaterials/PhysMat_Mud",
  "/Game/LitePC/PhysicalMaterials/PhysMat_Paper",
  "/Game/LitePC/PhysicalMaterials/PhysMat_RagdollActor",
  "/Game/LitePC/PhysicalMaterials/PhysMat_Rock",
  "/Game/LitePC/PhysicalMaterials/PhysMat_Rubber",
  "/Game/LitePC/PhysicalMaterials/PhysMat_Sand",
  "/Game/LitePC/PhysicalMaterials/PhysMat_Snow",
  "/Game/LitePC/PhysicalMaterials/PhysMat_Vehicle",
  "/Game/LitePC/PhysicalMaterials/PhysMat_VehicleRagdoll",
  "/Game/LitePC/PhysicalMaterials/PhysMat_Void",
  "/Game/LitePC/PhysicalMaterials/PhysMat_Water",
  "/Game/LitePC/PhysicalMaterials/PhysMat_Wood",
 };
 for(const char* p:packages)if(package==p)return leaf==package.substr(package.rfind('/')+1);
 return false;
}
}
