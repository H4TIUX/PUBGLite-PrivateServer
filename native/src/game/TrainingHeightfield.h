#pragma once

// Exported landscape collision. Buildings, props and complex meshes
// are separate geometry; this fixture must not be treated as a complete map.
#include "TrainingSphereSweep.h"
#include <cctype>
#include <optional>
#include <string>

namespace ogbg::game::training::collision {
struct HeightSample {std::int16_t height=0;unsigned char material0=0,material1=0;};
struct HeightPatch {
 int sectionX=0,sectionY=0;Vec3 origin{},scale{};unsigned rows=0,columns=0;std::vector<HeightSample> samples;
 float minZ=-(std::numeric_limits<float>::infinity)(),maxZ=(std::numeric_limits<float>::infinity)();
 float worldHeight(std::int16_t sample)const{return origin.z+float(sample)*scale.z/128.f;}
 Vec3 vertex(unsigned row,unsigned col)const{
  const auto& s=samples[std::size_t(row)*columns+col];
  return {origin.x+float(rows-1-row)*scale.x,origin.y+float(col)*scale.y,worldHeight(s.height)};
 }
};
class Heightfield {
public:
 std::vector<HeightPatch> patches;
 bool load(std::istream& input,const std::array<unsigned char,32>& expectedClient){
  Heightfield result;char magic[8]{},hex[64]{};std::uint32_t count=0;
  if(!readBytes(input,magic,8)||std::memcmp(magic,"LTHGT1\0\0",8)||!readU32(input,count)||count==0||count>4096||!readBytes(input,hex,64))return false;
  auto nibble=[](char c)->int{if(c>='0'&&c<='9')return c-'0';if(c>='a'&&c<='f')return c-'a'+10;if(c>='A'&&c<='F')return c-'A'+10;return -1;};
  for(std::size_t i=0;i<expectedClient.size();++i){int hi=nibble(hex[i*2]),lo=nibble(hex[i*2+1]);if(hi<0||lo<0||static_cast<unsigned char>((hi<<4)|lo)!=expectedClient[i])return false;}
  std::uint64_t totalSamples=0;
  for(unsigned p=0;p<count;++p){HeightPatch patch;std::uint32_t x=0,y=0,rows=0,cols=0;float t[12]{};
   if(!readU32(input,x)||!readU32(input,y))return false;
   patch.sectionX=static_cast<std::int32_t>(x);patch.sectionY=static_cast<std::int32_t>(y);
   for(float& v:t)if(!readFloat(input,v))return false;
   if(!readU32(input,rows)||!readU32(input,cols)||rows<2||rows>1025||cols<2||cols>1025||std::abs(t[0])>1e-5f||std::abs(t[1])>1e-5f||std::abs(t[2])>1e-5f||std::abs(std::abs(t[3])-1)>1e-5f||t[8]<=0||t[9]<=0||t[10]<=0)return false;
   totalSamples+=std::uint64_t(rows)*cols;if(totalSamples>16u*1024u*1024u)return false;
   patch.rows=rows;patch.columns=cols;patch.origin={t[4],t[5],t[6]};patch.scale={t[8],t[9],t[10]};patch.samples.reserve(std::size_t(rows)*cols);
   auto low=(std::numeric_limits<std::int16_t>::max)();
   auto high=(std::numeric_limits<std::int16_t>::min)();
   for(unsigned k=0;k<rows*cols;++k){unsigned char sample[4]{};if(!readBytes(input,sample,4))return false;std::uint16_t bits=std::uint16_t(sample[0])|(std::uint16_t(sample[1])<<8);std::int16_t height=0;std::memcpy(&height,&bits,2);if((sample[2]&127)==127||(sample[3]&127)==127)return false;patch.samples.push_back({height,sample[2],sample[3]});low=(std::min)(low,height);high=(std::max)(high,height);}
   patch.minZ=patch.worldHeight(low);
   patch.maxZ=patch.worldHeight(high);
   for(const auto& other:result.patches)if(other.sectionX==patch.sectionX&&other.sectionY==patch.sectionY)return false;
   result.patches.push_back(std::move(patch));
  }
  if(input.peek()!=std::char_traits<char>::eof())return false;
  *this=std::move(result);return true;
 }
 std::optional<double> heightAt(double x,double y)const{
  if(!std::isfinite(x)||!std::isfinite(y))return {};
  for(const auto& p:patches){double r=(p.rows-1)-(x-p.origin.x)/p.scale.x,c=(y-p.origin.y)/p.scale.y;
   if(r<0||c<0||r>p.rows-1||c>p.columns-1)continue;
   unsigned i=static_cast<unsigned>((std::min)(std::floor(r),double(p.rows-2))),j=static_cast<unsigned>((std::min)(std::floor(c),double(p.columns-2)));
   double u=r-i,v=c-j;auto h=[&](unsigned row,unsigned col){return double(p.samples[std::size_t(row)*p.columns+col].height);};
   double a=h(i,j),b=h(i+1,j),d=h(i+1,j+1),e=h(i,j+1),value=0;
   if(p.samples[std::size_t(i)*p.columns+j].material0&0x80)value=u>=v?a*(1-u)+b*(u-v)+d*v:a*(1-v)+e*(v-u)+d*u;
   else value=u+v<=1?a*(1-u-v)+b*u+e*v:d*(u+v-1)+b*(1-v)+e*(1-u);
   return p.origin.z+value*p.scale.z/128.0;
  }
  return {};
 }
 SphereTriangleHit sweep(Vec3 start,Vec3 end,float radius,bool anyHit=false)const{
  SphereTriangleHit best;if(radius<0||!std::isfinite(radius)||!detail::finite(detail::v(start))||!detail::finite(detail::v(end)))return best;
  const double padding=double(radius)+.05;
  const double minZ=(std::min)(start.z,end.z)-padding,maxZ=(std::max)(start.z,end.z)+padding;
  for(const auto& p:patches){double x0=(std::min)(start.x,end.x)-radius,x1=(std::max)(start.x,end.x)+radius,y0=(std::min)(start.y,end.y)-radius,y1=(std::max)(start.y,end.y)+radius;
   if(minZ>p.maxZ||maxZ<p.minZ)continue;
   double r0=(p.rows-1)-(x1-p.origin.x)/p.scale.x,r1=(p.rows-1)-(x0-p.origin.x)/p.scale.x,c0=(y0-p.origin.y)/p.scale.y,c1=(y1-p.origin.y)/p.scale.y;
   if(r1<0||c1<0||r0>p.rows-1||c0>p.columns-1)continue;
   int firstR=(std::max)(0,int(std::floor((std::max)(-1.,r0)))-1),lastR=(std::min)(int(p.rows)-2,int(std::floor((std::min)(double(p.rows),r1)))+1);
   int firstC=(std::max)(0,int(std::floor((std::max)(-1.,c0)))-1),lastC=(std::min)(int(p.columns)-2,int(std::floor((std::min)(double(p.columns),c1)))+1);
   for(int i=firstR;i<=lastR;++i)for(int j=firstC;j<=lastC;++j){auto a=p.vertex(i,j),b=p.vertex(i+1,j),c=p.vertex(i,j+1),d=p.vertex(i+1,j+1);
    if(minZ>(std::max)({a.z,b.z,c.z,d.z})||maxZ<(std::min)({a.z,b.z,c.z,d.z}))continue;
    bool diagonal=(p.samples[std::size_t(i)*p.columns+j].material0&0x80)!=0;
    Triangle triangles[2]= {diagonal?Triangle{a,b,d}:Triangle{a,b,c},diagonal?Triangle{a,c,d}:Triangle{d,b,c}};
    for(const auto& triangle:triangles){
     const auto hit=sweepSphereTriangle(start,end,radius,triangle);
     if(hit.hit&&anyHit)return hit;
     if(hit.hit&&(!best.hit||hit.fraction<best.fraction))best=hit;
    }
   }
  }
  return best;
 }
};
}
