#include "platform_fixture.h"
#include "capture_sink.h"
#include "desktop.h"
#include "recording_tail.h"
#include <QClipboard>
#include <QFileInfo>
#include <QEventLoop>
#include <QGuiApplication>
#include <QMimeData>
#include <QTimer>
#include <QtEndian>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#define CHECK(e) do {if(!(e)){std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#e);return 1;}}while(false)
static void tick(int ms=20){QEventLoop l;QTimer::singleShot(ms,&l,&QEventLoop::quit);l.exec();}
class FixtureDesktop final:public vox::Desktop{
public:
    KeyEvent receive;bool valid=true,native=true,helperAvailable=false;mutable int captures=0;int helperCalls=0;quintptr foreground=1,chosen=0;QStringList sends;QString fail;
    QString bind(const QStringList &,KeyEvent f)override{receive=std::move(f);return {};}
    QString cancelEnabled(bool)override{return {};}
    vox::InputTarget snapshot()const override{++captures;return {foreground,0,0};}
    void adopt(vox::InputTarget target)override{chosen=target.window;}
    bool targetValid()const override{return valid&&chosen==foreground;}
    QString send(const QString &s,const QString &)override{sends<<s;return valid?fail:"lost";}
    QString hint()const override{return {};}
    bool nativeDirect()const override{return native;}
    QStringList typingTools()const override{return helperAvailable?QStringList{"auto","xdotool"}:QStringList{"auto"};}
    bool directProgram(QString *,QStringList *)const override{
        // Never create an actual process: simulate tool disappearing after delay.
        ++const_cast<FixtureDesktop*>(this)->helperCalls;return false;
    }
};

int main(int argc,char **argv){
    qputenv("QT_QPA_PLATFORM","offscreen");QGuiApplication app(argc,argv);
    CHECK(QGuiApplication::platformName()=="offscreen");
    // The production recording-tail scheduler must stay asynchronous, accept
    // only one pending stop and cancel without a later ghost completion.
    {
        vox::RecordingTail tail;int completions=0;
        tail.schedule(0,[&]{++completions;});CHECK(completions==0&&tail.pending());
        tick(30);CHECK(completions==1&&!tail.pending());
        tail.schedule(90,[&]{++completions;});tick(35);CHECK(completions==1&&tail.pending());
        tail.schedule(1400,[&]{completions+=100;});tick(130);CHECK(completions==2&&!tail.pending());
        tail.schedule(70,[&]{completions+=100;});tail.cancel();tick(120);CHECK(completions==2&&!tail.pending());
        tail.schedule(20,[&]{++completions;});tick(60);CHECK(completions==3&&!tail.pending());
    }
    vox::Pcm16 conv;QAudioFormat f;f.setCodec("audio/pcm");f.setByteOrder(QAudioFormat::LittleEndian);
    f.setChannelCount(2);f.setSampleRate(48000);f.setSampleSize(16);f.setSampleType(QAudioFormat::SignedInt);
    CHECK(conv.configure(f));
    // Numerical frame fixtures only (not rendered, played or saved as audio).
    QByteArray bytes;for(int i=0;i<18;++i){char b[2];qToLittleEndian<qint16>(i%2?100:300,reinterpret_cast<uchar*>(b));bytes.append(b,2);}
    auto ref=conv.consume(bytes)+conv.finish();CHECK(ref.size()==6);
    for(int i=0;i<6;i+=2)CHECK(qFromLittleEndian<qint16>(reinterpret_cast<const uchar*>(ref.constData()+i))==200);
    for(int stride=1;stride<=bytes.size();++stride){CHECK(conv.configure(f));QByteArray actual;
        for(int i=0;i<bytes.size();i+=stride)actual+=conv.consume(bytes.mid(i,stride));actual+=conv.finish();CHECK(ref==actual);}
    auto header=vox::Pcm16::wavHeader(6);CHECK(header.size()==44&&header.left(4)=="RIFF"&&header.mid(8,4)=="WAVE");
    CHECK(qFromLittleEndian<quint32>(reinterpret_cast<const uchar*>(header.constData()+24))==16000);
    CHECK(qFromLittleEndian<quint32>(reinterpret_cast<const uchar*>(header.constData()+40))==6);
    // Empty destination is the zero-history path: exercise the production sink with
    // numerical data in memory, including a partial final resample bucket.
    {vox::CaptureSink sink;QByteArray got;sink.pcm=[&](const QByteArray &b){got+=b;};
     CHECK(sink.init(QString(),f));CHECK(sink.file.fileName().isEmpty()&&!sink.file.isOpen());
     CHECK(sink.write(bytes.constData(),8)==8&&got.isEmpty());CHECK(sink.finish());
     CHECK(got.size()==2&&qFromLittleEndian<qint16>(reinterpret_cast<const uchar*>(got.constData()))==200);
     CHECK(sink.file.fileName().isEmpty()&&!sink.file.isOpen());}
    {vox::CaptureSink sink;QByteArray got;sink.pcm=[&](const QByteArray &b){got+=b;};
     CHECK(sink.init(QString(),f));CHECK(sink.write(bytes.constData(),8)==8);sink.discard();
     CHECK(got.isEmpty()&&sink.file.fileName().isEmpty()&&!sink.file.isOpen());}
    CHECK(conv.configure(f,1));auto right=conv.consume(bytes)+conv.finish();
    CHECK(right.size()==6&&qFromLittleEndian<qint16>(reinterpret_cast<const uchar*>(right.constData()))==100);
    CHECK(!conv.configure(f,2));CHECK(!conv.configure(f,-2));
    f.setSampleSize(12);CHECK(!conv.configure(f));
    auto fake=std::make_unique<FixtureDesktop>();auto *desk=fake.get();auto io=PlatformIoFixture::create(std::move(fake));
    int starts=0,stops=0,cancels=0,finish=0;bool post=false,ok=false;
    QObject::connect(io.get(),&PlatformIO::startRequested,[&](bool value){++starts;post=value;io->setTaskActive(true);});
    QObject::connect(io.get(),&PlatformIO::stopRequested,[&]{++stops;io->setTaskActive(false);});
    QObject::connect(io.get(),&PlatformIO::cancelRequested,[&]{++cancels;});
    QObject::connect(io.get(),&PlatformIO::outputFinished,[&](bool v,const QString &){++finish;ok=v;});
    QString err;
    CHECK(io->configureAudio({{"always_on_microphone",false},{"lazy_stream_close",true},{"audio_feedback",false}},&err));
    CHECK(!io->configureAudio({{"selected_channel",90}},&err));
    CHECK(io->configureAudio({{"extra_recording_buffer_ms",1500}},&err));
    CHECK(!io->configureAudio({{"extra_recording_buffer_ms",1501}},&err));
    CHECK(!io->configureAudio({{"extra_recording_buffer_ms",-1}},&err));
    CHECK(!io->requestStopRecording(&err));
    CHECK(QFileInfo(":/vox-sounds/marimba_start.wav").exists()&&QFileInfo(":/vox-sounds/pop_stop.wav").exists());
    CHECK(io->configureHotkeys({{"shortcut_activation","toggle"}},&err));desk->receive(0,true);desk->receive(0,false);tick(40);desk->receive(0,true);
    CHECK(starts==1&&stops==1&&!post&&desk->captures==1);
    CHECK(io->configureHotkeys({{"shortcut_activation","push_to_talk"}},&err));desk->receive(1,true);desk->receive(1,false);tick(80);CHECK(starts==2&&stops==2&&post);
    CHECK(io->configureHotkeys({{"shortcut_activation","hold_or_toggle"},{"hold_threshold_ms",50}},&err));
    desk->receive(0,true);desk->receive(0,false);tick(80);CHECK(stops==2);desk->receive(0,true);desk->receive(0,false);CHECK(stops==3);
    tick(40);desk->receive(0,true);tick(85);desk->receive(0,false);tick(80);CHECK(stops==4);desk->receive(2,true);CHECK(cancels==1);
    CHECK(!io->configureHotkeys({{"shortcut_activation","invalid"}},&err));CHECK(!io->stopRecording(&err));
    CHECK(!io->startRecording("relative.wav",QString(),&err)); // rejects before audio-device access
    auto *cb=QGuiApplication::clipboard();auto *mime=new QMimeData;mime->setText("before");mime->setData("application/x-test-vox","xyz");cb->setMimeData(mime);
    QVariantMap opts{{"paste_method","ctrl_v"},{"paste_delay_ms",1},{"paste_delay_after_ms",1},{"auto_submit",true},{"auto_submit_key","ctrl_enter"}};
    CHECK(io->outputText("test",opts,&err));tick(60);CHECK(ok&&finish==1&&desk->sends==QStringList({"ctrl_v","ctrl_enter"}));
    CHECK(cb->text()=="before"&&cb->mimeData()->data("application/x-test-vox")=="xyz");
    desk->sends.clear();CHECK(io->outputText("canceled",opts,&err));io->cancelPendingOutput();tick();
    CHECK(desk->sends.isEmpty()&&finish==1&&cb->text()=="before");
    CHECK(io->outputText("focus",opts,&err));desk->valid=false;tick();CHECK(!ok&&finish==2&&desk->sends.isEmpty()&&cb->text()=="before");
    CHECK(!io->outputText("lost",opts,&err));desk->valid=true;
    CHECK(io->outputText("superseded",opts,&err));cb->setText("user changed");tick();CHECK(!ok&&finish==3&&desk->sends.isEmpty()&&cb->text()=="user changed");
    QVariantMap copy{{"paste_method","none"},{"clipboard_handling","copy_to_clipboard"},{"append_trailing_space",true}};
    CHECK(io->outputText(QString::fromUtf8("中文"),copy,&err)&&cb->text()==QString::fromUtf8("中文 "));
    CHECK(!io->outputText("",opts,&err));CHECK(!io->outputText("x",{{"paste_method","external_script"},{"external_script_path","relative-file"}},&err));
    { // Paste key already queued, but target has not yet fetched clipboard data.
      cb->setText("private-previous");desk->sends.clear();auto late=opts;late["paste_delay_after_ms"]=180;
      CHECK(io->outputText("intended-text",late,&err));tick(45);CHECK(desk->sends==QStringList({"ctrl_v"}));
      io->cancelPendingOutput();CHECK(cb->text()=="intended-text");CHECK(!io->outputText("replaced-too-early",late,&err));
      tick(225);CHECK(cb->text()=="private-previous"&&desk->sends==QStringList({"ctrl_v"}));}
    auto *virtualFile=new QMimeData;virtualFile->setText("original clip");
    virtualFile->setData("application/x-qt-windows-mime;value=\"FileContents\"","fixture");cb->setMimeData(virtualFile);
    CHECK(!io->outputText("unchanged",opts,&err)&&cb->text()=="original clip");
    int savedFinish=finish;desk->sends.clear();desk->valid=true;cb->setText("original");
    auto receipt=opts;receipt["reliable_paste"]=true;receipt["paste_delay_ms"]=40;
    CHECK(io->outputText("when-ready",receipt,&err));CHECK(cb->text()=="when-ready"); // early read never enables submit
    tick(280);CHECK(finish==savedFinish&&desk->sends==QStringList({"ctrl_v"}));
    CHECK(cb->mimeData()->text()=="when-ready");tick(120);CHECK(finish==savedFinish);
    CHECK(cb->mimeData()->text()=="when-ready");tick(120);CHECK(finish==savedFinish);
    tick(180);CHECK(finish==savedFinish+1&&ok&&cb->text()=="original"&&desk->sends==QStringList({"ctrl_v","ctrl_enter"}));
    CHECK(io->outputText("no-submit",receipt,&err));tick(70);cb->setText("new-owner");tick(120);
    CHECK(!ok&&cb->text()=="new-owner"&&desk->sends.last()=="ctrl_v");
    // Exercise direct typing policy with fixture target only. Auto never starts
    // an external process, and an unavailable explicit helper is not replaced.
    desk->native=false;desk->helperAvailable=true;desk->valid=true;desk->sends.clear();
    QVariantMap typing{{"paste_method","direct"},{"typing_tool","auto"},{"paste_delay_ms",1},{"paste_delay_after_ms",1}};
    CHECK(io->typingTools().contains("xdotool"));CHECK(!io->outputText("not-direct",typing,&err));CHECK(desk->helperCalls==0&&desk->sends.isEmpty());
#ifndef Q_OS_WIN
    typing["typing_tool"]="wtype";CHECK(!io->outputText("not-authorized",typing,&err));CHECK(desk->helperCalls==0);
    typing["typing_tool"]="xdotool";desk->helperAvailable=false;CHECK(!io->outputText("missing",typing,&err));
    desk->helperAvailable=true;CHECK(io->outputText("tool-lost",typing,&err));tick(70);
    CHECK(!ok&&desk->helperCalls==1&&desk->sends.isEmpty());
#endif
    desk->native=true;typing["typing_tool"]="auto";CHECK(io->outputText("native",typing,&err));tick(70);
    CHECK(ok&&desk->sends==QStringList({"direct"}));
    // Production coordinator: remember a hotkey while ASR/output is busy,
    // keep its target separate, preserve toggle parity and hold-release grace.
    {
        auto native=std::make_unique<FixtureDesktop>();auto *d=native.get();
        auto controller=PlatformIoFixture::create(std::move(native));
        int begin=0,end=0;bool mode=false,fileYield=false;
        QObject::connect(controller.get(),&PlatformIO::startRequested,[&](bool ai){
            ++begin;mode=ai;if(fileYield){controller->setTaskActive(false);fileYield=false;}
            controller->setTaskActive(true);
        });
        QObject::connect(controller.get(),&PlatformIO::stopRequested,[&]{++end;controller->setTaskActive(false);});
        QObject::connect(controller.get(),&PlatformIO::cancelRequested,[&]{controller->setTaskActive(false);});
        CHECK(controller->configureHotkeys({{"shortcut_activation","toggle"}},&err));
        controller->captureTarget();CHECK(d->chosen==1);controller->setTaskActive(true);
        d->foreground=2;d->receive(0,true);CHECK(begin==0&&d->chosen==1);
        tick(45);d->receive(1,true);CHECK(begin==0&&d->chosen==1); // other binding ignored
        tick(45);d->receive(0,true);controller->setTaskActive(false);tick(30);CHECK(begin==0&&d->chosen==1); // parity
        controller->setTaskActive(true);tick(45);d->receive(1,true);d->foreground=3;
        controller->setTaskActive(false);CHECK(controller->drainPendingHotkey());CHECK(begin==1&&mode&&d->chosen==2&&!d->targetValid());
        controller->setTaskActive(false);tick(45);
        // Cancel from busy abandons pending; no later dispatch.
        controller->setTaskActive(true);d->receive(0,true);d->receive(2,true);tick(70);CHECK(begin==1);
        CHECK(controller->configureHotkeys({{"shortcut_activation","push_to_talk"}},&err));controller->setTaskActive(true);
        d->receive(0,true);d->receive(0,false);controller->setTaskActive(false);CHECK(controller->drainPendingHotkey());tick(85);CHECK(begin==1);
        // Held through drain, then released. Release measured from original down.
        controller->setTaskActive(true);tick(45);d->receive(0,true);controller->setTaskActive(false);tick(30);CHECK(begin==2);
        d->receive(0,false);tick(80);CHECK(end==1);
        CHECK(controller->configureHotkeys({{"shortcut_activation","hold_or_toggle"},{"hold_threshold_ms",120}},&err));
        controller->setTaskActive(true);d->receive(1,true);tick(25);d->receive(1,false);tick(80);
        controller->setTaskActive(false);tick(25);CHECK(begin==3&&mode);d->receive(1,true);CHECK(end==2);
        // Long hybrid hold wholly inside busy, then release -> no queued start.
        controller->setTaskActive(true);tick(45);d->receive(0,true);tick(160);d->receive(0,false);tick(80);
        controller->setTaskActive(false);tick(30);CHECK(begin==3);
        // Safe file phase dispatches immediately and preserves held state
        // despite the controller's synchronous pause-to-idle transition.
        CHECK(controller->configureHotkeys({{"shortcut_activation","push_to_talk"}},&err));
        controller->setFileMayYield(true);controller->setTaskActive(true);fileYield=true;
        d->foreground=9;d->receive(0,true);CHECK(begin==4&&d->chosen==9);
        d->receive(0,false);tick(85);CHECK(end==3);
        // A short write transaction cannot be preempted.
        controller->setTaskActive(true);controller->setFileMayYield(false);tick(45);d->receive(0,true);CHECK(begin==4);
        controller->clearPendingHotkey();controller->setTaskActive(false);tick(30);CHECK(begin==4);
    }
    { // The second request must not overwrite the previous result's target.
        auto native=std::make_unique<FixtureDesktop>();auto *d=native.get();
        auto p=PlatformIoFixture::create(std::move(native));int started=0,outputs=0;bool ok=false;
        QObject::connect(p.get(),&PlatformIO::startRequested,[&](bool){++started;p->setTaskActive(true);});
        QObject::connect(p.get(),&PlatformIO::outputFinished,[&](bool b,const QString&){ok=b;++outputs;p->setTaskActive(false);});
        CHECK(p->configureHotkeys({{"shortcut_activation","toggle"}},&err));p->captureTarget();p->setTaskActive(true);
        CHECK(p->outputText("old-result",{{"paste_method","direct"},{"paste_delay_ms",90},{"paste_delay_after_ms",0}},&err));
        d->foreground=77;d->receive(0,true);CHECK(d->chosen==1&&started==0);
        tick(140);CHECK(outputs==1&&!ok&&d->sends.isEmpty()&&d->chosen==77&&started==1);
        p->clearPendingHotkey();p->setTaskActive(false);
    }
    // Friend-only device source exercises actual sink/finalization. Numerical
    // samples are data fixtures, not generated or played audio.
    {
        QAudioFormat fmt;fmt.setCodec("audio/pcm");fmt.setChannelCount(1);fmt.setSampleRate(16000);fmt.setSampleSize(16);
        fmt.setByteOrder(QAudioFormat::LittleEndian);fmt.setSampleType(QAudioFormat::SignedInt);
        auto test=PlatformIoFixture::create(std::make_unique<FixtureDesktop>(),fmt);
        QByteArray got;int completions=0;bool success=false;
        QObject::connect(test.get(),&PlatformIO::pcmReady,[&](const QByteArray &b){got+=b;});
        QObject::connect(test.get(),&PlatformIO::recordingStopped,[&](bool ok,const QString&){++completions;success=ok;});
        CHECK(test->configureAudio({{"extra_recording_buffer_ms",80},{"audio_feedback",true},{"mute_while_recording",true}},&err));
        CHECK(test->startRecording(QString(),{},&err));CHECK(PlatformIoFixture::feed(*test,bytes,&err));
        CHECK(test->requestStopRecording(&err));CHECK(completions==0);tick(25);
        CHECK(PlatformIoFixture::feed(*test,bytes,&err));tick(100);CHECK(completions==1&&success&&got==bytes+bytes);
        CHECK(test->startRecording(QString(),{},&err));CHECK(PlatformIoFixture::feed(*test,bytes,&err));
        CHECK(test->requestStopRecording(&err));test->cancelRecording();tick(130);CHECK(completions==1);
    }
    std::puts("Platform I/O: PCM chunking/RIFF, hotkey FSM, delay, cancellation, focus loss, clipboard ownership and retention passed (isolated offscreen).");return 0;
}