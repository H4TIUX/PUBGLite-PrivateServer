#pragma once

// Experimental projectile integration; no networking, damage, actor lifetime
// or complete level collision. Callers must provide measured parameters.
#include "TrainingSphereSweep.h"

namespace ogbg::game::training::collision {
struct ProjectileMotionConfig {
 Vec3 gravity{};float radius=0,restitution=0,friction=0,stopSpeed=0,maxStep=0,separation=0;unsigned maxContacts=0;
 bool stopOnImpact=false;
};
struct ProjectileMotionState {Vec3 position{},velocity{};bool stopped=false;};

inline bool stopProjectileAtImpact(ProjectileMotionState& state,Vec3 end,const SphereTriangleHit& hit) {
 using namespace detail;
 const auto start=v(state.position),target=v(end);
 if(!hit.hit||!finite(start)||!finite(target)||!std::isfinite(hit.fraction)||hit.fraction<0||hit.fraction>1)
  return false;
 const auto contact=add(start,mul(sub(target,start),hit.fraction));
 state={{float(contact.x),float(contact.y),float(contact.z)},{},true};
 return true;
}

template<class CollisionQuery>
bool advanceProjectile(ProjectileMotionState& state,const ProjectileMotionConfig& cfg,float seconds,CollisionQuery&& collision){
 using namespace detail;
 if(!finite(v(state.position))||!finite(v(state.velocity))||!finite(v(cfg.gravity))||!std::isfinite(seconds)||seconds<0||
    !std::isfinite(cfg.radius)||cfg.radius<0||!std::isfinite(cfg.restitution)||cfg.restitution<0||cfg.restitution>1||
    !std::isfinite(cfg.friction)||cfg.friction<0||cfg.friction>1||!std::isfinite(cfg.stopSpeed)||cfg.stopSpeed<0||
    !std::isfinite(cfg.maxStep)||cfg.maxStep<=0||!std::isfinite(cfg.separation)||cfg.separation<0||cfg.maxContacts==0)return false;
 if(state.stopped||seconds==0)return true;
 // Work on a copy: an unresolved penetration must not leave a partial state.
 auto next=state;double remaining=seconds;unsigned contacts=0,steps=0;
 while(remaining>1e-8){if(++steps>100000)return false;double step=(std::min)(remaining,double(cfg.maxStep));
  auto p=v(next.position),velocity=v(next.velocity),gravity=v(cfg.gravity);
  auto target=add(p,add(mul(velocity,step),mul(gravity,0.5*step*step)));
  Vec3 end{float(target.x),float(target.y),float(target.z)};auto hit=collision(next.position,end,cfg.radius);
  if(!hit.hit){next.position=end;velocity=add(velocity,mul(gravity,step));next.velocity={float(velocity.x),float(velocity.y),float(velocity.z)};remaining-=step;continue;}
  if(cfg.stopOnImpact){
   if(!stopProjectileAtImpact(next,end,hit))return false;
   state=next;return true;
  }
  if(!std::isfinite(hit.fraction)||hit.fraction<0||hit.fraction>1||!finite(v(hit.normal))||++contacts>cfg.maxContacts)return false;
  auto normal=v(hit.normal);double norm=std::sqrt(dot(normal,normal));if(norm<0.99||norm>1.01)return false;normal=mul(normal,1/norm);
  if(hit.startsOverlapping){
   // Resolve only overlaps with a measured penetration depth. Unknown or
   // deeply embedded geometry must not silently become a valid trajectory.
   if(!std::isfinite(hit.penetrationDepth)||hit.penetrationDepth<=0||hit.penetrationDepth>2*cfg.radius+0.01f)return false;
   auto pos=add(p,mul(normal,double(hit.penetrationDepth)+cfg.separation));double toward=dot(velocity,normal);
   if(toward<0){auto tangent=sub(velocity,mul(normal,toward));velocity=add(mul(tangent,1-cfg.friction),mul(normal,-toward*cfg.restitution));}
   next.position={float(pos.x),float(pos.y),float(pos.z)};next.velocity={float(velocity.x),float(velocity.y),float(velocity.z)};
   if(std::sqrt(dot(velocity,velocity))<cfg.stopSpeed){next.velocity={};next.stopped=true;state=next;return true;}
   continue;
  }
  const double elapsed=step*hit.fraction;auto pos=add(p,mul(sub(target,p),hit.fraction));velocity=add(velocity,mul(gravity,elapsed));double toward=dot(velocity,normal);if(toward>=0)return false;
  auto tangent=sub(velocity,mul(normal,toward));velocity=add(mul(tangent,1-cfg.friction),mul(normal,-toward*cfg.restitution));
  if(std::sqrt(dot(velocity,velocity))<cfg.stopSpeed){next.position={float(pos.x),float(pos.y),float(pos.z)};next.velocity={};next.stopped=true;state=next;return true;}
  pos=add(pos,mul(normal,cfg.separation));next.position={float(pos.x),float(pos.y),float(pos.z)};next.velocity={float(velocity.x),float(velocity.y),float(velocity.z)};
  remaining-=elapsed;if(elapsed<1e-8&&cfg.separation==0)return false;
 }
 state=next;return true;
}
}
