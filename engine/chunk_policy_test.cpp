#include "chunk_policy.h"
#include <iostream>
#include <stdexcept>
static void require(bool val,const char* what){if(!val)throw std::runtime_error(what);}
int main(){
    using namespace vox;
    auto soft=chunkPolicy(0,false,false,true,false);
    require(soft.limit==640000&&soft.preferPauses,"default optional long audio");
    auto off=chunkPolicy(0,false,false,false,false);
    require(off.limit==960000&&!off.preferPauses,"disabled bounded whole clips");
    auto hard=chunkPolicy(12345,false,false,false,false);
    require(hard.limit==197520&&!hard.preferPauses,"disabled hard context cap");
    auto native=chunkPolicy(0,true,false,true,false);
    require(native.limit==960000&&!native.preferPauses,"native long form wins");
    auto stream=chunkPolicy(0,false,true,true,false);
    require(stream.limit==960000&&!stream.preferPauses,"native streaming wins");
    auto ears=chunkPolicy(30000,false,false,false,true);
    require(ears.limit%256==0&&ears.limit+29*256<=480000,"Earshot bound");
    // Numerical fixture only: flat detector inputs exercise the deterministic
    // energy planner; no speech/audio asset synthesized or played.
    std::vector<float> same(soft.limit,0.f);
    require(pauseCut(same,soft,false)>=29*16000&&pauseCut(same,soft,false)<=31*16000,"neutral-energy boundary");
    require(pauseCut(same,off,false)==same.size(),"no optional cut");
    require(pauseCut(same,soft,true)%256==0,"earshot frame cut");
    std::cout<<"long-form policy boundaries passed\n";
}
