#pragma once
#include <algorithm>
#include <cmath>
#include <vector>

namespace planner_levels {
struct Rating { int level; bool warning; };

class Reference {
    std::vector<double> ordinary;
    bool trimmed=false;
    static double median(const std::vector<double>& sorted) {
        const auto n=sorted.size();
        return sorted[(n-1)/2]*.5+sorted[n/2]*.5;
    }
public:
    explicit Reference(const std::vector<double>& scores) {
        for(double score:scores)if(std::isfinite(score))ordinary.push_back(score);
        std::sort(ordinary.begin(),ordinary.end());
        if(ordinary.size()<8)return;
        const double center=median(ordinary);
        std::vector<double> deviations;
        for(double s:ordinary)deviations.push_back(std::abs(s-center));
        std::sort(deviations.begin(),deviations.end());
        // One pass only. The floor also handles tied or nearly identical sets.
        const double limit=std::max(1.4,3.5*1.4826*median(deviations));
        auto end=std::remove_if(ordinary.begin(),ordinary.end(),
            [=](double s){return std::abs(s-center)>limit;});
        trimmed=end!=ordinary.end();
        ordinary.erase(end,ordinary.end());
    }
    Rating rate(double s) const {
        if(ordinary.empty() || !std::isfinite(s))return {0,false};
        if(trimmed && s<ordinary.front())return {1,true};
        if(trimmed && s>ordinary.back())return {3,true};
        const auto r=std::equal_range(ordinary.begin(),ordinary.end(),s);
        const auto mid=(r.first-ordinary.begin())+(r.second-ordinary.begin());
        // Relative 33/34/33. mid is twice the rank midpoint.
        // Keep exact 33% and 67% boundaries in Medium, including tied scores.
        const auto scaled=50*static_cast<std::size_t>(mid);
        return {scaled<33*ordinary.size()?1:scaled>67*ordinary.size()?3:2,false};
    }
};
}

