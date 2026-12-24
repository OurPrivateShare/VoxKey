#pragma once
#include <QObject>
#include <QLocalServer>
#include <QLockFile>
#include <memory>
class Bridge final : public QObject {
    Q_OBJECT
  public:
    explicit Bridge(const QString &dataDir, QObject *parent = nullptr);
    ~Bridge() override;
    int deliver(const QString &command, QString *error);
    // 1 = primary instance, 0 = command acknowledged, -1 = fault.
    int open(const QString &command, QString *error);
  signals:
    void received(const QString &action);

  private:
    QString name;
#ifdef Q_OS_LINUX
    int socketDirectory = -1;
#endif
    QLocalServer server;
    std::unique_ptr<QLockFile> owner;
};
