#include "models.h"
#include <QCoreApplication>
#include <QEventLoop>
#include <QTemporaryDir>
#include <QTimer>
#include <cstring>
#include <cstdio>
struct StoreTestAccess {
    static std::unique_ptr<Store> make(const QString &s) {
        return std::unique_ptr<Store>(new Store(s));
    }
};
class FixtureReply final : public QNetworkReply {
    QByteArray bytes;
    qint64 pos = 0;

  public:
    FixtureReply(QByteArray data, qint64 offset, qint64 total, const QNetworkRequest &req, QObject *p)
        : QNetworkReply(p), bytes(std::move(data)) {
        setRequest(req);
        setUrl(req.url());
        setAttribute(QNetworkRequest::HttpStatusCodeAttribute, offset ? 206 : 200);
        if (offset)
            setRawHeader("Content-Range", "bytes " + QByteArray::number(offset) + "-" +
                                              QByteArray::number(total - 1) + "/" +
                                              QByteArray::number(total));
        open(QIODevice::ReadOnly | QIODevice::Unbuffered);
        QTimer::singleShot(1, this, [this] {
            if (isFinished())
                return;
            emit readyRead();
            if (!isFinished()) {
                setFinished(true);
                emit finished();
            }
        });
    }
    void abort() override {
        if (!isFinished()) {
            setError(OperationCanceledError, "cancelled");
            setFinished(true);
            emit finished();
        }
    }
    qint64 bytesAvailable() const override { return bytes.size() - pos + QIODevice::bytesAvailable(); }

  protected:
    qint64 readData(char *out, qint64 max) override {
        qint64 n = qMin<qint64>(max, bytes.size() - pos);
        if (!n)
            return -1;
        memcpy(out, bytes.constData() + pos, size_t(n));
        pos += n;
        return n;
    }
};
class FixtureNet final : public QNetworkAccessManager {
  public:
    QByteArray source, range;
    bool invalid = false;

  protected:
    QNetworkReply *createRequest(Operation, const QNetworkRequest &r, QIODevice *) override {
        range = r.rawHeader("Range");
        qint64 p = 0;
        if (range.startsWith("bytes="))
            p = range.mid(6).split('-').first().toLongLong();
        auto chunk = source.mid(int(p));
        if (invalid && chunk.size() > 8)
            chunk[8] = char(chunk.at(8) ^ 0x20);
        return new FixtureReply(chunk, p, source.size(), r, this);
    }
};
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    if (argc != 2)
        return 64;
    QFile src(app.arguments().at(1));
    if (!src.open(QIODevice::ReadOnly))
        return 2;
    QTemporaryDir dir(QDir(app.applicationDirPath()).filePath("model-test-XXXXXX"));
    auto db = StoreTestAccess::make(dir.path());
    if (!db->open())
        return 3;
    FixtureNet fixture;
    fixture.source = src.readAll();
    if (fixture.source.size() != 1241056)
        return 4;
    ModelLibrary m(db.get(), nullptr, &fixture);
    const QString id = "silero-vad-v6.2";
    auto filename = QDir(db->dataDir()).filePath("models/silero-vad-v6.2-F32.gguf");
    QFile partial(filename + ".part");
    if (!partial.open(QIODevice::WriteOnly) || partial.write(fixture.source.left(113)) != 113)
        return 5;
    partial.close();
    auto start = [&] {
        QEventLoop loop;
        QTimer timer;
        timer.setSingleShot(true);
        QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
        auto signal =
            QObject::connect(&m, &ModelLibrary::message, &loop, [&](const QString &) { loop.quit(); });
        timer.start(7000);
        m.action("download", id);
        if (m.busy())
            loop.exec();
        QObject::disconnect(signal);
        return !m.busy();
    };
    auto read = [&] {
        QFile f(filename);
        if (!f.open(QIODevice::ReadOnly))
            return QByteArray();
        return f.readAll();
    };
    if (!start() || fixture.range != "bytes=113-" || read() != fixture.source)
        return 6;
    fixture.invalid = true;
    if (!start() || read() != fixture.source || QFileInfo::exists(filename + ".part"))
        return 7;
    m.action("select", id);
    if (!m.activeId().isEmpty())
        return 8;
    QFile old(filename);
    if (!old.open(QIODevice::WriteOnly | QIODevice::Truncate) || old.write("old") != 3)
        return 9;
    old.close();
    bool marked = false;
    for (const auto &item : m.rows()) {
        if (item.toObject()["id"] == id)
            marked = item.toObject()["outdated"].toBool();
    }
    if (!marked)
        return 10;
    fixture.invalid = false;
    if (!start() || read() != fixture.source)
        return 11;
    puts("Range resume, SHA mismatch with previous intact, outdated and atomic replacement passed.");
}
