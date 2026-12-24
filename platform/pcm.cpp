#include "pcm.h"
#include <QtEndian>
#include <cmath>
#include <cstring>
#include <limits>
namespace vox {
namespace {
void append(QByteArray &out,double n) {
    const qint16 v=qint16(qBound(-32768.0,std::round(n*32768.0),32767.0));
    char b[2]; qToLittleEndian<qint16>(v,reinterpret_cast<uchar*>(b));out.append(b,2);
}
}
bool Pcm16::configure(const QAudioFormat &f,int selected) {
    if(selected < -1 || selected >= f.channelCount() || !f.isValid() || f.codec()!="audio/pcm" || f.sampleRate()<4000 || f.sampleRate()>384000 ||
       f.channelCount()<1 || f.channelCount()>32 ||
       !(f.sampleSize()==8||f.sampleSize()==16||f.sampleSize()==24||f.sampleSize()==32) ||
       !(f.sampleType()==QAudioFormat::SignedInt||f.sampleType()==QAudioFormat::UnSignedInt||
         (f.sampleType()==QAudioFormat::Float && f.sampleSize()==32))) return false;
    fmt=f;channel=selected;tail.clear();sum=0;filled=0;return true;
}
double Pcm16::sample(const uchar *p) const {
    const int n=fmt.sampleSize()/8;
    quint32 x=0;
    for(int i=0;i<n;++i) x=(x<<8)|p[fmt.byteOrder()==QAudioFormat::LittleEndian?n-i-1:i];
    if(fmt.sampleType()==QAudioFormat::Float){
        float v;std::memcpy(&v,&x,4);return std::isfinite(v)?qBound(-1.0,double(v),1.0):0.;
    }
    const qint64 mid=qint64(1)<<(8*n-1);
    const qint64 v=fmt.sampleType()==QAudioFormat::UnSignedInt?qint64(x)-mid:
                   ((qint64(x)&mid)?qint64(x)-2*mid:qint64(x));
    return double(v)/double(mid);
}
QByteArray Pcm16::consume(const QByteArray &bytes,float *peak) {
    if(peak)*peak=0;if(!fmt.isValid())return {};
    const int stride=fmt.channelCount()*fmt.sampleSize()/8;
    const QByteArray data=tail+bytes; const int stop=data.size()/stride*stride;
    tail=data.mid(stop);QByteArray out;
    for(int i=0;i<stop;i+=stride){
        double v=0;const auto *p=reinterpret_cast<const uchar*>(data.constData()+i);
        if(channel>=0)v=sample(p+channel*fmt.sampleSize()/8);
        else{for(int c=0;c<fmt.channelCount();++c)v+=sample(p+c*fmt.sampleSize()/8);v/=fmt.channelCount();}
        if(peak)*peak=qMax(*peak,float(std::abs(v)));
        int units=16000;
        while(units>0){
            const int part=qMin(units,fmt.sampleRate()-filled);sum+=part*v;filled+=part;units-=part;
            if(filled==fmt.sampleRate()){append(out,sum/filled);sum=0;filled=0;}
        }
    }return out;
}
QByteArray Pcm16::finish(){QByteArray out;if(filled)append(out,sum/filled);sum=0;filled=0;tail.clear();return out;}
QByteArray Pcm16::wavHeader(quint32 bytes){
    QByteArray h(44,'\0');char *p=h.data();memcpy(p,"RIFF",4);memcpy(p+8,"WAVEfmt ",8);memcpy(p+36,"data",4);
    auto u32=[&](int pos,quint32 v){qToLittleEndian<quint32>(v,reinterpret_cast<uchar*>(p+pos));};
    auto u16=[&](int pos,quint16 v){qToLittleEndian<quint16>(v,reinterpret_cast<uchar*>(p+pos));};
    u32(4,36+bytes);u32(16,16);u16(20,1);u16(22,1);u32(24,16000);u32(28,32000);u16(32,2);u16(34,16);u32(40,bytes);return h;
}
}