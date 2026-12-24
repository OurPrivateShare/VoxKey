#pragma once
#include <QAudioFormat>
#include <QByteArray>
#include <QVector>
namespace vox {
// Streaming downmix and area-average resampling. Keeps only a partial device frame
// and one integral across calls; independent of chunk boundaries.
class Pcm16 {
public:
    bool configure(const QAudioFormat &format,int channel = -1);
    QByteArray consume(const QByteArray &bytes,float *peak=nullptr);
    QByteArray finish();
    static QByteArray wavHeader(quint32 dataBytes);
private:
    double sample(const uchar *p) const;
    QAudioFormat fmt;
    QByteArray tail;
    int filled=0,channel=-1;
    double sum=0;
};
}