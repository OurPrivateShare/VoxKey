#include "processing.h"
#include <QCoreApplication>
#include <QDir>
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTimer>
#include <cstdio>
struct StoreTestAccess {
    static std::unique_ptr<Store> make(const QString &dir) {
        return std::unique_ptr<Store>(new Store(dir));
    }
};
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QTemporaryDir dir(QDir(app.applicationDirPath()).filePath("post-test-XXXXXX"));
    auto st = StoreTestAccess::make(dir.path());
    if (!st->open())
        return 2;
    Processor pp(st.get());
    QTcpServer server;
    if (!server.listen(QHostAddress::LocalHost, 0)) {
        fprintf(stderr, "Loopback TCP is unavailable on this host.\n");
        return 77;
    }
    QString path;
    QByteArray requestBody, answer;
    int count = 0;
    bool hold = false;
    QObject::connect(&server, &QTcpServer::newConnection, &app, [&] {
        while (auto *c = server.nextPendingConnection()) {
            QObject::connect(c, &QTcpSocket::readyRead, c, [&, c] {
                auto data = c->property("buffer").toByteArray() + c->readAll();
                c->setProperty("buffer", data);
                const int at = data.indexOf("\r\n\r\n");
                if (at < 0 || c->property("sent").toBool())
                    return;
                int size = 0;
                auto h = data.left(at).split('\n');
                for (const auto &line : h)
                    if (line.toLower().startsWith("content-length:"))
                        size = line.mid(15).trimmed().toInt();
                if (data.size() - at - 4 < size)
                    return;
                c->setProperty("sent", true);
                ++count;
                path = QString::fromLatin1(h.first().split(' ').value(1));
                requestBody = data.mid(at + 4, size);
                if (hold)
                    return;
                c->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: "
                         "close\r\nContent-Length: " +
                         QByteArray::number(answer.size()) + "\r\n\r\n" + answer);
                c->disconnectFromHost();
            });
            QObject::connect(c, &QTcpSocket::disconnected, c, &QObject::deleteLater);
        }
    });
    st->setValue("post_process_base_url", QString("http://127.0.0.1:%1/v1").arg(server.serverPort()));
    st->setValue("post_process_model", "local-test");
    st->setValue("post_process_api_key", "synthetic-test-value");
    const QString snapshot = "Edit the punctuation: {{text}}";
    st->setValue("post_process_prompt", snapshot);
    auto run = [&](bool ai, const QString &expected, bool warn) {
        QEventLoop loop;
        QTimer timer;
        timer.setSingleShot(true);
        QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
        bool seen = false, ok = false;
        auto c = QObject::connect(
            &pp, &Processor::done, &loop,
            [&](quint64 token, const QString &t, const QString &w, const QString &aiText,
                const QString &prompt, const QString &status) {
                seen = true;
                const bool requested = ai && st->value("post_process_enabled", false).toBool();
                ok =
                    token == 91 && t == expected && (!w.isEmpty()) == warn &&
                    prompt == (requested ? snapshot : QString()) &&
                    aiText == (requested && !warn ? expected : QString()) &&
                    status == (requested ? (warn ? QStringLiteral("failed") : QStringLiteral("applied"))
                                         : QStringLiteral("none"));
                loop.quit();
            });
        timer.start(6000);
        pp.process("synthetic sample", ai, 91);
        if (!seen)
            loop.exec();
        QObject::disconnect(c);
        return seen && ok;
    };
    if (!run(false, "synthetic sample", false) || count != 0)
        return 3;
    if (!run(true, "synthetic sample", true) || count != 0)
        return 4;
    st->setValue("post_process_enabled", true);
    answer = R"({"choices":[{"message":{"content":"edited test"}}]})";
    if (!run(true, "edited test", false) || path != "/v1/chat/completions" || count != 1 ||
        !requestBody.contains("synthetic sample"))
        return 5;
    st->setValue("post_process_format", "anthropic");
    answer = R"({"content":[{"type":"text","text":"edited two"}]})";
    if (!run(true, "edited two", false) || path != "/v1/messages" || count != 2)
        return 6;
    answer = R"({"content":[]})";
    if (!run(true, "synthetic sample", true) || count != 3)
        return 7;
    int late = 0;
    hold = true;
    auto conn = QObject::connect(&pp, &Processor::done, &app, [&] { ++late; });
    pp.process("synthetic sample", true, 92);
    QEventLoop loop;
    QTimer::singleShot(20, &pp, &Processor::cancel);
    QTimer::singleShot(160, &loop, &QEventLoop::quit);
    loop.exec();
    QObject::disconnect(conn);
    if (late)
        return 8;
    // A response for a previous profile must never fill the current provider's list.
    hold = false;
    answer = R"({"data":[{"id":"old-profile-model"}]})";
    int listed = 0, notices = 0;
    QObject::connect(&pp, &Processor::modelsListed, &app, [&](const QStringList &) { ++listed; });
    QObject::connect(&pp, &Processor::notice, &app, [&](const QString &) { ++notices; });
    pp.listModels();
    st->setValue("post_process_provider", "new-provider");
    QEventLoop stale;
    QTimer::singleShot(180, &stale, &QEventLoop::quit);
    stale.exec();
    if (listed || notices)
        return 9;
    puts("Both AI formats: snapshot, edited/blank/disabled, cancel, stale provider guarded.");
}
