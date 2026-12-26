#include "../src/energy_lamps.hpp"
#include <cassert>
int main(){
    using namespace wavecue::lamps;
    assert(level({})==0 && lamp(0,0)==-1);
    assert(level(8.)==1 && level(12.)==10);
    const char* expected[]={"000","001","011","111","002","022","222","003","033","333"};
    for(int n=1;n<=10;++n)for(int i=0;i<3;++i)assert(lamp(n,i)==expected[n-1][2-i]-'0');
}
