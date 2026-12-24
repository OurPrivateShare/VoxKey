#pragma once
#include <QObject>
#include <QPointer>
#include <QQueue>
#include <QProcess>
#include <QTimer>
#include "audio.h"
#include "models.h"
#include "processing.h"
#include "warmworker.h"
#include "platformio.h"
#include "mainwindow.h"
class Session final : public QObject {
    Q_OBJECT
  public:
    Session(Store *, ModelLibrary *, PlatformIO *, MainWindow *, QObject *parent = nullptr);
    ~Session() override;
    bool idle() const;
    void command(const QString &action);
    void addFiles(const QStringList &);
    static QString workerPath();
    static QStringList arguments(Store *, const QString &model, const QString &input,
                                 const QString &chosenId = {}, bool liveMode = false);
    static QString tidy(Store *, QString, QString reportedLanguage = {});

  private:
    struct Task {
        QString file;
        qint64 history = 0;
        bool spoken = false;
        bool ai = false;
        QString id;
    };
    Store *db;
    ModelLibrary *models;
    PlatformIO *io;
    MainWindow *ui;
    Processor post;
    WarmWorker warm;
    QQueue<Task> queue;
    QHash<QString, Task> retryable;
    QByteArray pcm;
    bool memoryOnly = false;
    QPointer<QProcess> live;
    bool waitingLive = false;
    QByteArray liveLines, liveResult;
    void startLive();
    void stopLive();
    void onPcm(const QByteArray &block);
    void taskAction(const QString &, const QString &);
    void queueState(const Task &, const QString &, const QString &, int value = -1);
    Task current;
    QString phase = "idle", scratch, modelId, original;
    HistoryDetails details;
    QPointer<QProcess> worker;
    quint64 generation = 0;
    bool appAutostart = false;
    bool manualAfterSave = false, manualAfterSaveAi = false;
    bool yieldingFile() const;
    void yieldFile();
    QVariantMap hotkeys;
    std::shared_ptr<std::atomic_bool> stopDecode, stopText;
    void toggle(bool ai, bool focus);
    void stopRecord();
    void completeRecording(bool ok, const QString &detail);
    void cancel();
    void next();
    void prepare();
    void launch(const QString &wav, bool cpuFallback = false, bool single = false);
    void acceptTranscript(const QString &text, const QString &language, const QString &source,
                          bool translated);
    void finish(const QString &, const QString &);
    void afterSaved(const QString &, quint64, bool, QString);
    void fail(const QString &);
    void state(const QString &, const QString &, int progress = -1);
    void release();
    void refreshSettings(bool initial = false);
    void log(const QString &, const QString &level = QStringLiteral("info"));
    QString tempAudio() const;
    QVariantMap outputOptions() const;
};
