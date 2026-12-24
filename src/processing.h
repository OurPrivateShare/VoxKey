#pragma once
#include <QObject>
#include "portable_network.h"
#include <QNetworkReply>
#include <QPointer>
#include "store.h"
class Processor final : public QObject {
    Q_OBJECT
  public:
    explicit Processor(Store *, QObject *p = nullptr);
    void process(const QString &text, bool requestAi, quint64 job);
    void cancel();
    void listModels();
  signals:
    void done(quint64 job, const QString &text, const QString &warning, const QString &aiText,
              const QString &prompt, const QString &status);
    void modelsListed(const QStringList &models);
    void notice(const QString &message);

  private:
    Store *db;
    VoxNetworkAccessManager net;
    QPointer<QNetworkReply> active;
    QPointer<class QProcess> hook;
    QUrl endpoint(QString suffix) const;
    void localHook(QString text, quint64 job, QString warning = {}, QString aiText = {},
                   QString prompt = {}, QString status = QStringLiteral("none"));
    quint64 catalogRequest = 0;
    QByteArray providerStamp() const;
    void headers(QNetworkRequest &req, bool anthropic);
};