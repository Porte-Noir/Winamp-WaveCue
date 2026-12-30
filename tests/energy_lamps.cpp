#include "../src/energy_lamps.hpp"
#include <cassert>
#include <limits>
int main(){
    using namespace wavecue::lamps;
    assert(level({})==0 && level(std::numeric_limits<double>::quiet_NaN())==0);
    assert(level(std::numeric_limits<double>::infinity())==0);
    assert(level(9.72699)==1 && level(9.727)==2 && level(10.04399)==2);
    assert(!candidate(9.39999) && candidate(9.4) && candidate(9.72699) && !candidate(9.727));
    assert(level(9.39999,true)==1 && level(9.4,true)==2);
    assert(level(9.527)==1 && level(9.527,true)==2 && level(9.727,true)==2);
    assert(level(10.044)==3 && level(11.06999,true)==3);
    assert(level(11.070)==4 && level(11.5)==4 && level(11.74999)==4 && level(11.75)==5);
    assert(level(11.50696014)==4 && level(11.50696014,true)==5);
    assert(candidate(11.5) && candidate(11.74999) && !candidate(11.75));
    assert(level(11.070,true)==5 && !candidate(11.75));
    assert(lens(1,0)==1 && lens(1,1)==0 && lens(1,2)==1);
    assert(lens(5,0)==3 && lens(5,1)==4 && lens(5,2)==3);
    for(int i=0;i<3;++i){
        assert(lens(0,i)==0);
        assert(lens(2,i)==1 && lens(3,i)==2 && lens(4,i)==3);
    }
}
