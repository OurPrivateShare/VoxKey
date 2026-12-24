#pragma once
// Test fixture only. Not an app CLI/environment feature and no OS device input.
// Tests must create an isolated QGuiApplication (QT_QPA_PLATFORM=offscreen)
// and inject a Desktop which never touches the user's desktop or clipboard.
#include "platformio.h"
#include "desktop.h"
#include <QAudioFormat>

struct PlatformIoFixture {
    static std::unique_ptr<PlatformIO> create(std::unique_ptr<vox::Desktop> desktop,
                                             QObject *parent=nullptr) {
        return std::unique_ptr<PlatformIO>(new PlatformIO(std::move(desktop),parent));
    }
    static std::unique_ptr<PlatformIO> create(std::unique_ptr<vox::Desktop> desktop,
                                             const QAudioFormat &format,QObject *parent=nullptr) {
        auto io=create(std::move(desktop),parent);io->setFixtureInput(format);return io;
    }
    static bool feed(PlatformIO &io,const QByteArray &bytes,QString *error=nullptr){
        return io.feedFixture(bytes,error);
    }
};