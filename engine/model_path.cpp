#include "model_path.h"
#include <algorithm>
#include <filesystem>
#include <stdexcept>
#include <vector>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif
namespace vox {
namespace fs=std::filesystem;
namespace {
fs::path executable(){
#ifdef _WIN32
    std::vector<wchar_t> buf(512);
    while(buf.size()<=65536){
        const auto n=GetModuleFileNameW(nullptr,buf.data(),static_cast<DWORD>(buf.size()));
        if(n==0)break;
        if(n<buf.size())return fs::canonical(fs::path(std::wstring(buf.data(),n)));
        buf.resize(buf.size()*2);
    }
    throw std::runtime_error("Cannot resolve worker executable");
#elif defined(__linux__)
    std::error_code ec;auto p=fs::canonical("/proc/self/exe",ec);if(!ec && p.is_absolute())return p;
    throw std::runtime_error("Cannot resolve worker via /proc/self/exe");
#else
    throw std::runtime_error("Unsupported platform for portable model safety");
#endif
}
bool same(const fs::path&a,const fs::path&b){
#ifdef _WIN32
    const auto& x=a.native();const auto& y=b.native();
    return CompareStringOrdinal(x.data(),static_cast<int>(x.size()),y.data(),static_cast<int>(y.size()),TRUE)==CSTR_EQUAL;
#else
    return a==b;
#endif
}
void ordinary(const fs::path&p,bool dir){
#ifdef _WIN32
    const auto flags=GetFileAttributesW(p.c_str());
    if(flags==INVALID_FILE_ATTRIBUTES || (flags&FILE_ATTRIBUTE_REPARSE_POINT))
        throw std::runtime_error("Model root or file is missing or is a reparse point");
#endif
    std::error_code ec;auto st=fs::symlink_status(p,ec);
    if(ec || fs::is_symlink(st) || (dir?!fs::is_directory(st):!fs::is_regular_file(st)))
        throw std::runtime_error("Expected an unlinked model file inside portable Data/models");
}
}
std::string portableModel(const std::string& supplied){
    auto native=fs::u8path(supplied).native();
#ifdef _WIN32
    // Construct a fresh path after separator normalization: MinGW
    // make_preferred() can leave cached root-directory components unchanged.
    std::replace(native.begin(),native.end(),L'/',L'\\');
#endif
    auto p=fs::path(native);if(!p.is_absolute())throw std::runtime_error("Model path must be absolute");
    for(const auto& part:p)if(part==".."||part==".")throw std::runtime_error("Relative path components are not permitted for models");
    const auto exe=executable().parent_path();
    const auto data=exe/"Data",root=data/"models";
    ordinary(data,true);ordinary(root,true);
    auto i=p.begin();for(auto j=root.begin();j!=root.end();++j,++i){
        if(i==p.end() || !same(*j,*i))throw std::runtime_error("Model must reside in worker Data/models");
    }
    if(i==p.end())throw std::runtime_error("A model file is required, not its directory");
    fs::path checked=root;
    for(;i!=p.end();++i){
#ifdef _WIN32
        if(i->native().find(L':')!=std::wstring::npos)throw std::runtime_error("Alternate data streams cannot be models");
#endif
        checked/=*i;auto next=i;++next;ordinary(checked,next!=p.end());
    }
    std::error_code ec;auto count=fs::hard_link_count(checked,ec);if(ec||count!=1)
        throw std::runtime_error("Model file must not be hard-linked");
    auto result=checked.u8string();return std::string(reinterpret_cast<const char*>(result.data()),result.size());
}
}
