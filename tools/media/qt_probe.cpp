// Development probe only: transform an existing, authorized fixture to a temporary
// 16kHz file via the *actual* application fallback. No audio capture or playback.
#include "mediafallback.h"
#include <QtCore>
#include <QAudioDecoder>
#include <cstdio>
int main(int argc,char **argv){
    QCoreApplication app(argc,argv);if(app.arguments().size()<2)return 2;
    QTemporaryDir d(QDir(QCoreApplication::applicationDirPath()).filePath("media-test-XXXXXX"));if(!d.isValid())return 3;
    QAudioDecoder capability;
    std::printf("Qt %s, decoder availability=%d\n",qVersion(),int(capability.availability()));
    const auto cancel=std::make_shared<std::atomic_bool>(false);int failures=0;
    double expected=0;for(int i=1;i<app.arguments().size();++i){
        if(app.arguments()[i].startsWith("--seconds=")){bool ok=false;expected=app.arguments()[i].mid(10).toDouble(&ok);if(!ok||expected<=0)return 2;continue;}
        auto input=app.arguments().at(i);const auto out=QDir(d.path()).filePath(QString::number(i)+".wav");auto r=vox::mediaNormalize(input,out,cancel);
        QFile f(r.name);bool valid=f.open(QIODevice::ReadOnly);const auto header=valid?f.read(44):QByteArray();valid=valid&&header.size()==44&&header.left(4)=="RIFF"&&header.mid(8,4)=="WAVE"&&f.size()>6400;
        const qint64 count=valid?f.size()-44:0;double seconds=count/32000.0;if(expected>0&&qAbs(seconds-expected)>.25)valid=false;
        auto n=QFileInfo(input).fileName().toUtf8();std::printf("%s: %s, PCM bytes=%lld, duration=%.3f expected=%.3f; %s\n",n.constData(),valid?"PASS":"FAIL",static_cast<long long>(count),seconds,expected,r.error.toUtf8().constData());if(!valid)++failures;expected=0;
    }return failures?1:0;
}