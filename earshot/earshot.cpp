// Earshot 1.2.2 (MIT), translated from the official Rust implementation at
// c400f15bd232dda30a297eec90235bd09066cab7.
// FFT preserves microfft-rs's butterfly/recombination order. See LICENSE-MIT.txt.
#include "earshot.h"
#include "hash.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <stdexcept>

namespace vox::earshot {
namespace {
static_assert(sizeof(float)==4&&std::numeric_limits<float>::is_iec559,"Earshot needs IEEE binary32");
constexpr std::array<std::uint8_t,32> officialHash{
    0x27,0xd6,0xa6,0x64,0x06,0x85,0xac,0x69,0x4a,0x35,0x9c,0xf2,0xd5,0x5c,0xca,0x3b,
    0x10,0xdd,0x70,0x41,0x7d,0x15,0xfa,0xb8,0x2c,0x10,0xbb,0xb2,0xfc,0xaf,0xdd,0x19
};
#include "tables.inc"

struct Complex {
    float re,im;
    Complex operator+(Complex b)const{return {re+b.re,im+b.im};}
    Complex operator-(Complex b)const{return {re-b.re,im-b.im};}
    Complex operator*(Complex b)const{return {re*b.re-im*b.im,re*b.im+im*b.re};}
    Complex operator*(float k)const{return {re*k,im*k};}
    float power()const{return re*re+im*im;}
};
void butterflies(Complex *x,int n){
    if(n==2){auto a=x[0],b=x[1];x[0]=a+b;x[1]=a-b;return;}
    const int m=n/2,u=m/2,step=1024/n;
    butterflies(x,m);butterflies(x+m,m);
    auto a=x[0],b=x[m];x[0]=a+b;x[m]=a-b;
    auto apply=[&](int k,Complex t){auto left=x[k],right=x[k+m];auto y=t*right;x[k]=left+y;x[k+m]=left-y;};
    for(int k=1;k<u;++k){int s=k*step;apply(k,{-sine[255-s],sine[s-1]});}
    apply(u,{0.f,-1.f});
    for(int k=u+1;k<m;++k){int s=(k-u)*step;apply(k,{sine[s-1],sine[255-s]});}
}
std::array<float,513> powerSpectrum(const std::array<float,768>& ring){
    std::array<Complex,513> fft{};
    for(int i=0;i<384;++i)fft[i]={ring[i*2]*hann[i*2],ring[i*2+1]*hann[i*2+1]};
    // Same swaps as upstream's 512-point bit reversal table (swap once).
    for(unsigned i=0,j=0;i<512;++i){
        if(i<j)std::swap(fft[i],fft[j]);
        unsigned b=256;while(b&&(j&b)){j^=b;b>>=1;}j^=b;
    }
    butterflies(fft.data(),512);
    auto first=fft[0];fft[0]={first.re+first.im,first.re-first.im};
    for(int k=1;k<256;++k){
        float re=-sine[255-k],im=sine[k-1];
        auto a=fft[k],b=fft[512-k];auto sum=(a+b)*0.5f,diff=(a-b)*0.5f;
        fft[k]={sum.re+re*sum.im+im*diff.re,diff.im+im*sum.im-re*diff.re};
        fft[512-k]={sum.re-re*sum.im-im*diff.re,-diff.im+im*sum.im-re*diff.re};
    }
    fft[256].im=-fft[256].im;fft[512].re=fft[0].im;fft[0].im=0.f;
    std::array<float,513> out{};
    constexpr float fac=1.f/(32768.f*32768.f);
    for(int i=0;i<513;++i)out[i]=fft[i].power()*fac;
    return out;
}
void layer1(const float *features,const float *w,float *out){
    // 3x3 depthwise convolution, pointwise projection, max pooling + ReLU.
    float row[38]{};
    for(int ox=0;ox<38;++ox){float v=0;
        for(int kh=0;kh<3;++kh)for(int kw=0;kw<3;++kw)v+=features[kh*40+ox+kw]*w[40+kh*3+kw];
        row[ox]=v;
    }
    for(int c=0;c<16;++c){float proj[38];
        for(int ox=0;ox<38;++ox)proj[ox]=row[ox]*w[49+c]+w[65+c];
        for(int q=0;q<18;++q){float v=0;for(int x=0;x<3;++x)v=std::max(v,proj[q*2+x]);out[c*18+q]=v;}
    }
}
void layer2(const float *in,const float *w,float *out){
    for(int ox=0;ox<9;++ox){
        float dw[16]{};
        for(int c=0;c<16;++c)for(int kw=0;kw<3;++kw){
            int ix=ox*2+kw-1;if(ix>=0&&ix<18)dw[c]+=in[c*18+ix]*w[81+c*3+kw];
        }
        for(int oc=0;oc<16;++oc){float v=0;for(int c=0;c<16;++c)v+=dw[c]*w[129+oc*16+c];out[oc*9+ox]=std::max(v+w[385+oc],0.f);}
    }
}
void layer3(const float *in,const float *w,std::int16_t *out){
    for(int ox=0;ox<5;++ox){
        float dw[16]{};
        for(int c=0;c<16;++c)for(int kw=0;kw<3;++kw){
            int ix=ox*2+kw-1;if(ix>=0&&ix<9)dw[c]+=in[c*9+ix]*w[401+c*3+kw];
        }
        for(int oc=0;oc<16;++oc){float v=0;for(int c=0;c<16;++c)v+=dw[c]*w[449+oc*16+c];
            out[ox*16+oc]=std::int16_t(std::clamp(std::round(v*32768.f),-32768.f,32767.f));
        }
    }
}
// Rust release builds use two's-complement wrapping i32 operations. Explicit
// bit conversions preserve that behavior without C++ signed overflow/shift UB.
std::int32_t signedBits(std::uint32_t u){
    return u<=0x7fffffffu?std::int32_t(u):std::int32_t(std::int64_t(u)-4294967296LL);
}
std::int64_t right33(std::int64_t n){
    constexpr std::int64_t denom=1LL<<33;return n>=0?n/denom:-((-n+denom-1)/denom);
}
template<int N>void gru(const std::int16_t *in,std::int16_t *state,const std::int16_t *w){
    std::uint32_t temp[128]{};
    for(int d=0;d<128;++d)for(int f=0;f<N;++f)temp[d]+=std::uint32_t(std::int32_t(in[f])*w[d*N+f]);
    for(int i=0;i<64;++i){
        const auto g=std::int64_t(std::clamp(signedBits(temp[64+i]<<2),0,16777215));
        const auto y=(16777215-g)*(std::int64_t(state[i])*512)+g*std::int64_t(signedBits(temp[i]));
        state[i]=std::int16_t(std::clamp(right33(y),std::int64_t(-32768),std::int64_t(32767)));
    }
}
}
Detector::Detector(const std::string &utf8Path){
    auto path=std::filesystem::u8path(utf8Path);
    if(!path.is_absolute()||!std::filesystem::is_regular_file(path))throw std::runtime_error("Earshot requires absolute local model path");
    std::array<std::uint8_t,39940> data{};
    std::ifstream input(path,std::ios::binary);
    if(!input.read(reinterpret_cast<char*>(data.data()),data.size())||input.peek()!=std::char_traits<char>::eof())
        throw std::runtime_error("Earshot model length mismatch; restore exact 1.2.2 weights");
    if(sha256(data.data(),data.size())!=officialHash)throw std::runtime_error("Earshot model SHA-256 mismatch");
    for(std::size_t i=0;i<weights_.size();++i){auto *p=data.data()+i*4;
        std::uint32_t bits=std::uint32_t(p[0])|(std::uint32_t(p[1])<<8)|(std::uint32_t(p[2])<<16)|(std::uint32_t(p[3])<<24);
        std::memcpy(&weights_[i],&bits,4);
    }
    for(std::size_t i=0;i<quantized_.size();++i){
        auto *p=data.data()+weights_.size()*4+2*i;unsigned bits=unsigned(p[0])|(unsigned(p[1])<<8);
        quantized_[i]=std::int16_t(bits<=32767?int(bits):int(bits)-65536);
    }
}
void Detector::reset() noexcept{state_.fill(0);features_.fill(0);ring_.fill(0);prev_=0.f;}
float Detector::predict(const float *frame){
    if(!frame)throw std::invalid_argument("Earshot needs 256 samples");
    for(int i=0;i<frameSamples;++i)if(!std::isfinite(frame[i])||std::abs(frame[i])>1.f)
        throw std::invalid_argument("Earshot expects finite normalized PCM [-1, 1]");
    std::memmove(ring_.data(),ring_.data()+256,512*sizeof(float));
    for(int i=0;i<frameSamples;++i){float v=frame[i]*32768.f;ring_[512+i]=v-0.97f*prev_;prev_=v;}
    const auto power=powerSpectrum(ring_);
    std::memmove(features_.data(),features_.data()+40,80*sizeof(float));float *f=features_.data()+80;
    for(int i=0;i<40;++i){float sum=0;auto band=mel[i];for(int j=0;j<band.count;++j)sum+=power[band.start+j]*band.values[j];
        f[i]=std::log(sum+1e-20f);
    }
    float squares=0;for(int i=0;i<40;++i)squares+=f[i]*f[i];const float invRms=1.f/std::sqrt(squares/40.f);
    for(int i=0;i<40;++i)f[i]=weights_[i]*f[i]*invRms;
    float l1[288],l2[144];std::int16_t l3[80];
    layer1(features_.data(),weights_.data(),l1);layer2(l1,weights_.data(),l2);layer3(l2,weights_.data(),l3);
    gru<80>(l3,state_.data(),quantized_.data());
    gru<64>(state_.data(),state_.data()+64,quantized_.data()+10240);
    std::uint32_t sum=0;for(int i=0;i<128;++i)sum+=std::uint32_t(std::int32_t(state_[i])*quantized_[18432+i]);
    const float out=float(signedBits(sum))/16777216.f;return 1.f/(1.f+std::exp(-out));
}
} // namespace vox::earshot
