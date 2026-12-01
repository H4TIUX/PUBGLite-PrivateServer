#pragma once
#include <algorithm>
#include <cmath>
namespace ogbg::game::training {
// Experimental policy: never allow integer pickup counts to exceed capacity.
// Values must be supplied by the inventory, not trusted from client messages.
inline int fittingCount(float capacity,float carried,float unitWeight,int requested){
    if(!std::isfinite(capacity)||!std::isfinite(carried)||!std::isfinite(unitWeight)||capacity<0||carried<0||unitWeight<0||requested<=0)return 0;
    if(unitWeight==0)return requested;
    const double free=(std::max)(0.0,static_cast<double>(capacity)-carried);
    // Weights are floats from the game table; tolerate representation error
    // without permitting an additional item at normal game weight scales.
    const double fits=std::floor((free+1e-4)/unitWeight);
    return fits>=requested?requested:static_cast<int>(fits);
}
}
