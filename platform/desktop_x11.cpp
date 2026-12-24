#include "desktop.h"
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QKeySequence>
#include <QLibrary>
#include <QSocketNotifier>
#include <QStandardPaths>
#include <QVector>
#include <QWindow>
#include <array>
#include <algorithm>
#ifdef VOX_HAS_X11
#include <X11/Xlib.h>
#include <X11/XKBlib.h>
#include <X11/keysym.h>
#endif
namespace vox {
namespace {
class Unavailable final:public Desktop {
public:
    QString hint()const override{return QObject::tr("当前会话不允许直接读取焦点或全局按键。请在桌面键盘设置中将快捷键绑定到 VoxKey 的命令；识别结果可复制后手动粘贴。");}
    QString bind(const QStringList &a,KeyEvent)override{return a.isEmpty()?QString():hint();}
    QString cancelEnabled(bool)override{return {};}
    InputTarget snapshot()const override{return {};}
    void adopt(InputTarget)override{}
    bool targetValid()const override{return false;}
    QString send(const QString &,const QString &)override{return hint();}
};
#ifdef VOX_HAS_X11
struct Binding {KeyCode key=0;unsigned mod=0;bool active=false,down=false;};
int *trapError=nullptr;
int onError(Display*,XErrorEvent *e){if(trapError)*trapError=e->error_code;return 0;}
class XDesktop final:public QObject,public Desktop{
    Display *display=nullptr;Window root=0,focus=0;std::array<Binding,3> keys{};KeyEvent receive;
    QLibrary xtst{"Xtst",6};std::unique_ptr<QSocketNotifier> notifier;
    using FakeKey=int (*)(Display*,unsigned int,int,unsigned long);FakeKey fake=nullptr;
    QVector<unsigned> lockMasks{0,LockMask};
    static KeySym symbol(int k){
        if(k>=Qt::Key_A&&k<=Qt::Key_Z)return XK_A+k-Qt::Key_A;
        if(k>=Qt::Key_0&&k<=Qt::Key_9)return XK_0+k-Qt::Key_0;
        if(k>=Qt::Key_F1&&k<=Qt::Key_F24)return XK_F1+k-Qt::Key_F1;
        switch(k){case Qt::Key_Space:return XK_space;case Qt::Key_Escape:return XK_Escape;
         case Qt::Key_Return:case Qt::Key_Enter:return XK_Return;case Qt::Key_Tab:return XK_Tab;
         case Qt::Key_Insert:return XK_Insert;case Qt::Key_Pause:return XK_Pause;case Qt::Key_Home:return XK_Home;
         case Qt::Key_End:return XK_End;case Qt::Key_PageUp:return XK_Page_Up;case Qt::Key_PageDown:return XK_Page_Down;
         case Qt::Key_Left:return XK_Left;case Qt::Key_Right:return XK_Right;case Qt::Key_Up:return XK_Up;
         case Qt::Key_Down:return XK_Down;default:return NoSymbol;}
    }
    bool parse(QString n,Binding &b){if(n.compare("escape",Qt::CaseInsensitive)==0)n="Esc";
        auto s=QKeySequence::fromString(n,QKeySequence::PortableText);if(s.count()!=1||!s[0])return false;
        int k=s[0];b.key=XKeysymToKeycode(display,symbol(k&~int(Qt::KeyboardModifierMask)));
        b.mod=(k&Qt::ShiftModifier?ShiftMask:0)|(k&Qt::AltModifier?Mod1Mask:0)|
              (k&Qt::ControlModifier?ControlMask:0)|(k&Qt::MetaModifier?Mod4Mask:0);return b.key!=0;
    }
    void ungrab(Binding &b){if(b.active)for(auto l:lockMasks)XUngrabKey(display,b.key,b.mod|l,root);b.active=b.down=false;}
    bool grab(Binding &b){if(b.active||!b.key)return true;
        XSync(display,False);int err=0;trapError=&err;auto previous=XSetErrorHandler(onError);
        for(auto l:lockMasks)XGrabKey(display,b.key,b.mod|l,root,False,GrabModeAsync,GrabModeAsync);
        XSync(display,False);XSetErrorHandler(previous);trapError=nullptr;b.active=true;
        if(err){ungrab(b);XSync(display,False);return false;}return true;
    }
    Window current()const{Window x=0;int revert=0;XGetInputFocus(display,&x,&revert);return x==PointerRoot?0:x;}
public:
    explicit XDesktop(Display *d):display(d),root(DefaultRootWindow(d)){
        if(auto *mods=XGetModifierMapping(d)){
            auto num=XKeysymToKeycode(d,XK_Num_Lock);auto scroll=XKeysymToKeycode(d,XK_Scroll_Lock);
            for(int m=0;m<8;++m)for(int j=0;j<mods->max_keypermod;++j){
                auto key=mods->modifiermap[m*mods->max_keypermod+j];
                if(key&&(key==num||key==scroll)){const auto prev=lockMasks;for(auto a:prev)
                    if(!lockMasks.contains(a|(1u<<m)))lockMasks.append(a|(1u<<m));}
            }
            XFreeModifiermap(mods);
        }
        Bool supported=False;XkbSetDetectableAutoRepeat(d,True,&supported);
        fake=reinterpret_cast<FakeKey>(xtst.resolve("XTestFakeKeyEvent"));
        notifier=std::make_unique<QSocketNotifier>(ConnectionNumber(d),QSocketNotifier::Read);
        connect(notifier.get(),&QSocketNotifier::activated,this,[this]{while(XPending(display)){
            XEvent e;XNextEvent(display,&e);if(e.type!=KeyPress&&e.type!=KeyRelease)continue;
            if(e.type==KeyRelease && XPending(display)){XEvent next;XPeekEvent(display,&next);
                if(next.type==KeyPress&&next.xkey.time==e.xkey.time&&next.xkey.keycode==e.xkey.keycode)continue;}
            unsigned mod=e.xkey.state;for(auto m:lockMasks)mod&=~m;
            for(int i=0;i<3;++i){auto &b=keys[size_t(i)];
                if(!b.active||b.key!=e.xkey.keycode)continue;
                if(e.type==KeyPress&&!b.down&&mod==b.mod){b.down=true;if(receive)receive(i,true);break;}
                if(e.type==KeyRelease&&b.down){b.down=false;if(receive)receive(i,false);break;}
            }
        }});
    }
    ~XDesktop()override{notifier.reset();XCloseDisplay(display);}
    QString bind(const QStringList &a,KeyEvent f)override{
        std::array<Binding,3> next{};for(int i=0;i<a.size()&&i<3;++i){
            if(!parse(a[i],next[size_t(i)]))return QObject::tr("无法识别快捷键：%1").arg(a[i]);
            for(int j=0;j<i;++j)if(next[size_t(j)].mod==next[size_t(i)].mod&&next[size_t(j)].key==next[size_t(i)].key)
                return QObject::tr("不能重复分配快捷键。");
        }
        auto old=keys;for(auto &b:keys)ungrab(b);keys=next;
        for(int i=0;i<a.size()&&i<3;++i)if(!grab(keys[size_t(i)])){
            for(auto &b:keys)ungrab(b);keys=old;for(auto &b:keys){auto prev=b.active;b.active=b.down=false;if(prev)grab(b);}
            return QObject::tr("快捷键 %1 已被占用。").arg(a[i]);
        }
        ungrab(keys[2]);XFlush(display);receive=std::move(f);return {};
    }
    QString cancelEnabled(bool enabled)override{
        if(enabled)return grab(keys[2])?QString():QObject::tr("取消快捷键被占用。");ungrab(keys[2]);XFlush(display);return {};
    }
    InputTarget snapshot()const override{return QGuiApplication::focusWindow()?InputTarget{}:InputTarget{quintptr(current()),0,0};}
    void adopt(InputTarget target)override{focus=Window(target.window);}
    bool targetValid()const override{return focus&&focus==current()&&!QGuiApplication::focusWindow();}
    QString send(const QString &method,const QString &)override{
        if(!targetValid())return QObject::tr("输入目标已改变，未模拟按键。");
        if(!fake)return QObject::tr("当前系统没有可用的 XTest 输入扩展。");
        QVector<KeySym> chord;
        if(method=="ctrl_v")chord={XK_Control_L,XK_v};else if(method=="shift_insert")chord={XK_Shift_L,XK_Insert};
        else if(method=="ctrl_shift_v")chord={XK_Control_L,XK_Shift_L,XK_v};
        else if(method=="enter")chord={XK_Return};else if(method=="ctrl_enter")chord={XK_Control_L,XK_Return};
        else if(method=="cmd_enter")chord={XK_Super_L,XK_Return};else return QObject::tr("此会话不支持直接输入 Unicode，请使用粘贴快捷键。");
        XkbStateRec state{};if(XkbGetState(display,XkbUseCoreKbd,&state)!=Success||
            (state.mods&(ShiftMask|ControlMask|Mod1Mask|Mod4Mask)))return QObject::tr("修饰键仍按下，未模拟输入。");
        QVector<KeyCode> codes,pressed;for(auto sym:chord){auto code=XKeysymToKeycode(display,sym);if(!code)return QObject::tr("当前键盘布局缺少目标按键。");codes+=code;}
        if(!targetValid())return QObject::tr("输入目标已改变。");
        bool ok=true;for(auto code:codes){if(!fake(display,code,True,0)){ok=false;break;}pressed+=code;}
        for(int i=pressed.size();i-->0;)if(!fake(display,pressed[i],False,0))ok=false;XSync(display,False);
        return ok?QString():QObject::tr("X11 输入失败。");
    }
    QString xdotoolExecutable()const{
        const QString app=QFileInfo(QCoreApplication::applicationDirPath()).canonicalFilePath();
        const QString candidate=QDir(app).filePath("libexec/xdotool");
        QFileInfo portable(candidate);
        if(!app.isEmpty()&&portable.isFile()&&portable.isExecutable()&&!portable.isSymLink()&&portable.canonicalFilePath()==candidate)
            return candidate;
        return QStandardPaths::findExecutable("xdotool");
    }
    QStringList typingTools()const override{
        QStringList tools{"auto"};if(!xdotoolExecutable().isEmpty())tools<<"xdotool";return tools;
    }
    bool directProgram(QString *program,QStringList *args)const override{
        if(!targetValid())return false;
        *program=xdotoolExecutable();if(program->isEmpty())return false;
        *args=QStringList{"type","--window",QString::number(focus),"--delay","1","--file","-"};return true;
    }
    QString hint()const override{return QObject::tr("X11 原生快捷键；粘贴使用 XTest。直接 Unicode 输入需明确选择可用的 xdotool 及接收定向输入的目标程序。");}
};
#endif
}
std::unique_ptr<Desktop> createDesktop(){
#ifdef VOX_HAS_X11
    if(QGuiApplication::platformName()=="xcb"&&qgetenv("XDG_SESSION_TYPE").toLower()!="wayland")
        if(auto *d=XOpenDisplay(nullptr))return std::make_unique<XDesktop>(d);
#endif
    return std::make_unique<Unavailable>();
}
}