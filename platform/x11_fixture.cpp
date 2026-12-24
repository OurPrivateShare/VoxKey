#include "platformio.h"
#include <QApplication>
#include <QClipboard>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QKeySequence>
#include <QLibrary>
#include <QLineEdit>
#include <QProcess>
#include <QRegularExpression>
#include <QThread>
#include <QTimer>
#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <cstdio>
#include <functional>
namespace {
bool isolated(){
    bool ok=false;auto owner=qEnvironmentVariableIntValue("VOXKEY_X11_TEST_OWNER",&ok);if(!ok||owner<2)return false;
    auto m=QRegularExpression("^:([0-9]+)(?:\\.0)?$").match(QString::fromLatin1(qgetenv("DISPLAY")));if(!m.hasMatch())return false;
    QFile lock("/tmp/.X"+m.captured(1)+"-lock");if(!lock.open(QIODevice::ReadOnly))return false;
    const auto pid=lock.readAll().trimmed().toInt(&ok);if(!ok||pid<2)return false;
    const auto base=QString("/proc/%1/").arg(pid);if(QFileInfo(QFileInfo(base+"exe").symLinkTarget()).fileName()!="Xvfb")return false;
    QFile status(base+"status");if(!status.open(QIODevice::ReadOnly))return false;
    const auto rows=status.readAll().split('\n');for(auto r:rows)if(r.startsWith("PPid:"))return r.mid(5).trimmed().toInt()==owner;
    return false;
}
bool wait(const std::function<bool()> &test,int max=4000){
    QElapsedTimer elapsed;elapsed.start();while(elapsed.elapsed()<max){
        QCoreApplication::processEvents(QEventLoop::AllEvents,20);if(test())return true;QThread::msleep(4);
    }return test();
}
struct DisplayGuard{Display *d=nullptr;~DisplayGuard(){if(d)XCloseDisplay(d);}};
struct ProcessGuard{QProcess child;~ProcessGuard(){if(child.state()!=QProcess::NotRunning){child.terminate();if(!child.waitForFinished(500)){child.kill();child.waitForFinished(500);}}}};
}
#define VERIFY(c) do{if(!(c)){std::fprintf(stderr,"FAIL X11 fixture line %d: %s\n",__LINE__,#c);return 1;}}while (false)
int main(int argc,char**argv){
    if(!isolated()){std::fprintf(stderr,"Refusing to access a non-test display; run the opt-in CTest wrapper.\n");return 77;}
    QApplication app(argc,argv);DisplayGuard connection{XOpenDisplay(nullptr)};VERIFY(connection.d);
    if(app.arguments().contains("--target")){
        QLineEdit editor;editor.setWindowTitle("VoxKey isolated fixture");editor.resize(300,70);editor.show();
        QObject::connect(&editor,&QLineEdit::textChanged,[&](const QString &s){auto hex=s.toUtf8().toHex();std::printf("TEXT:%s\n",hex.constData());std::fflush(stdout);});
        QTimer::singleShot(50,&editor,[&]{
            XSetInputFocus(connection.d,Window(editor.winId()),RevertToParent,CurrentTime);XSync(connection.d,False);
            std::puts("READY");std::fflush(stdout);
        });return app.exec();
    }
    QLibrary xtst("Xtst",6);using Fake=int(*)(Display*,unsigned int,int,unsigned long);
    auto fake=reinterpret_cast<Fake>(xtst.resolve("XTestFakeKeyEvent"));VERIFY(fake);
    ProcessGuard remote;remote.child.start(QCoreApplication::applicationFilePath(),{"--target"});VERIFY(remote.child.waitForStarted(2000));
    QByteArray childLog;auto read=[&]{childLog+=remote.child.readAllStandardOutput();};
    VERIFY(wait([&]{read();return childLog.contains("READY");}));
    auto sendKey=[&](KeySym sym,bool down){auto key=XKeysymToKeycode(connection.d,sym);return key&&fake(connection.d,key,down?True:False,0);};
    PlatformIO io;int begin=0,end=0,finish=0;bool success=false;
    QObject::connect(&io,&PlatformIO::startRequested,[&](bool post){if(!post)++begin;});
    QObject::connect(&io,&PlatformIO::stopRequested,[&]{++end;});
    QObject::connect(&io,&PlatformIO::outputFinished,[&](bool b,const QString &){success=b;++finish;});
    QString issue;QVariantMap shortcuts{{"shortcut_activation","push_to_talk"}};
    VERIFY(io.configureHotkeys(shortcuts,&issue));
    {PlatformIO second;VERIFY(!second.configureHotkeys(shortcuts,&issue));VERIFY(!issue.isEmpty());}
    VERIFY(sendKey(XK_Control_L,true)&&sendKey(XK_Alt_L,true)&&sendKey(XK_space,true));XSync(connection.d,False);
    VERIFY(wait([&]{return begin==1;}));
    VERIFY(sendKey(XK_space,false)&&sendKey(XK_Alt_L,false)&&sendKey(XK_Control_L,false));XSync(connection.d,False);
    VERIFY(wait([&]{return end==1;}));
    const QString words=QString::fromUtf8("本地转写 · VoxKey");auto *cb=app.clipboard();cb->setText("fixture-before");
    QVariantMap opts{{"paste_method","ctrl_v"},{"paste_delay_ms",20},{"paste_delay_after_ms",160}};
    VERIFY(io.outputText(words,opts,&issue));
    VERIFY(wait([&]{read();return finish==1&&childLog.contains("TEXT:"+words.toUtf8().toHex());}));
    VERIFY(success&&cb->text()=="fixture-before");VERIFY(childLog.count("TEXT:")==1);
    opts["paste_delay_ms"]=100;
    VERIFY(io.outputText("do-not-type",opts,&issue));XSetInputFocus(connection.d,PointerRoot,RevertToPointerRoot,CurrentTime);XSync(connection.d,False);
    VERIFY(wait([&]{return finish==2;}));read();VERIFY(!success&&childLog.count("TEXT:")==1&&cb->text()=="fixture-before");
    std::puts("Private Xvfb: real XGrabKey collision/press/release, cross-process UTF-8 paste exactly once, ownership-safe restoration, changed focus blocks output.");return 0;
}