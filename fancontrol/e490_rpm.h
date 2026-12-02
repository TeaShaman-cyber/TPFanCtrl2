#pragma once
#include <cstring>
namespace e490_rpm {
static constexpr int targets[]{2800,3000,3300,3700,4200,4700};
static constexpr const char* labels[]{"2800 RPM","3000 RPM","3300 RPM","3700 RPM","4200 RPM","4700 RPM"};
inline int target(const char* s) {
    for(unsigned i=0;i<sizeof(targets)/sizeof(targets[0]);++i)
        if(std::strcmp(s,labels[i])==0)return targets[i];
    return 0;
}
enum class Decision {Wait,Stop,Blocked,Resume,Bios};
inline Decision decision(bool running,bool stop,bool pending,bool changed) {
    if(running)return stop?Decision::Stop:Decision::Wait;
    if(pending)return Decision::Blocked;
    return changed?Decision::Resume:Decision::Bios;
}
}
