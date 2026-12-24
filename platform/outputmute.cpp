#include "outputmute.h"
#include <QCoreApplication>
#include <QMetaObject>
#include <QPointer>
#include <QThread>
#ifdef Q_OS_WIN
#include <windows.h>
#include <mmdeviceapi.h>
#include <endpointvolume.h>
#else
#include <QProcess>
#include <QProcessEnvironment>
#include <QStandardPaths>
#endif
namespace vox {
namespace {
QString tr(const char *s){return QCoreApplication::translate("PlatformIO",s);}
class Endpoint{
    bool owned=false;
#ifdef Q_OS_WIN
    IAudioEndpointVolume *volume=nullptr;bool com=false;
    void close(){if(volume){volume->Release();volume=nullptr;}if(com){CoUninitialize();com=false;}}
#else
    QString target,program;
    bool run(const QStringList &args,QString *out=nullptr){
        if(program.isEmpty())return false;
        QProcess p;auto env=QProcessEnvironment::systemEnvironment();env.insert("LC_ALL","C");p.setProcessEnvironment(env);
        p.start(program,args);p.closeWriteChannel();
        if(!p.waitForStarted(750)||!p.waitForFinished(1200)){p.kill();p.waitForFinished(500);return false;}
        if(p.exitStatus()!=QProcess::NormalExit||p.exitCode()!=0)return false;
        if(out)*out=QString::fromUtf8(p.readAllStandardOutput()).trimmed();return true;
    }
#endif
public:
    QString set(bool on){
        if(!on && !owned)return {};if(on&&owned)return {};
#ifdef Q_OS_WIN
        if(on){
            if(FAILED(CoInitializeEx(nullptr,COINIT_MULTITHREADED)))return tr("无法初始化音量接口，继续录音但不静音。");
            com=true;IMMDeviceEnumerator *en=nullptr;IMMDevice *dev=nullptr;
            HRESULT hr=CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_INPROC_SERVER,__uuidof(IMMDeviceEnumerator),reinterpret_cast<void**>(&en));
            if(SUCCEEDED(hr))hr=en->GetDefaultAudioEndpoint(eRender,eMultimedia,&dev);
            if(SUCCEEDED(hr))hr=dev->Activate(__uuidof(IAudioEndpointVolume),CLSCTX_INPROC_SERVER,nullptr,reinterpret_cast<void**>(&volume));
            if(en)en->Release();if(dev)dev->Release();BOOL before=FALSE;
            if(SUCCEEDED(hr))hr=volume->GetMute(&before);
            if(SUCCEEDED(hr)&&!before){hr=volume->SetMute(TRUE,nullptr);owned=SUCCEEDED(hr);}
            if(!owned)close();if(FAILED(hr))return tr("无法静音输出设备；录音不受影响。");return {};
        }
        BOOL muted=FALSE;HRESULT hr=volume->GetMute(&muted);
        if(SUCCEEDED(hr)&&muted)hr=volume->SetMute(FALSE,nullptr);owned=false;close();
        if(FAILED(hr))return tr("无法恢复原输出设备的音量，请检查系统静音开关。");
#else
        if(on){
            program=QStandardPaths::findExecutable("pactl");QString state;
            if(!run({"get-default-sink"},&target)||target.isEmpty()||target.startsWith('-')||
               !run({"get-sink-mute",target},&state))return tr("无法通过 PulseAudio/PipeWire 的 pactl 访问输出设备；不更改音量。");
            if(state=="Mute: yes")return {};
            if(state!="Mute: no"||!run({"set-sink-mute",target,"1"}))return tr("无法静音输出设备；录音不受影响。");
            owned=true;
        }else{
            QString state;bool ok=run({"get-sink-mute",target},&state);
            if(ok&&state=="Mute: yes")ok=run({"set-sink-mute",target,"0"});
            owned=false;target.clear();if(!ok)return tr("无法恢复原输出设备，请检查系统静音开关。");
        }
#endif
        return {};
    }
};
}
struct OutputMute::State{
    QThread worker;QObject *runner=new QObject;Endpoint endpoint;std::function<void(const QString&)> notice;
    explicit State(std::function<void(const QString&)> n):notice(std::move(n)){
        runner->moveToThread(&worker);QObject::connect(&worker,&QThread::finished,runner,&QObject::deleteLater);worker.start();
    }
};
OutputMute::OutputMute(std::function<void(const QString&)> n):d(std::make_unique<State>(std::move(n))){}
OutputMute::~OutputMute(){
    if(d->worker.isRunning()){
        QMetaObject::invokeMethod(d->runner,[this]{d->endpoint.set(false);},Qt::BlockingQueuedConnection);
        d->worker.quit();d->worker.wait();
    }
}
void OutputMute::request(bool on){
    QMetaObject::invokeMethod(d->runner,[this,on]{
        const auto msg=d->endpoint.set(on);if(!msg.isEmpty())
            QMetaObject::invokeMethod(this,[this,msg]{d->notice(msg);},Qt::QueuedConnection);
    },Qt::QueuedConnection);
}
}