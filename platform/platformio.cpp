#include "platformio.h"
#include "desktop.h"
#include "capture_sink.h"
#include "outputmute.h"
#include "recording_tail.h"
#include <QAudioDeviceInfo>
#include <QAudioInput>
#include <QSoundEffect>
#include <QUrl>
#include <QClipboard>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMimeData>
#include <QPointer>
#include <QProcess>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#include <QUuid>
#include <limits>

namespace {
QString t(const char *s){return QCoreApplication::translate("PlatformIO",s);}
bool reject(QString *e,const QString &s){if(e)*e=s;return false;}
QStringList devices(QAudio::Mode mode){
    QStringList names;for(auto &dev:QAudioDeviceInfo::availableDevices(mode))if(!names.contains(dev.deviceName()))names<<dev.deviceName();
    return names;
}
bool approvedWav(const QString &path){
    if(!QDir::isAbsolutePath(path)||QFileInfo(path).suffix().toLower()!="wav")return false;
    const QString app=QFileInfo(QCoreApplication::applicationDirPath()).canonicalFilePath();
    if(app.isEmpty())return false;
    const QString p=QFileInfo(path).dir().canonicalPath();
    for(auto n:{"temp","recordings"}){
        const QString base=QDir(app).filePath(QStringLiteral("Data/")+QLatin1String(n));
#ifdef Q_OS_WIN
        constexpr auto cs=Qt::CaseInsensitive;
#else
        constexpr auto cs=Qt::CaseSensitive;
#endif
        if(!p.isEmpty()&&p.compare(base,cs)==0&&QFileInfo(base).canonicalFilePath().compare(base,cs)==0)return true;
    }return false;
}
class ObservedMime final:public QMimeData{
public:
    std::function<void()> read;
protected:
    QVariant retrieveData(const QString &mime,QVariant::Type type)const override{
        auto value=QMimeData::retrieveData(mime,type);
        if(read&&!value.isNull()&&(mime=="text/plain"||mime.startsWith("text/plain;")))read();
        return value;
    }
};
struct ClipSave{
    QClipboard::Mode mode=QClipboard::Clipboard;
    std::unique_ptr<QMimeData> before;
    QByteArray token;
    bool capture(QClipboard *cb){
        before=std::make_unique<QMimeData>();auto *m=cb->mimeData(mode);
        if(!m)return true;qsizetype total=0;for(const auto &fmt:m->formats()){
            // Requesting a shell virtual-file stream may download a whole remote
            // attachment. Leave that clipboard untouched instead of materialising it.
            if(fmt.contains("FileContents",Qt::CaseInsensitive))return false;
            auto bytes=m->data(fmt);total+=bytes.size();if(total>32*1024*1024)return false;
            before->setData(fmt,bytes);
        }return true;
    }
    void write(QClipboard *cb,const QString &s,std::function<void()> read={}){
        token=QUuid::createUuid().toRfc4122();auto *m=new ObservedMime;m->read=std::move(read);m->setText(s);
#ifdef Q_OS_WIN
        // OS privacy hints for ephemeral dictation; independent clipboard managers
        // may ignore these. They do not change any global Windows settings.
        m->setData("application/x-qt-windows-mime;value=\"ExcludeClipboardContentFromMonitorProcessing\"",QByteArray(4,'\0'));
        m->setData("application/x-qt-windows-mime;value=\"CanIncludeInClipboardHistory\"",QByteArray(4,'\0'));
        m->setData("application/x-qt-windows-mime;value=\"CanUploadToCloudClipboard\"",QByteArray(4,'\0'));
#endif
        m->setData("application/x-voxkey-output-token",token);cb->setMimeData(m,mode);
    }
    bool owns(QClipboard *cb)const{
        auto *m=cb->mimeData(mode);return !token.isEmpty()&&m&&m->data("application/x-voxkey-output-token")==token;
    }
    void restore(QClipboard *cb){if(!before||!owns(cb))return;
        if(before->formats().isEmpty())cb->clear(mode);else cb->setMimeData(before.release(),mode);}
};
struct Pending{
    ClipSave clip,selection;QString text,method,submit;bool restore=true,primary=false;
    bool reliable=false,armed=false,sent=false,settled=false;QElapsedTimer since; qint64 lastReceipt=-1;
    QString tool="auto";int position=0,after=60;QPointer<QProcess> process;
};
}
struct PlatformIO::Private{
    std::unique_ptr<vox::Desktop> native;
    std::unique_ptr<vox::CaptureSink> sink;
    std::unique_ptr<QAudioInput> input;
    bool fixtureInput=false;QAudioFormat fixtureFormat;
    QVariantMap audio;QString inputName;int inputChannel=-1;QPointer<QIODevice> stream;QTimer idle;vox::RecordingTail tail;
    std::unique_ptr<QSoundEffect> sound;std::unique_ptr<vox::OutputMute> mute;
    bool task=false,fileMayYield=false,launching=false,drainScheduled=false;
    bool activeLocked=false,pendingLocked=false,releasePending=false;
    QElapsedTimer hotkeyClock;QTimer releaseGrace;
    QString activation="hold_or_toggle";int threshold=300,active=-1,pending=-1,releaseId=-1;
    qint64 activeAt=0,pendingAt=0,releasedAt=0,lastPress=-1;
    vox::InputTarget rememberedTarget;
    std::shared_ptr<Pending> output,retiring;
};
PlatformIO::PlatformIO(QObject *p):PlatformIO(vox::createDesktop(),p){}
PlatformIO::PlatformIO(std::unique_ptr<vox::Desktop> desk,QObject *p):QObject(p),d(std::make_unique<Private>()){Q_INIT_RESOURCE(vox_sounds);d->native=std::move(desk);d->hotkeyClock.start();d->releaseGrace.setSingleShot(true);d->releaseGrace.setTimerType(Qt::PreciseTimer);connect(&d->releaseGrace,&QTimer::timeout,this,&PlatformIO::finishHotkeyRelease);d->idle.setSingleShot(true);connect(&d->idle,&QTimer::timeout,this,[this]{if(!d->sink&&!d->audio.value("always_on_microphone").toBool())closeInput();});}
PlatformIO::~PlatformIO(){d->releaseGrace.stop();d->pending=-1;d->audio.clear();cancelPendingOutput();cancelRecording();closeInput();if(d->sound)d->sound->stop();}
QStringList PlatformIO::inputDevices()const{return d->fixtureInput?QStringList{"isolated-fixture"}:devices(QAudio::AudioInput);}
QStringList PlatformIO::outputDevices()const{return d->fixtureInput?QStringList{}:devices(QAudio::AudioOutput);}
QStringList PlatformIO::typingTools()const{return d->native->typingTools();}
QString PlatformIO::platformHint()const{return d->native->hint();}
bool PlatformIO::configureHotkeys(const QVariantMap &o,QString *e){
#ifdef Q_OS_WIN
    QString base="Ctrl+Space",post="Ctrl+Shift+Space";
#else
    QString base="Ctrl+Alt+Space",post="Ctrl+Alt+Shift+Space";
#endif
    if(d->sink)return reject(e,t("录音中不能更改快捷键。"));
    auto activation=o.value("shortcut_activation","hold_or_toggle").toString();
    if(activation!="push_to_talk"&&activation!="hold_or_toggle"&&activation!="toggle")return reject(e,t("快捷键激活模式无效。"));
    QStringList keys;if(o.value("keyboard_implementation").toString()!="none")
        keys<<o.value("transcribe",base).toString()<<o.value("transcribe_with_post_process",post).toString()<<o.value("cancel","Esc").toString();

    auto msg=d->native->bind(keys,[this](int id,bool pressed){onHotkey(id,pressed);});
    if(!msg.isEmpty())return reject(e,msg);
    clearPendingHotkey();resetActiveHotkey();d->lastPress=-1;
    d->activation=activation;d->threshold=qBound(50,o.value("hold_threshold_ms",300).toInt(),3000);
    msg=d->native->cancelEnabled(d->task||bool(d->sink));if(!msg.isEmpty())emit notice(msg);return true;
}
bool PlatformIO::configureAudio(const QVariantMap &opts,QString *e){
    if(d->sink)return reject(e,t("录音中不能更改音频设置。"));
    const int channel=opts.value("selected_channel",-1).toInt();
    if(channel< -1||channel>=32)return reject(e,t("输入声道无效。"));
    bool msOk=false;int ms=opts.value("extra_recording_buffer_ms",0).toInt(&msOk);
    if(!msOk||ms<0||ms>1500)return reject(e,t("录音缓冲时间必须为 0–1500 毫秒。"));
    d->audio=opts;if(d->fixtureInput)return true;
    if(opts.value("always_on_microphone").toBool())return ensureInput(opts.value("selected_microphone").toString(),e);
    closeInput();return true;
}
void PlatformIO::closeInput(){
    d->tail.cancel();d->idle.stop();d->stream=nullptr;auto in=std::move(d->input);
    if(in){in->disconnect(this);in->stop();}
}
void PlatformIO::releaseInput(){
    if(!d->input)return;
    if(d->audio.value("always_on_microphone").toBool())return;
    if(d->audio.value("lazy_stream_close").toBool()){d->idle.start(30000);return;}closeInput();
}
void PlatformIO::drainInput(){
    if(!d->stream)return;
    while(d->stream&&d->input){
        auto available=qMax<qint64>(d->stream->bytesAvailable(),d->input->bytesReady());if(available<=0)break;
        auto b=d->stream->read(qMin<qint64>(32768,available));if(b.isEmpty())break;
        if(d->sink&&d->sink->write(b)!=b.size()){
            auto msg=d->sink->error.isEmpty()?t("写入录音失败。"):d->sink->error;
            d->sink->discard();d->sink.reset();closeInput();if(d->mute)d->mute->request(false);d->active=-1;emit failure(msg);return;
        }
    }
}
bool PlatformIO::ensureInput(const QString &name,QString *e){
    d->idle.stop();
    const int channel=d->audio.value("selected_channel",-1).toInt();
    if(d->input&&d->inputName==name&&d->inputChannel==channel&&d->input->state()!=QAudio::StoppedState)return true;
    closeInput();QAudioDeviceInfo dev=QAudioDeviceInfo::defaultInputDevice();
    if(!name.isEmpty()){dev=QAudioDeviceInfo();for(auto &v:QAudioDeviceInfo::availableDevices(QAudio::AudioInput))if(v.deviceName()==name){dev=v;break;}}
    if(dev.isNull())return reject(e,t("未找到所选录音设备。请检查麦克风连接和权限。"));
    QAudioFormat f;f.setCodec("audio/pcm");f.setSampleRate(16000);f.setChannelCount(qMax(1,channel+1));
    f.setSampleSize(16);f.setByteOrder(QAudioFormat::LittleEndian);f.setSampleType(QAudioFormat::SignedInt);
    if(!dev.isFormatSupported(f))f=dev.nearestFormat(f);
    if(channel>=f.channelCount())f=dev.preferredFormat();
    vox::Pcm16 probe;if(!probe.configure(f,channel))return reject(e,t("所选设备没有对应声道或可转换的录音格式。"));
    d->input=std::make_unique<QAudioInput>(dev,f);d->inputName=name;d->inputChannel=channel;
    d->input->setBufferSize(qMax(4096,int(f.bytesForDuration(160000))));
    QPointer<QAudioInput> instance=d->input.get();
    connect(d->input.get(),&QAudioInput::stateChanged,this,[this,instance](QAudio::State st){
        if(st!=QAudio::StoppedState||!instance||instance->error()==QAudio::NoError)return;
        QTimer::singleShot(0,this,[this,instance]{
            if(!instance||d->input.get()!=instance.data())return;
            if(d->sink){d->sink->discard();d->sink.reset();}
            closeInput();if(d->mute)d->mute->request(false);resetActiveHotkey();if(!d->task)d->native->cancelEnabled(false);
            emit failure(t("麦克风已断开或录音权限不可用，录音未保存。"));
        });
    });
    d->stream=d->input->start();
    if(!d->stream||d->input->state()==QAudio::StoppedState){closeInput();return reject(e,t("无法开始录音，请检查设备是否被占用、系统麦克风权限和音频插件。"));}
    connect(d->stream.data(),&QIODevice::readyRead,this,[this,instance]{if(instance&&d->input.get()==instance.data())drainInput();});return true;
}
bool PlatformIO::startRecording(const QString &path,const QString &name,QString *e){
    if(d->sink)return reject(e,t("正在录音。"));
    if(!path.isEmpty()&&!approvedWav(path)){d->active=-1;return reject(e,t("录音必须是便携 Data/temp 或 Data/recordings 中的新 WAV 文件。"));}
    QAudioFormat format;int channel=d->audio.value("selected_channel",-1).toInt();
    if(d->fixtureInput){format=d->fixtureFormat;}
    else{
        if(!ensureInput(name,e)){resetActiveHotkey();return false;}
        drainInput(); // Drop any idle samples queued before this explicit start.
        if(!d->input){resetActiveHotkey();return reject(e,t("麦克风已断开。"));}
        format=d->input->format();channel=d->inputChannel;
    }
    auto s=std::make_unique<vox::CaptureSink>();
    if(!s->init(path,format,channel)){releaseInput();resetActiveHotkey();return reject(e,s->error);}
    s->pcm=[this](const QByteArray &b){emit pcmReady(b);};
    s->level=[this](float v){emit levelChanged(v);};d->sink=std::move(s);
    auto msg=d->native->cancelEnabled(true);if(!msg.isEmpty())emit notice(msg);feedback(true);
    if(!d->fixtureInput&&d->audio.value("mute_while_recording").toBool()){
        if(!d->mute)d->mute=std::make_unique<vox::OutputMute>([this](const QString &n){emit notice(n);});
        d->mute->request(true);
    }return true;
}
bool PlatformIO::requestStopRecording(QString *e){
    if(!d->sink)return reject(e,t("没有正在进行的录音。"));
    resetActiveHotkey();d->tail.schedule(d->audio.value("extra_recording_buffer_ms",0).toInt(),[this]{
        if(!d->sink)return;
        QString why;const bool success=stopRecording(&why);emit recordingStopped(success,why);
    });
    return true;
}
bool PlatformIO::stopRecording(QString *e){
    d->tail.cancel();if(!d->sink)return reject(e,t("没有正在进行的录音。"));drainInput();
    if(!d->sink)return reject(e,t("录音写入失败。"));resetActiveHotkey();if(!d->task)d->native->cancelEnabled(false);
    auto s=std::move(d->sink);releaseInput();if(d->mute)d->mute->request(false);feedback(false);
    if(!s->finish()){QString why=s->error;s->discard();return reject(e,why);}return true;
}
void PlatformIO::cancelRecording(){
    d->tail.cancel();resetActiveHotkey();if(!d->task)d->native->cancelEnabled(false);
    if(d->sink){d->sink->discard();d->sink.reset();}if(d->mute)d->mute->request(false);releaseInput();
}
void PlatformIO::feedback(bool start){
    if(d->fixtureInput||!d->audio.value("audio_feedback").toBool())return;
    const QString theme=d->audio.value("sound_theme","marimba").toString();const QString kind=start?"start":"stop";
    QUrl url;
    if(theme=="custom"){
        auto p=QDir(QCoreApplication::applicationDirPath()).filePath("Data/sounds/custom_"+kind+".wav");
        if(!QFileInfo::exists(p)){emit notice(t("未找到自定义提示音：")+p);return;}url=QUrl::fromLocalFile(p);
    }else if(theme=="pop"||theme=="marimba"){url=QUrl("qrc:/vox-sounds/"+theme+"_"+kind+".wav");}
    else{emit notice(t("未知的提示音主题。"));return;}
    const auto name=d->audio.value("selected_output_device").toString();auto device=QAudioDeviceInfo::defaultOutputDevice();
    if(!name.isEmpty()){device=QAudioDeviceInfo();for(const auto &v:QAudioDeviceInfo::availableDevices(QAudio::AudioOutput))if(v.deviceName()==name){device=v;break;}}
    if(device.isNull()){emit notice(t("提示音输出设备不可用；录音不受影响。"));return;}
    if(d->sound)d->sound->stop();
    d->sound=std::make_unique<QSoundEffect>(device);auto *effect=d->sound.get();
    connect(effect,&QSoundEffect::statusChanged,this,[this,effect]{if(effect->status()==QSoundEffect::Error)emit notice(t("无法解码提示音；请检查 WAV 文件和音频设备。"));});
    effect->setVolume(qBound(0.,d->audio.value("audio_feedback_volume",1.).toDouble(),1.));effect->setSource(url);effect->play();
}

void PlatformIO::setFixtureInput(const QAudioFormat &format){
    // Private friend-only construction path. Never selectable by a user setting,
    // CLI switch, environment variable, or external process.
    d->fixtureFormat=format;d->fixtureInput=true;
}
bool PlatformIO::feedFixture(const QByteArray &bytes,QString *error){
    if(!d->fixtureInput||!d->sink)return reject(error,t("Fixture recording is not active."));
    if(d->sink->write(bytes)!=bytes.size()){const auto why=d->sink->error;cancelRecording();return reject(error,why);}
    return true;
}
void PlatformIO::setTaskActive(bool active){
    d->task=active;
    if(!active){
        d->fileMayYield=false;
        // A file is switched to idle inside the synchronous preemption callback;
        // its new recording already owns the original key. Don't drop that hold.
        if(!d->launching)resetActiveHotkey();
    }
    auto msg=d->native->cancelEnabled(active||bool(d->sink));
    if(!msg.isEmpty())emit notice(msg);
    if(!active)deferHotkeyDrain();
}
void PlatformIO::setFileMayYield(bool enabled){
    d->fileMayYield=enabled&&!d->sink&&!d->output;
    if(d->fileMayYield)deferHotkeyDrain();
}
void PlatformIO::resetActiveHotkey(){
    if(d->releaseId>=0&&!d->releasePending){
        d->releaseGrace.stop();d->releaseId=-1;
    }
    d->active=-1;d->activeLocked=false;
}
void PlatformIO::clearPendingHotkey(){
    if(d->releaseId>=0&&d->releasePending){
        d->releaseGrace.stop();d->releaseId=-1;
    }
    const bool had=d->pending>=0;d->pending=-1;d->pendingLocked=false;d->rememberedTarget={};
    if(had)emit hotkeyPendingChanged(false);
}
void PlatformIO::deferHotkeyDrain(){
    if(d->pending<0||d->drainScheduled)return;
    d->drainScheduled=true;QTimer::singleShot(0,this,[this]{
        d->drainScheduled=false;dispatchHotkey();
    });
}
bool PlatformIO::drainPendingHotkey(){
    if(d->pending<0)return false;
    dispatchHotkey();
    // Also claims priority if a release grace timer still owes a decision.
    return true;
}
void PlatformIO::dispatchHotkey(){
    if(d->launching||d->pending<0||d->sink||d->output||(d->task&&!d->fileMayYield)||d->active>=0)return;
    if(d->releaseId>=0&&d->releasePending)return;
    const auto target=d->rememberedTarget;const int id=d->pending;
    d->launching=true;d->active=id;d->activeLocked=d->pendingLocked;d->activeAt=d->pendingAt;
    clearPendingHotkey();
    d->native->adopt(target); // Only now is the previous task's target retired.
    emit startRequested(id==1);
    d->launching=false;
    if(!d->task||d->fileMayYield)resetActiveHotkey(); // declined start, not a live hold
}
void PlatformIO::onHotkey(int id,bool pressed){
    if(id==2){if(pressed){clearPendingHotkey();resetActiveHotkey();cancelPendingOutput();emit cancelRequested();}return;}
    if(id<0||id>1)return;
    const qint64 now=d->hotkeyClock.elapsed();
    if(pressed&&d->releaseId==id){
        // X11 can deliver a synthesized release followed by repeat-press. Only
        // true release after the 50ms grace changes a hold into a tap or stop.
        d->releaseGrace.stop();d->releaseId=-1;return;
    }
    if(pressed){
        if(d->lastPress>=0&&now-d->lastPress<30)return;
        d->lastPress=now;
    }
    if(d->active>=0){
        if(id!=d->active)return;
        if(pressed){
            if(d->activeLocked||d->activation=="toggle"){
                resetActiveHotkey();emit stopRequested();
            }
            // Repeat while held is noise, not a stop.
        }else if(!d->activeLocked&&d->activation!="toggle"&&d->releaseId<0){
            d->releaseId=id;d->releasePending=false;d->releasedAt=now;d->releaseGrace.start(50);
        }
        return;
    }
    // UI/CLI may have begun a recording without a physical hold. A new press
    // stops it. A user-selected tail already stopping is busy; remember next.
    if(d->sink&&!d->tail.pending()){
        if(pressed)emit stopRequested();
        return;
    }
    if(d->pending>=0&&id!=d->pending)return;
    if(pressed){
        if(d->pending<0){
            d->pending=id;d->pendingAt=now;d->pendingLocked=d->activation=="toggle";
            d->rememberedTarget=d->native->snapshot();emit hotkeyPendingChanged(true);
            dispatchHotkey();
        }else if(d->activation=="toggle"||d->pendingLocked)clearPendingHotkey();
        // While held, a repeated press is ignored.
    }else if(d->pending==id&&!d->pendingLocked&&d->releaseId<0){
        d->releaseId=id;d->releasePending=true;d->releasedAt=now;d->releaseGrace.start(50);
    }
}
void PlatformIO::finishHotkeyRelease(){
    const int id=d->releaseId;const bool pending=d->releasePending;d->releaseId=-1;
    if(id<0)return;
    const auto held=d->releasedAt-(pending?d->pendingAt:d->activeAt);
    const bool tap=d->activation=="hold_or_toggle"&&held<d->threshold;
    if(pending){
        if(d->pending!=id)return;
        if(tap){d->pendingLocked=true;deferHotkeyDrain();}
        else clearPendingHotkey();
    }else if(d->active==id){
        if(tap)d->activeLocked=true;
        else{resetActiveHotkey();emit stopRequested();}
    }
}
void PlatformIO::captureTarget(){d->native->capture();}
void PlatformIO::cancelPendingOutput(){
    if(!d->output)return;auto p=std::move(d->output);
    if(p->process&&p->process->state()!=QProcess::NotRunning)p->process->kill();
    auto restore=[p]{if(!p->restore)return;auto *cb=QGuiApplication::clipboard();p->clip.restore(cb);if(p->primary)p->selection.restore(cb);};
    if(!p->sent||p->settled){restore();return;}
    // The keystroke was already enqueued. Never republish the user's previous
    // clipboard early just because a task was cancelled: a slow target could
    // otherwise paste that previous, potentially sensitive content.
    d->retiring=p;auto *timer=new QTimer(this);timer->setInterval(25);
    connect(timer,&QTimer::timeout,this,[this,p,timer,restore]{
        if(d->retiring!=p){timer->stop();timer->deleteLater();return;}
        const auto ms=p->since.elapsed();
        const bool safe=p->reliable?((p->lastReceipt>=0&&ms-p->lastReceipt>=200&&ms>=p->after)||ms>=8000):ms>=p->after;
        if(!safe&&p->clip.owns(QGuiApplication::clipboard()))return;
        timer->stop();timer->deleteLater();restore();d->retiring.reset();
    });timer->start();
}
bool PlatformIO::outputText(const QString &source,const QVariantMap &o,QString *e){
    if(source.isEmpty())return reject(e,t("没有可输出的文本。"));
    cancelPendingOutput();
    if(d->retiring)return reject(e,t("前一个粘贴操作正在安全还原剪贴板；本条结果保留在界面，请稍后复制。"));
    const auto text=source+(o.value("append_trailing_space").toBool()?QStringLiteral(" "):QString());
#ifdef Q_OS_WIN
    const QString defaultMethod="ctrl_v";const int defaultAfter=60;
#else
    const QString defaultMethod="shift_insert";const int defaultAfter=500;
#endif
    QString method=o.value("paste_method",defaultMethod).toString();
    const bool copy=o.value("clipboard_handling","dont_modify").toString()=="copy_to_clipboard";
    auto *cb=QGuiApplication::clipboard();
    if(method=="none"){if(copy)cb->setText(text);emit outputFinished(true,copy?t("结果已复制。"):t("已保留结果，不自动输入。"));return true;}
    const bool viaClip=method=="ctrl_v"||method=="shift_insert"||method=="ctrl_shift_v";
    QString tool="auto";
#ifndef Q_OS_WIN
    tool=o.value("typing_tool","auto").toString();
#endif
    if(method=="direct"){
        if(!d->native->typingTools().contains(tool))
            return reject(e,t("所选直接输入工具在当前会话不可用；请改用受支持工具或手动粘贴。"));
        if(tool=="auto"&&!d->native->nativeDirect())
            return reject(e,t("当前平台没有原生 Unicode 直接输入能力；请明确选择受支持工具或手动粘贴。"));
    }
    if(!viaClip&&method!="direct"&&method!="external_script")return reject(e,t("不支持此输出方式。"));
    if(!d->native->targetValid()){if(copy)cb->setText(text);return reject(e,t("未找到原输入焦点。结果保留在界面，可手动复制。"));}
    auto p=std::make_shared<Pending>();p->text=text;p->method=method;p->tool=tool;p->restore=!copy;
    p->reliable=viaClip&&o.value("reliable_paste",false).toBool();
    p->after=qBound(0,o.value("paste_delay_after_ms",defaultAfter).toInt(),10000);
    p->submit=o.value("auto_submit").toBool()?o.value("auto_submit_key","enter").toString():QString();
    if(!p->submit.isEmpty()&&p->submit!="enter"&&p->submit!="ctrl_enter"&&p->submit!="cmd_enter")
        return reject(e,t("自动提交键无效。"));
    auto script=o.value("external_script_path").toString();
    if(method=="external_script"&&(!QDir::isAbsolutePath(script)||!QFileInfo(script).isFile()||!QFileInfo(script).isExecutable()))
        return reject(e,t("外部粘贴程序必须是明确选择的本地可执行文件。"));
    if(viaClip){
        p->primary=method=="shift_insert"&&cb->supportsSelection();p->selection.mode=QClipboard::Selection;
        if(p->restore&&(!p->clip.capture(cb)||(p->primary&&!p->selection.capture(cb))))
            return reject(e,t("原剪贴板过大或含虚拟文件，不能安全快照；已保留原内容，请手动复制结果。"));
        std::function<void()> observe;
        if(p->reliable){std::weak_ptr<Pending> weak=p;
            observe=[weak]{if(auto p=weak.lock())if(p->armed)p->lastReceipt=p->since.elapsed();};}
        p->clip.write(cb,text,observe);if(p->primary)p->selection.write(cb,text,observe);
    }else if(copy)cb->setText(text);
    d->output=p;
    auto finish=[this,p](const QString &why){
        if(d->output!=p)return;
        if(!why.isEmpty()){cancelPendingOutput();emit outputFinished(false,why+t(" 结果仍可手动复制。"));return;}
        auto settle=[this,p](const QString &reason){
            if(d->output!=p)return;
            QString issue=reason;if(issue.isEmpty()&&!p->submit.isEmpty()){
                auto *cb=QGuiApplication::clipboard();if(!p->clip.token.isEmpty()&&(!p->clip.owns(cb)||(p->primary&&!p->selection.owns(cb))))
                    issue=t("剪贴板已改变，不能确认原目标获得正确内容。");
                else issue=d->native->send(p->submit,{});
            }
            // A focus/ownership error after injection is not proof that the
            // target already consumed the paste. Retire it as a cancellation.
            if(reason.isEmpty()||(p->sent&&p->since.elapsed()>=8000))p->settled=true;
            cancelPendingOutput();
            emit outputFinished(issue.isEmpty(),issue.isEmpty()?t("已将结果发送到原窗口。"):t("未自动提交：")+issue);
        };
        if(!p->clip.token.isEmpty()){p->since.start();p->sent=true;}
        if(!p->reliable){QTimer::singleShot(p->after,this,[settle]{settle({});});return;}
        // QMimeData lazily serves the native clipboard. Eager readers before the
        // paste chord do not count. Multiple reads restart a 200 ms quiet window.
        p->armed=true;auto *timer=new QTimer(this);timer->setInterval(35);
        connect(timer,&QTimer::timeout,this,[this,p,timer,settle]{
            if(d->output!=p){timer->stop();timer->deleteLater();return;}
            const auto ms=p->since.elapsed();auto *cb=QGuiApplication::clipboard();QString issue;
            const bool ours=p->clip.owns(cb)&&(!p->primary||p->selection.owns(cb));
            if(!ours)issue=t("剪贴板已被其他操作替换。");
            else if(!d->native->targetValid())issue=t("输入焦点已改变。");
            else if(p->lastReceipt>=0&&ms-p->lastReceipt>=200&&ms>=p->after){}
            else if(ms>=8000)issue=t("在时限内没有获得粘贴读取确认，结果可在窗口内复制。");
            else return;
            timer->stop();timer->deleteLater();settle(issue);
        });timer->start();
    };
    QTimer::singleShot(qBound(0,o.value("paste_delay_ms",60).toInt(),10000),this,[this,p,cb,finish,script,viaClip]{
        if(d->output!=p)return;
        if(!d->native->targetValid()){finish(t("输入焦点已改变，已取消输出。"));return;}
        if(viaClip&&(!p->clip.owns(cb)||(p->primary&&!p->selection.owns(cb)))){
            finish(t("剪贴板已被其他操作修改，未发送粘贴。"));return;}
        QString executable=script;QStringList args{p->text};
        const bool requestedHelper=p->method=="direct"&&p->tool=="xdotool";
        const bool helper=requestedHelper&&d->native->directProgram(&executable,&args);
        if(requestedHelper&&!helper){finish(t("已选择的输入工具已不可用或输入目标改变，不自动切换其他工具。"));return;}
        if(p->method=="direct"&&!helper){
            // Yield between chunks; cancellation/focus changes must stop the rest of a long result.
            auto step=std::make_shared<std::function<void()>>();std::weak_ptr<std::function<void()>> weak=step;
            *step=[this,p,finish,weak]{
                if(d->output!=p)return;
                int count=qMin(96,p->text.size()-p->position);
                if(p->position+count<p->text.size()&&p->text.at(p->position+count-1).isHighSurrogate())--count;
                auto why=d->native->send("direct",p->text.mid(p->position,count));if(!why.isEmpty()){finish(why);return;}
                p->position+=count;if(p->position>=p->text.size()){finish({});return;}
                if(auto next=weak.lock())QTimer::singleShot(0,this,[next]{(*next)();});
            };(*step)();return;
        }
        if(p->method!="external_script"&&!helper){finish(d->native->send(p->method,p->text));return;}
        auto *proc=new QProcess(this);p->process=proc;
        proc->setStandardOutputFile(QProcess::nullDevice());proc->setStandardErrorFile(QProcess::nullDevice());
        connect(proc,QOverload<int,QProcess::ExitStatus>::of(&QProcess::finished),this,[proc,finish](int code,QProcess::ExitStatus status){
            proc->deleteLater();finish(status==QProcess::NormalExit&&code==0?QString():t("外部粘贴程序未成功退出。"));
        });
        connect(proc,&QProcess::errorOccurred,this,[proc,finish](QProcess::ProcessError err){
            if(err==QProcess::FailedToStart){proc->deleteLater();finish(t("无法执行外部粘贴程序。"));}});
        QTimer::singleShot(15000,proc,[proc,finish]{if(proc->state()!=QProcess::NotRunning){proc->kill();finish(t("外部粘贴程序超时。"));}});
        if(helper){
            auto *watch=new QTimer(proc);watch->setInterval(30);connect(watch,&QTimer::timeout,this,[this,p,proc,finish]{
                if(d->output==p&&!d->native->targetValid()&&proc->state()!=QProcess::NotRunning){
                    proc->kill();finish(t("输入目标已改变；已停止后续输入。"));
                }
            });watch->start();proc->start(executable,args);proc->write(p->text.toUtf8());
        }else proc->start(executable,args);
        proc->closeWriteChannel();
    });return true;
}
bool PlatformIO::setAutostart(bool enabled,QString *e){
    const QString exe=QCoreApplication::applicationFilePath();
#ifdef Q_OS_WIN
    QSettings reg("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run",QSettings::NativeFormat);
    const QString name=QStringLiteral("VoxKey.Portable");QString val=QStringLiteral("\"")+QDir::toNativeSeparators(exe)+QStringLiteral("\"");
    if(reg.contains(name)&&reg.value(name).toString()!=val)return reject(e,t("已有其他安装创建的启动项，未覆盖。"));
    if(enabled)reg.setValue(name,val);else if(reg.contains(name))reg.remove(name);reg.sync();
    if(reg.status()!=QSettings::NoError)return reject(e,t("无法更新当前用户的自启动设置。"));
#else
    auto dir=QDir(QStandardPaths::writableLocation(QStandardPaths::ConfigLocation)).filePath("autostart");
    auto path=QDir(dir).filePath("voxkey-portable.desktop");QString escaped=exe;
    escaped.replace("\\","\\\\").replace("\"","\\\"").replace("$","\\$").replace("`","\\`").replace("%","%%");
    QString execLine="Exec=\""+escaped+"\"";QByteArray body=("[Desktop Entry]\nType=Application\nName=VoxKey\n"+execLine+"\nX-VoxKey-Portable=true\n").toUtf8();
    if(QFileInfo::exists(path)){
        QFile old(path);if(!old.open(QIODevice::ReadOnly)||old.size()!=body.size()||old.readAll()!=body)return reject(e,t("已有其他启动项，未覆盖。"));
        old.close();if(!enabled&&!QFile::remove(path))return reject(e,t("无法删除启动项。"));return true;
    }
    if(!enabled)return true;if(!QDir().mkpath(dir))return reject(e,t("无法创建当前用户的启动目录。"));
    QFile f(path);if(!f.open(QIODevice::WriteOnly|QIODevice::NewOnly)||f.write(body)!=body.size()||!f.flush())return reject(e,t("无法写入启动项。"));
#endif
    return true;
}