#include "earshot.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <iomanip>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif
// Test-only command: reads PCM16LE frames from stdin, prints one probability per frame.
// The source stream is provided by the fixture harness, not a microphone.
int main(int argc,char **argv){
    if(argc!=2)return 2;
#ifdef _WIN32
    _setmode(_fileno(stdin),_O_BINARY);
#endif
    try{
        vox::earshot::Detector detector(argv[1]);unsigned char bytes[512];float frame[256];
        std::cout<<std::setprecision(10);
        for(;;){auto n=std::fread(bytes,1,sizeof bytes,stdin);if(n==0)break;if(n!=sizeof bytes)return 3;
            for(int i=0;i<256;++i){unsigned v=unsigned(bytes[i*2])|(unsigned(bytes[i*2+1])<<8);frame[i]=float(v<=32767?int(v):int(v)-65536)/32768.f;}
            std::cout<<detector.predict(frame)<<'\n';
        }return std::ferror(stdin)?3:0;
    }catch(const std::exception &e){std::fprintf(stderr,"%s\n",e.what());return 1;}
}