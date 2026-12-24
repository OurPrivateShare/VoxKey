#pragma once
#include <QObject>
#include <QStringList>
#include <memory>
#include <functional>
namespace vox {
struct InputTarget {
    quintptr window=0, focus=0;
    quint64 owner=0;
};
class Desktop {
public:
    using KeyEvent = std::function<void(int,bool)>;
    virtual ~Desktop() = default;
    // indices: 0 dictation, 1 enhanced, 2 cancel (only registered during an operation).
    virtual QString bind(const QStringList &keys,KeyEvent receive)=0;
    virtual QString cancelEnabled(bool enabled)=0;
    // Snapshot does not activate/focus the application, nor overwrite the
    // target of a previous pending output. Adopt only when dispatching work.
    virtual InputTarget snapshot()const=0;
    virtual void adopt(InputTarget target)=0;
    void capture(){adopt(snapshot());}
    virtual bool targetValid() const=0;
    virtual QString send(const QString &method,const QString &text)=0;
    // Optional targeted text helper; receives UTF-8 through stdin, never the command line.
    virtual bool directProgram(QString *,QStringList *) const {return false;}
    virtual QStringList typingTools() const {return {"auto"};}
    virtual bool nativeDirect() const {return false;}
    virtual QString hint() const=0;
};
std::unique_ptr<Desktop> createDesktop();
}