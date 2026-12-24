#pragma once
#include <QTimer>
#include <functional>
#include <utility>

namespace vox {
// One-shot user-selected recording tail. Starting while pending does not extend
// the capture window; cancellation invalidates the pending completion.
// Uses an event-loop timer even at 0 ms so no press/stop callback is reentrant.
class RecordingTail final {
public:
    RecordingTail(){
        timer.setSingleShot(true);timer.setTimerType(Qt::PreciseTimer);
        QObject::connect(&timer,&QTimer::timeout,&timer,[this]{
            auto callback=std::move(done);done={};if(callback)callback();
        });
    }
    bool pending()const{return timer.isActive();}
    void schedule(int ms,std::function<void()> callback){
        if(pending())return;
        done=std::move(callback);timer.start(qBound(0,ms,1500));
    }
    void cancel(){timer.stop();done={};}
private:
    QTimer timer;
    std::function<void()> done;
};
}