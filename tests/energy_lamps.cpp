#include "../src/energy_lamps.hpp"
#include <cassert>
#include <limits>
int main(){
    using namespace wavecue::lamps;
    assert(level({})==0);
    assert(level(std::numeric_limits<double>::quiet_NaN())==0);
    assert(level(std::numeric_limits<double>::infinity())==0);
    assert(level(0.)==1 && level(10.14469)==1);
    assert(level(10.144690088308888)==2 && level(11.07464)==2);
    assert(level(11.074640113862625)==3 && level(12.)==3);
}
