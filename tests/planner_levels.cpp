#include "../src/planner_levels.hpp"
#include <cassert>
#include <limits>
#include <iostream>
using planner_levels::Reference;
int main(){
    std::vector<double> scores;
    for(int i=0;i<100;++i)scores.push_back(i);
    const Reference hundred(scores);
    for(int i=0;i<100;++i)
        assert(hundred.rate(i).level==(i<33?1:i<67?2:3));
    // Tie two adjacent scores at each cutoff. Each pair stays together.
    scores[33]=scores[32];
    scores[67]=scores[66];
    const Reference tied(scores);
    assert(tied.rate(31).level==1 && tied.rate(32).level==2);
    assert(tied.rate(66).level==2 && tied.rate(68).level==3);
    Reference ten({1,2,3,4,5,6,7,8,9,10});
    for(int i=1;i<=10;++i)assert(ten.rate(i).level==(i<=3?1:i<=7?2:3));
    assert(Reference({1,2,2,2,2,2,3}).rate(2).level==2);
    std::vector<double> calm{8.8,8.9,9.,9.1,9.2,9.3,9.4,9.5,9.6};
    Reference baseline(calm);
    for(int i=0;i<9;i++)assert(baseline.rate(calm[i]).level==1+i/3);
    for(int count:{1,2,3}){
        auto input=calm;
        for(int i=0;i<count;++i)input.push_back(12.+i*.1);
        std::reverse(input.begin(),input.end());
        Reference mixed(input);
        for(double s:calm)assert(mixed.rate(s).level==baseline.rate(s).level && !mixed.rate(s).warning);
        for(int i=0;i<count;++i)assert(mixed.rate(input[i]).warning && mixed.rate(input[i]).level==3);
    }
    Reference both({6,9,9,9,9,9,9,12});
    assert(both.rate(6).warning && both.rate(6).level==1);
    assert(both.rate(12).warning && both.rate(12).level==3);
    assert(!both.rate(9).warning && both.rate(9).level==2);
    assert(!Reference({9,9,9,9,9,9,10,10}).rate(10).warning);
    assert(!Reference({8,9,10,11,12,13,14,15}).rate(15).warning);
    assert(!Reference({9,9,9,9,9,9,13}).rate(13).warning);
    assert(Reference({}).rate(9).level==0);
    assert(both.rate(std::numeric_limits<double>::quiet_NaN()).level==0);
    std::cout<<"Planner level checks passed\n";
}
