#include "desktop.h"
#include <QKeySequence>
#include <QTimer>
#include <QVector>
#include <array>
#include <windows.h>

namespace vox {
namespace {
struct Binding { UINT mod=0,key=0; bool down=false,registered=false; };
bool parse(const QString &s,Binding &b) {
    b={};QString n=s.trimmed();if(n.compare("escape",Qt::CaseInsensitive)==0)n="Esc";
    auto seq=QKeySequence::fromString(n,QKeySequence::PortableText);
    if(seq.count()!=1||!seq[0])return false;const int v=seq[0],k=v&~int(Qt::KeyboardModifierMask);
    if(v&Qt::ControlModifier)b.mod|=MOD_CONTROL;if(v&Qt::ShiftModifier)b.mod|=MOD_SHIFT;
    if(v&Qt::AltModifier)b.mod|=MOD_ALT;if(v&Qt::MetaModifier)b.mod|=MOD_WIN;
    if(k>=Qt::Key_A&&k<=Qt::Key_Z)b.key='A'+k-Qt::Key_A;
    else if(k>=Qt::Key_0&&k<=Qt::Key_9)b.key='0'+k-Qt::Key_0;
    else if(k>=Qt::Key_F1&&k<=Qt::Key_F24)b.key=VK_F1+k-Qt::Key_F1;
    else switch(k){case Qt::Key_Space:b.key=VK_SPACE;break;case Qt::Key_Escape:b.key=VK_ESCAPE;break;
        case Qt::Key_Return:case Qt::Key_Enter:b.key=VK_RETURN;break;case Qt::Key_Insert:b.key=VK_INSERT;break;
        case Qt::Key_Pause:b.key=VK_PAUSE;break;case Qt::Key_Tab:b.key=VK_TAB;break;
        case Qt::Key_Home:b.key=VK_HOME;break;case Qt::Key_End:b.key=VK_END;break;
        case Qt::Key_PageUp:b.key=VK_PRIOR;break;case Qt::Key_PageDown:b.key=VK_NEXT;break;
        case Qt::Key_Up:b.key=VK_UP;break;case Qt::Key_Down:b.key=VK_DOWN;break;
        case Qt::Key_Left:b.key=VK_LEFT;break;case Qt::Key_Right:b.key=VK_RIGHT;break;default:return false;}
    return true;
}
class WindowsDesktop final:public QObject,public Desktop {
    HWND message=nullptr,window=nullptr,focus=nullptr;DWORD pid=0;
    std::array<Binding,3> keys{};KeyEvent receive;QTimer releases;
    static LRESULT CALLBACK procedure(HWND hwnd,UINT msg,WPARAM w,LPARAM l){
        auto *me=reinterpret_cast<WindowsDesktop*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
        if(msg==WM_NCCREATE){auto *cs=reinterpret_cast<CREATESTRUCTW*>(l);SetWindowLongPtrW(hwnd,GWLP_USERDATA,LONG_PTR(cs->lpCreateParams));}
        if(me && msg==WM_HOTKEY && w>=1 && w<=3){
            int i=int(w)-1;auto &b=me->keys[size_t(i)];if(b.registered&&!b.down){
                b.down=true;me->releases.start();if(me->receive)me->receive(i,true);
            }return 0;
        }
        return DefWindowProcW(hwnd,msg,w,l);
    }
    bool reg(int i){auto &b=keys[size_t(i)];if(!b.key||b.registered)return true;
        b.registered=RegisterHotKey(message,i+1,b.mod|0x4000u,b.key)!=FALSE;return b.registered;}
    void unreg(int i){auto &b=keys[size_t(i)];if(b.registered)UnregisterHotKey(message,i+1);b.down=b.registered=false;}
    static HWND focused(HWND w){GUITHREADINFO t{};t.cbSize=sizeof t;const auto tid=GetWindowThreadProcessId(w,nullptr);
        return tid&&GetGUIThreadInfo(tid,&t)?t.hwndFocus:nullptr;}
public:
    WindowsDesktop(){
        WNDCLASSW wc{};wc.lpfnWndProc=&procedure;wc.hInstance=GetModuleHandleW(nullptr);wc.lpszClassName=L"VoxKey.GlobalKeys.1";
        if(RegisterClassW(&wc)||GetLastError()==ERROR_CLASS_ALREADY_EXISTS)
            message=CreateWindowExW(0,wc.lpszClassName,L"",0,0,0,0,0,HWND_MESSAGE,nullptr,wc.hInstance,this);
        releases.setInterval(16);releases.setTimerType(Qt::PreciseTimer);
        connect(&releases,&QTimer::timeout,this,[this]{
            bool any=false;for(int i=0;i<3;++i){auto &b=keys[size_t(i)];if(!b.down)continue;
                if(GetAsyncKeyState(int(b.key))&0x8000)any=true;else{b.down=false;if(receive)receive(i,false);}}
            if(!any)releases.stop();
        });
    }
    ~WindowsDesktop()override{for(int i=0;i<3;++i)unreg(i);if(message)DestroyWindow(message);}
    QString bind(const QStringList &names,KeyEvent fn)override{
        std::array<Binding,3> next{};for(int i=0;i<names.size()&&i<3;++i){
            if(!parse(names[i],next[size_t(i)]))return QObject::tr("无法识别快捷键：%1").arg(names[i]);
            for(int j=0;j<i;++j)if(next[size_t(j)].key==next[size_t(i)].key&&next[size_t(j)].mod==next[size_t(i)].mod)
                return QObject::tr("不能将同一个快捷键分配给多项操作。");
        }
        auto old=keys;for(int i=0;i<3;++i)unreg(i);keys=next;
        for(int i=0;i<names.size()&&i<3;++i)if(!message||!reg(i)){
            for(int j=0;j<3;++j)unreg(j);keys=old;
            for(int j=0;j<3;++j){const bool need=keys[size_t(j)].registered;keys[size_t(j)].registered=keys[size_t(j)].down=false;if(need)reg(j);}
            return QObject::tr("快捷键 %1 已被占用或注册失败。").arg(names[i]);
        }
        unreg(2);receive=std::move(fn);return {};
    }
    QString cancelEnabled(bool on)override{if(!on){unreg(2);return {};}return reg(2)?QString():QObject::tr("取消快捷键被其他程序占用。");}
    InputTarget snapshot()const override{
        auto w=GetForegroundWindow();DWORD p=0;if(w)GetWindowThreadProcessId(w,&p);
        if(!w||!p||p==GetCurrentProcessId())return {};
        return {reinterpret_cast<quintptr>(w),reinterpret_cast<quintptr>(focused(w)),p};
    }
    void adopt(InputTarget x)override{
        window=reinterpret_cast<HWND>(x.window);focus=reinterpret_cast<HWND>(x.focus);pid=DWORD(x.owner);
    }
    bool targetValid()const override{
        if(!window||GetForegroundWindow()!=window||!IsWindow(window))return false;
        DWORD now=0;GetWindowThreadProcessId(window,&now);return now==pid&&(!focus||focused(window)==focus);
    }
    QString send(const QString &method,const QString &text)override{
        if(!targetValid())return QObject::tr("输入焦点已改变，未向其他窗口发送文本。");
        for(int key:{VK_SHIFT,VK_CONTROL,VK_MENU,VK_LWIN,VK_RWIN})
            if(GetAsyncKeyState(key)&0x8000)return QObject::tr("请松开修饰键后粘贴；未模拟输入。");
        auto add=[](QVector<INPUT>&out,WORD key,bool up,bool unicode=false){INPUT e{};e.type=INPUT_KEYBOARD;e.ki.wVk=unicode?0:key;e.ki.wScan=unicode?key:0;
            e.ki.dwFlags=(up?KEYEVENTF_KEYUP:0)|(unicode?KEYEVENTF_UNICODE:0);out.append(e);};
        auto dispatch=[&](QVector<INPUT>&events){return targetValid()&&SendInput(UINT(events.size()),events.data(),sizeof(INPUT))==UINT(events.size());};
        QVector<INPUT> seq;
        if(method=="direct"){
            for(auto c:text){if(c==QLatin1Char('\r'))continue;bool nl=(c==QLatin1Char('\n'));
                add(seq,nl?VK_RETURN:c.unicode(),false,!nl);add(seq,nl?VK_RETURN:c.unicode(),true,!nl);
                if(seq.size()>=256){if(!dispatch(seq))return QObject::tr("目标拒绝直接输入或已切换，可能只输入了部分文字。");seq.clear();}
            }
        }else{
            QVector<WORD> chord;
            if(method=="ctrl_v")chord={VK_CONTROL,'V'};
            else if(method=="ctrl_shift_v")chord={VK_CONTROL,VK_SHIFT,'V'};
            else if(method=="shift_insert")chord={VK_SHIFT,VK_INSERT};
            else if(method=="enter")chord={VK_RETURN};else if(method=="ctrl_enter")chord={VK_CONTROL,VK_RETURN};
            else if(method=="cmd_enter")chord={VK_LWIN,VK_RETURN};else return QObject::tr("不支持的输出方式。");
            for(auto k:chord)add(seq,k,false);for(int i=chord.size();i-->0;)add(seq,chord[i],true);
        }
        return seq.isEmpty()||dispatch(seq)?QString():QObject::tr("模拟输入失败：请确认目标未以更高权限运行。");
    }
    bool nativeDirect()const override{return true;}
    QString hint()const override{return QObject::tr("Windows 原生快捷键和输入；焦点改变时只保留结果，不强行切换窗口。");}
};
}
std::unique_ptr<Desktop> createDesktop(){return std::make_unique<WindowsDesktop>();}
}