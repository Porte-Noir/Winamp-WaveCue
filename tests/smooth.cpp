#include "../src/planner_search.hpp"
#include <cassert>
using namespace wavecue::planner;
int main(){
    for(int x:{1,3}){
        int y=4-x;
        std::vector<Song> s={{{1,L'A'},120,0,0,x,x},{{1,L'A'},120,0,0,y,y},{{1,L'A'},120,0,0,2,2}};
        auto p=protected_breaks(s);
        assert(refine_order(s,{0,1,1},p,false,100,true).order==identity(3));
        assert(score_order(s,identity(3),p,false,true).jumps==0);
        s[1].target=2;
        assert(score_order(s,identity(3),p,false,true).jumps==1);
        s[1].target=0;s[2].target=0;
        assert(refine_order(s,{0,1,1},p,false,100,true).order==std::vector<int>({0,2,1}));
        assert(refine_order(s,{0,1,1},p,false,100,false).order==identity(3));
        assert(refine_order(s,{0,0,1},p,false,100,true).score.jumps==1);
        s[1].level=0;s[2].level=y;
        assert(score_order(s,identity(3),p,false,true).jumps==1);
        s[1].type=1;
        assert(score_order(s,identity(3),p,false,true).jumps==1);
        s[1].type=2;
        assert(score_order(s,identity(3),p,false,true).jumps==0);
    }
}
