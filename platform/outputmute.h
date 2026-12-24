#pragma once
#include <QObject>
#include <QString>
#include <functional>
#include <memory>
namespace vox {
// Created only after the user opts in. All endpoint/CLI access happens off the UI thread.
class OutputMute final:public QObject{
public:
    explicit OutputMute(std::function<void(const QString&)> notice);
    ~OutputMute()override;
    void request(bool mute);
private:
    struct State;std::unique_ptr<State> d;
};
}