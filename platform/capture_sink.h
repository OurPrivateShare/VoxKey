#pragma once
#include "pcm.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <functional>
#include <limits>
namespace vox {
class CaptureSink final:public QIODevice{
    static QString t(const char *s){return QCoreApplication::translate("PlatformIO",s);}
public:
    vox::Pcm16 convert;QFile file;QString error;QElapsedTimer meter;
    std::function<void(const QByteArray&)> pcm;std::function<void(float)> level;bool memoryOnly=false;quint64 size=0;
    bool init(const QString &path,const QAudioFormat &fmt,int channel=-1){
        if(!convert.configure(fmt,channel)){error=t("麦克风格式无法转换，请选择其他设备。");return false;}
        memoryOnly=path.isEmpty();if(memoryOnly){meter.start();return open(QIODevice::WriteOnly);}
        file.setFileName(path);if(!file.open(QIODevice::WriteOnly|QIODevice::NewOnly)){error=file.errorString();return false;}
        if(file.write(vox::Pcm16::wavHeader(0))!=44){error=file.errorString();file.remove();return false;}meter.start();return open(QIODevice::WriteOnly);
    }
    bool append(const QByteArray &bytes){
        if(size+quint64(bytes.size())>std::numeric_limits<quint32>::max()-36u){error=t("录音超过单个 WAV 文件限制。");return false;}
        if(!memoryOnly&&file.write(bytes)!=bytes.size()){error=file.errorString();return false;}
        size+=quint64(bytes.size());return true;
    }
    void discard(){close();if(!memoryOnly && !file.fileName().isEmpty())file.remove();}
    bool finish(){close();auto last=convert.finish();if(!error.isEmpty()||!append(last))return false;
        if(!last.isEmpty()&&pcm)pcm(last);
        if(!size){error=t("没有收到麦克风音频，请检查设备、权限和输入电平。");return false;}
        if(memoryOnly)return true;
        if(!file.seek(0)||file.write(vox::Pcm16::wavHeader(quint32(size)))!=44||!file.flush()){error=file.errorString();return false;}
        file.close();return true;
    }
protected:
    qint64 readData(char*,qint64)override{return -1;}
    qint64 writeData(const char *data,qint64 len)override{
        if(!error.isEmpty()||len<0||len>std::numeric_limits<int>::max())return -1;
        float peak=0;auto out=convert.consume(QByteArray::fromRawData(data,int(len)),&peak);
        if(!append(out))return -1;if(!out.isEmpty()&&pcm)pcm(out);if(level&&meter.elapsed()>=60){meter.restart();level(peak);}return len;
    }
};
}
