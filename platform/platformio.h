#pragma once
#include <QObject>
#include <QStringList>
#include <QVariantMap>
#include <memory>

namespace vox { class Desktop; }
class QAudioFormat;
class PlatformIO final : public QObject {
    Q_OBJECT
public:
    explicit PlatformIO(QObject *parent = nullptr);
    ~PlatformIO() override;
    QStringList inputDevices() const;
    QStringList outputDevices() const;
    QStringList typingTools() const;
    bool configureAudio(const QVariantMap &options, QString *error = nullptr);
    bool configureHotkeys(const QVariantMap &options, QString *error = nullptr);
    // Empty path: stream PCM only; create no audio file, including temporary files.
    bool startRecording(const QString &absoluteWavPath, const QString &deviceName = {}, QString *error = nullptr);
    // Immediate synchronous flush for low-level callers. UI/controller uses the
    // cancellable asynchronous request to honor the explicit recording tail.
    bool stopRecording(QString *error = nullptr);
    bool requestStopRecording(QString *error = nullptr);
    void cancelRecording();
    void captureTarget();
    void setTaskActive(bool active);
    // Only a safely restartable file task can opt in to immediate hotkey yield.
    void setFileMayYield(bool enabled);
    // True if a queued hotkey has priority over the file queue (including the
    // short release-grace window). If idle, dispatches the remembered trigger.
    bool drainPendingHotkey();
    void clearPendingHotkey();
    bool outputText(const QString &text, const QVariantMap &options, QString *error = nullptr);
    void cancelPendingOutput();
    QString platformHint() const;
    bool setAutostart(bool enabled, QString *error = nullptr);
signals:
    void startRequested(bool postprocess);
    void stopRequested();
    void recordingStopped(bool success,const QString &detail);
    void cancelRequested();
    void hotkeyPendingChanged(bool pending);
    void notice(const QString &message);
    void failure(const QString &message);
    void levelChanged(float level);
    void pcmReady(const QByteArray &pcm16le);
    void outputFinished(bool success, const QString &detail);
private:
    friend struct PlatformIoFixture;
    explicit PlatformIO(std::unique_ptr<vox::Desktop> desktop, QObject *parent);
    void setFixtureInput(const QAudioFormat &format);
    bool feedFixture(const QByteArray &bytes,QString *error);
    bool ensureInput(const QString &device,QString *error);
    void drainInput(); void releaseInput(); void closeInput(); void feedback(bool start);
    void onHotkey(int id,bool pressed);
    void finishHotkeyRelease();
    void dispatchHotkey();
    void resetActiveHotkey();
    void deferHotkeyDrain();
    struct Private;
    std::unique_ptr<Private> d;
};