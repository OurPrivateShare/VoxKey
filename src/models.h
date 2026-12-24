#pragma once
#include <QObject>
#include <QDir>
#include <QHash>
#include <QSet>
#include <QFile>
#include <QJsonArray>
#include "portable_network.h"
#include <QJsonObject>
#include <QPointer>
#include <QNetworkReply>
#include <QSharedPointer>
#include <atomic>
#include "store.h"

class ModelLibrary final : public QObject {
    Q_OBJECT
  public:
    explicit ModelLibrary(Store *, QObject *parent = nullptr,
                          QNetworkAccessManager *transport = nullptr);
    ~ModelLibrary() override;
    QJsonArray rows() const;
    QString activeId() const;
    QString installedAux(const QString &role) const;
    QStringList detectorLanguages() const;
    QString path(const QString &id) const;
    QJsonObject entry(const QString &id) const;
    bool busy() const;
  public slots:
    void action(const QString &kind, const QString &id = {});
  signals:
    void changed();
    void message(const QString &detail);

  private:
    QSet<QString> installedNames;
    void refreshRetired();
    QHash<QString, QStringList> retiredByReplacement;
    QHash<QString, QString> variants;
    Store *db;
    QDir root;
    QJsonObject catalog;
    QJsonArray records;
    mutable QStringList lastLanguages;
    mutable bool lastTier = false, ranked = false;
    mutable QHash<QString, QStringList> badges;
    mutable QHash<QString, QString> statuses;
    mutable QStringList ordering;
    bool acceleratedAvailable = false;

  public:
    void setAccelerationAvailable(bool value) {
        if (acceleratedAvailable != value) {
            acceleratedAvailable = value;
            emit changed();
        }
    }

  private:
    VoxNetworkAccessManager net;
    QNetworkAccessManager *testTransport = nullptr;
    QPointer<QNetworkReply> current;
    QFile part;
    QString transfer;
    int percent = -1;
    bool headerOK = false;
    QString failure;
    QSharedPointer<std::atomic_bool> cancelJob;
    QString destination(const QJsonObject &e) const;
    bool safeRoot() const;
    void download(const QString &id);
    void verify(const QString &id, const QString &source, bool importing);
    void reset();
};
