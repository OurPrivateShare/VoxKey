#include "earshot.h"
#include "hash.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <cmath>
#include <string>
#include <limits>
#define CHECK(c) do { if(!(c)){std::fprintf(stderr,"Earshot test failed at line %d: %s\n",__LINE__,#c);return 1;} }while(false)
template<class Fn> bool throws(Fn f){try{f();return false;}catch(const std::exception&){return true;}}
int main(int argc,char **argv){
    if(argc!=3)return 2;
    const auto hash=vox::earshot::sha256(reinterpret_cast<const std::uint8_t*>("abc"),3);
    CHECK(hash[0]==0xba&&hash[1]==0x78&&hash[31]==0xad);
    vox::earshot::Detector d(argv[1]);float zeros[256]{};
    // Numerical silence frames only; neither recorded nor played.
    float score=d.predict(zeros);CHECK(std::isfinite(score)&&score>=0&&score<=1);
    for(int i=0;i<64;++i)CHECK(d.predict(zeros)<0.5f);
    d.reset();CHECK(d.predict(zeros)==score);
    vox::earshot::Detector second(argv[1]);CHECK(second.predict(zeros)==score);
    zeros[5]=std::numeric_limits<float>::quiet_NaN();CHECK(throws([&]{d.predict(zeros);}));CHECK(throws([&]{d.predict(nullptr);}));
    CHECK(throws([]{vox::earshot::Detector x("relative.weights");}));
    const auto testPath=std::filesystem::u8path(argv[2])/"invalid-earshot-fixture.weights";
    if(std::filesystem::exists(testPath))return 3;
    {std::ofstream f(testPath,std::ios::binary);char b[39940]{};f.write(b,sizeof b);}
    const bool badHash=throws([&]{vox::earshot::Detector x(testPath.u8string());});
    std::error_code error;std::filesystem::remove(testPath,error);
    CHECK(badHash&&!error);
    std::puts("Earshot model identity, recurrent reset, numerical silence and malformed PCM checks passed.");return 0;
}