#pragma once
#include <QObject>
#include <QProcess>
#include <QPointer>
#include <QTimer>
// A worker stays alive only while the application is running. All requests
// are local. Cancellation kills the whole process; a killed request is never reused.
class WarmWorker final : public QObject {
    Q_OBJECT
  public:
    explicit WarmWorker(QObject *p = nullptr);
    ~WarmWorker() override;
    void run(const QString &exe, QStringList options, const QString &wav, const QByteArray &pcm,
             bool memory, quint64 token, int idleMs);
    void stop();
    bool busy() const { return active != 0; }
  signals:
    void result(quint64 token, const QString &text, const QString &language,
                const QString &languageSource, bool translated);
    void failed(quint64 token, const QString &reason);
    void progress(quint64 token, int percent);

  private:
    QPointer<QProcess> process;
    QTimer idle, loadDeadline, taskDeadline;
    QStringList identity;
    QString file;
    QByteArray payload, stdoutLines, stderrLines;
    quint64 active = 0;
    int lifetime = 0;
    bool memory = false, ready = false, sent = false;
    void submit();
    void broken(const QString &message);
    void readErr();
    void readOut();
};
