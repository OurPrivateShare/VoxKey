// Integration only: this target is never installed. The physical audio input,
// native foreground editor and global keyboard are all replaced, not the ASR.
#include "session.h"
#include "desktop.h"
#include "platform_fixture.h"
#include <QApplication>
#include <QAudioFormat>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QThread>
#include <QTcpServer>
#include <QTcpSocket>
#include <QtEndian>
#include <cstdio>
#include <functional>
class IsolatedEditor final : public vox::Desktop {
  public:
    KeyEvent key;
    vox::InputTarget live{101, 151, 37}, target;
    QString pending;
    QStringList received;
    QString bind(const QStringList &, KeyEvent h) override {
        key = std::move(h);
        return {};
    }
    QString cancelEnabled(bool) override { return {}; }
    vox::InputTarget snapshot() const override { return live; }
    void adopt(vox::InputTarget s) override { target = s; }
    bool targetValid() const override {
        return live.focus == target.focus && live.window == target.window && live.owner == target.owner;
    }
    QString send(const QString &method, const QString &text) override {
        if (method != "direct" || !targetValid())
            return "not our synthetic editor";
        pending += text;
        return {};
    }
    bool nativeDirect() const override { return true; }
    QString hint() const override { return {}; }
};
static void pump(int ms) {
    QElapsedTimer t;
    t.start();
    do {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        QThread::msleep(3);
    } while (t.elapsed() < ms);
}
static bool until(std::function<bool()> f, int ms = 150000) {
    QElapsedTimer t;
    t.start();
    while (!f() && t.elapsed() < ms)
        pump(12);
    return f();
}
static QByteArray samples(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly) || f.size() > 8 * 1024 * 1024)
        return {};
    const auto w = f.readAll();
    if (w.left(4) != "RIFF" || w.mid(8, 4) != "WAVE")
        return {};
    bool valid = false;
    for (int i = 12; i + 8 <= w.size();) {
        auto size = qFromLittleEndian<quint32>(reinterpret_cast<const uchar *>(w.constData() + i + 4));
        if (size > quint32(w.size() - i - 8))
            return {};
        const auto h = w.mid(i, 4);
        auto data = w.mid(i + 8, int(size));
        if (h == "fmt " && size >= 16)
            valid =
                qFromLittleEndian<quint16>(reinterpret_cast<const uchar *>(data.constData())) == 1 &&
                qFromLittleEndian<quint16>(reinterpret_cast<const uchar *>(data.constData() + 2)) ==
                    1 &&
                qFromLittleEndian<quint32>(reinterpret_cast<const uchar *>(data.constData() + 4)) ==
                    16000 &&
                qFromLittleEndian<quint16>(reinterpret_cast<const uchar *>(data.constData() + 14)) ==
                    16;
        if (h == "data" && valid)
            return data;
        i += 8 + int(size) + int(size % 2);
    }
    return {};
}
#define EXPECT(expr)                                                                                   \
    do {                                                                                               \
        if (!(expr)) {                                                                                 \
            std::fprintf(stderr, "dictation fixture failed at %d: %s\n", __LINE__, #expr);             \
            return 1;                                                                                  \
        }                                                                                              \
    } while (false)
int main(int argc, char **argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    app.setProperty("voxkeyNoTray", true);
    if (argc != 5 || app.platformName() != "offscreen")
        return 64;
    const QDir root(app.applicationDirPath());
    const auto path = app.arguments().at(2), lang = app.arguments().at(3), word = app.arguments().at(4);
    if (!QFileInfo(root.filePath(".voxkey-isolated-test")).isFile() ||
        QFileInfo::exists(root.filePath("Data/voxkey.db")))
        return 65;
    auto pcm = samples(path);
    EXPECT(!pcm.isEmpty());
    Store db;
    EXPECT(db.open());
    EXPECT(db.setHistoryLimit(0));
    EXPECT(db.setValues({{"paste_method", "direct"},
                         {"clipboard_handling", "dont_modify"},
                         {"hold_threshold_ms", 300},
                         {"extra_recording_buffer_ms", 50},
                         {"paste_delay_ms", 1},
                         {"paste_delay_after_ms", 5},
                         {"keyboard_implementation", "native"},
                         {"shortcut_activation", "toggle"},
                         {"start_hidden", true},
                         {"show_tray_icon", false},
                         {"always_on_microphone", false},
                         {"audio_feedback", false},
                         {"auto_submit", false},
                         {"selected_language", lang},
                         {"vad_enabled", false},
                         {"overlay_style", "none"},
                         {"model_unload_timeout", "min5"},
                         {"transcribe_backend", "cpu"},
                         {"post_process_enabled", false},{"log_level","debug"}}));
    const QString model = app.arguments()[1];
    ModelLibrary models(&db);
    models.action("select", model);
    EXPECT(models.activeId() == model);
    QAudioFormat fmt;
    fmt.setCodec("audio/pcm");
    fmt.setSampleRate(16000);
    fmt.setChannelCount(1);
    fmt.setSampleSize(16);
    fmt.setSampleType(QAudioFormat::SignedInt);
    fmt.setByteOrder(QAudioFormat::LittleEndian);
    auto dev = std::make_unique<IsolatedEditor>();
    auto *desk = dev.get();
    auto platform = PlatformIoFixture::create(std::move(dev), fmt);
    MainWindow ui(&db);
    Session s(&db, &models, platform.get(), &ui);
    EXPECT(bool(desk->key));
    int pcmBlocks = 0; int starts=0,stops=0;
    QObject::connect(platform.get(),&PlatformIO::startRequested,&app,[&](bool){++starts;});
    QObject::connect(platform.get(),&PlatformIO::stopRequested,&app,[&]{++stops;});
    QObject::connect(platform.get(),&PlatformIO::failure,&app,[](const QString& reason){std::fprintf(stderr,"platform error: %s\n",qPrintable(reason));});
    QObject::connect(platform.get(), &PlatformIO::outputFinished, &app, [&](bool ok, const QString &) {
        if (ok)
            desk->received << desk->pending;
        desk->pending.clear();
    });
    QObject::connect(platform.get(), &PlatformIO::pcmReady, &app, [&](const QByteArray &b) {
        if (!b.isEmpty())
            ++pcmBlocks;
    });
    auto click = [&](int id) {
        desk->key(id, true);
        pump(40);
        desk->key(id, false);
        pump(65);
    };
    auto feed = [&] {
        QString error;
        for (int i = 0; i < pcm.size(); i += 4096)
            if (!PlatformIoFixture::feed(*platform, pcm.mid(i, 4096), &error)){
                QFile log(root.filePath("Data/logs/voxkey.log"));log.open(QIODevice::ReadOnly);
                std::fprintf(stderr,"isolated-sample state starts=%d stops=%d idle=%d model=%s pcm=%d error=%s log=%s\n",starts,stops,int(s.idle()),qPrintable(models.activeId()),i,qPrintable(error),log.readAll().right(2500).constData());
                return false;
            }
        return true;
    };
    // A file is already decoding; an intentional hotkey must preempt that
    // retryable work, capture once, then allow the imported task to resume.
    s.addFiles({path});
    click(0);
    EXPECT(feed());
    click(0);
    EXPECT(until([&] { return !desk->received.isEmpty(); }));
    EXPECT(desk->received.size() == 1 && desk->received.first().contains(word, Qt::CaseInsensitive) &&
           pcmBlocks > 0);
    EXPECT(until([&] { return s.idle() && db.history().size() == 1; }));
    auto imported = db.historyEntry(db.history().first().id);
    EXPECT(imported.isFile && imported.rawText == desk->received.first() &&
           QFileInfo(imported.audioPath).isFile());
    EXPECT(
        QFileInfo(imported.audioPath).absoluteDir().entryList(QDir::Files | QDir::NoDotAndDotDot).size() ==
        1);
    EXPECT(QDir(root.filePath("Data/temp")).entryList({"*.wav"}, QDir::Files).isEmpty());
    // Enable a loopback-only provider with synthetic text; no API key. Some
    // cloud sandboxes forbid bind(2), leaving the remainder to Windows tests.
    QTcpServer http;
    if (!http.listen(QHostAddress::LocalHost, 0)) {
        std::puts("real local dictation: priority/once/history0 passed; loopback unavailable");
        return 77;
    }
    const QString prompt = "Fixture punctuation: {{text}}", edited = "Local fixture edit";
    int sent = 0;
    bool bodyOk = false;
    QObject::connect(&http, &QTcpServer::newConnection, &app, [&] {
        while (auto *socket = http.nextPendingConnection()) {
            QObject::connect(socket, &QTcpSocket::readyRead, socket, [&, socket] {
                QByteArray data = socket->property("buffer").toByteArray() + socket->readAll();
                socket->setProperty("buffer", data);
                if (socket->property("done").toBool())
                    return;
                auto at = data.indexOf("\r\n\r\n");
                if (at < 0)
                    return;
                auto headers = data.left(at).split('\n');
                int size = -1;
                for (auto l : headers)
                    if (l.toLower().startsWith("content-length:"))
                        size = l.mid(15).trimmed().toInt();
                if (size < 0 || data.size() < at + 4 + size)
                    return;
                socket->setProperty("done", true);
                ++sent;
                auto message = QJsonDocument::fromJson(data.mid(at + 4, size))
                                   .object()["messages"]
                                   .toArray()
                                   .first()
                                   .toObject()["content"]
                                   .toString();
                bodyOk = message.contains(word, Qt::CaseInsensitive) && !message.contains("{{text}}");
                const auto b =
                    QByteArray("{\"choices\":[{\"message\":{\"content\":\"Local fixture edit\"}}]}");
                socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: "
                              "close\r\nContent-Length: " +
                              QByteArray::number(b.size()) + "\r\n\r\n" + b);
                socket->disconnectFromHost();
            });
            QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        }
    });
    EXPECT(db.setHistoryLimit(5));
    EXPECT(db.setValues(
        {{"post_process_enabled", true},
         {"post_process_format", "openai"},
         {"post_process_base_url", QString("http://127.0.0.1:%1/v1").arg(http.serverPort())},
         {"post_process_model", "fixture"},
         {"post_process_prompt", prompt}}));
    click(1);
    EXPECT(feed());
    click(1);
    EXPECT(until([&] { return s.idle() && desk->received.size() == 2 && db.history().size() == 2; }));
    auto h = db.historyEntry(db.history().first().id);
    EXPECT(sent == 1 && bodyOk && h.postRequested && h.postStatus == "applied" &&
           h.rawText.contains(word, Qt::CaseInsensitive) && h.processedText == edited &&
           h.text == edited && desk->received.last() == edited && h.postPrompt == prompt &&
           h.language == lang && h.languageSource == "selected" && !h.translated &&
           QFileInfo::exists(h.audioPath));
    // No output to a changed focus. Text remains recoverable in local history.
    click(0);
    EXPECT(feed());
    click(0);
    desk->live.focus = 777;
    EXPECT(until([&] { return s.idle() && db.history().size() == 3; }));
    EXPECT(desk->received.size() == 2 && sent == 1);
    click(0);
    EXPECT(feed());
    click(2);
    pump(350);
    EXPECT(s.idle() && desk->received.size() == 2 && db.history().size() == 3 && sent == 1);
    std::puts("real ASR: file priority, once-only target, memory-only history zero, original + AI + "
              "prompt, focus change, cancellation passed");
    return 0;
}
