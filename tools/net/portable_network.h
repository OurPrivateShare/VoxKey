#pragma once
#include <QNetworkAccessManager>

// The Windows Qt 5.15.2 binary requires unmaintained OpenSSL 1.1.
// Use the OS certificate store and TLS stack; keep Qt Network on Linux.
class VoxNetworkAccessManager : public QNetworkAccessManager {
public:
    using QNetworkAccessManager::QNetworkAccessManager;
#ifdef Q_OS_WIN
protected:
    QNetworkReply *createRequest(Operation operation, const QNetworkRequest &request,
                                 QIODevice *outgoingData = nullptr) override;
#endif
};
