#include "audio.h"
#include "bridge.h"
#include "session.h"
#include <QApplication>
#include <QCommandLineParser>
#include <QFileInfo>
#include <QDateTime>
#include <QElapsedTimer>
#include <QJsonObject>
#include <QJsonDocument>
#include <QMessageBox>
#include <QTemporaryFile>
#include <QUuid>
#include <QTextStream>
#include <QTranslator>
#include <QLocale>
#include <cerrno>
#include <cstdio>
#ifdef Q_OS_UNIX
#include <csignal>
#include <unistd.h>
#include <fcntl.h>
#include <QSocketNotifier>
#endif
namespace {
class DesktopTranslator final : public QTranslator {
  public:
    using QTranslator::QTranslator;
    QString translate(const char *context, const char *source, const char *comment = nullptr,
                      int n = -1) const override {
        auto text = QTranslator::translate(context, source, comment, n);
        if (text.isEmpty() && qstrcmp(context, "QPlatformTheme") == 0)
            text = QTranslator::translate("QDialogButtonBox", source, comment, n);
        return text;
    }
};
void print(QByteArray b, FILE *f = stdout) {
    if (!b.endsWith('\n'))
        b += '\n';
    fwrite(b.constData(), 1, size_t(b.size()), f);
    fflush(f);
}
int error(QString s, bool json) {
    if (json)
        print(QJsonDocument(QJsonObject{{"error", s}}).toJson(QJsonDocument::Compact), stderr);
    else
        print(s.toUtf8(), stderr);
    return 2;
}
bool rawArg(int n, char **a, const QList<QByteArray> &keys) {
    for (int i = 1; i < n; ++i)
        for (const auto &key : keys)
            if (QByteArray(a[i]) == key || QByteArray(a[i]).startsWith(key + '='))
                return true;
    return false;
}
#ifdef Q_OS_UNIX
int sigFd = -1;
extern "C" void toggleSignal(int) {
    const int e = errno;
    char c = 't';
    if (sigFd >= 0) {
        auto n = ::write(sigFd, &c, 1);
        (void)n;
    }
    errno = e;
}
void linuxSignal(Session *s) {
    int fd[2];
    if (pipe(fd))
        return;
    for (auto f : fd) {
        fcntl(f, F_SETFL, fcntl(f, F_GETFL) | O_NONBLOCK);
        fcntl(f, F_SETFD, FD_CLOEXEC);
    }
    sigFd = fd[1];
    struct sigaction sa{};
    sa.sa_handler = toggleSignal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGUSR2, &sa, nullptr);
    auto *n = new QSocketNotifier(fd[0], QSocketNotifier::Read, s);
    QObject::connect(n, &QSocketNotifier::activated, s, [s, fd](int) {
        char c[64];
        ssize_t n=0;
        while ((n=read(fd[0], c, sizeof(c))) > 0) {
            for (ssize_t i=0;i<n;++i) s->command("toggle-transcription");
        }
    });
}
#endif
int cli(QCommandLineParser &args, Store &db, ModelLibrary &models) {
    const bool json = args.isSet("json");
    if (args.isSet("list-models")) {
        const auto rows = models.rows();
        if (json)
            print(QJsonDocument(rows).toJson(QJsonDocument::Compact));
        else
            for (const auto &v : rows) {
                auto e = v.toObject();
                print((e["id"].toString() + "\t" + e["name"].toString() +
                       (e["installed"].toBool() ? "\tinstalled" : ""))
                          .toUtf8());
            }
        return 0;
    }
    const bool devices = args.isSet("list-devices");
    if (!QFileInfo::exists(Session::workerPath()))
        return error("未找到识别引擎 VoxKeyEngine。", json);
    QStringList a;
    QString scratch;
    struct Cleanup {
        QString &f;
        ~Cleanup() {
            if (!f.isEmpty())
                QFile::remove(f);
        }
    } cleanup{scratch};
    int repeat = 1;
    if (devices)
        a << "--devices" << "--json";
    else {
        QString m = args.value("model");
        if (m.isEmpty())
            m = models.activeId();
        const auto p = models.path(m);
        if (p.isEmpty())
            return error("所选模型未安装。请在图形界面导入/下载后再执行。", json);
        if (args.isSet("repeat")) {
            bool ok = false;
            repeat = args.value("repeat").toInt(&ok);
            if (!ok || repeat < 1 || repeat > 100)
                return error("--repeat 需要 1 到 100 的整数。", json);
        }
        QString dir = QDir(db.dataDir()).filePath("temp");
        if (QFileInfo(dir).isSymLink())
            return error("临时目录不可用。", json);
        scratch = QDir(dir).filePath(QUuid::createUuid().toString(QUuid::WithoutBraces) + ".wav");
        const auto result = vox::normalize(args.value("transcribe-file"), scratch,
                                           std::make_shared<std::atomic_bool>(false));
        if (!result.error.isEmpty())
            return error(result.error, json);
        a = Session::arguments(&db, p, scratch, m);
        if (args.isSet("device-index")) {
            bool ok = false;
            int id = args.value("device-index").toInt(&ok);
            if (!ok || id < 0)
                return error("设备索引无效。", json);
            a[a.indexOf("--backend") + 1] = "auto";
            const int previous = a.indexOf("--device");
            if (previous >= 0) {
                a.removeAt(previous + 1);
                a.removeAt(previous);
            }
            a << "--device" << QString::number(id);
        }
    }
    qint64 best = -1;
    bool cpuFallback = false;
    QByteArray output;
    for (int i = 0; i < repeat; ++i) {
        QElapsedTimer t;
        t.start();
        QProcess proc;
        proc.start(Session::workerPath(), a);
        if (!proc.waitForStarted(5000))
            return error("无法启动本地引擎：" + proc.errorString(), json);
        QByteArray trace;
        QElapsedTimer progress;
        progress.start();
        while (proc.state() != QProcess::NotRunning) {
            proc.waitForFinished(500);
            auto update = proc.readAllStandardError();
            if (!update.isEmpty()) {
                progress.restart();
                trace.append(update);
                if (trace.size() > 64 * 1024)
                    trace = trace.right(64 * 1024);
            }
            if (progress.elapsed() > (devices ? 15000 : 600000)) {
                proc.kill();
                proc.waitForFinished(1500);
                return error("本地识别进程长时间未响应，已停止。可检查设备或更换较小模型再试。", json);
            }
        }
        trace.append(proc.readAllStandardError());
        if (proc.exitCode() != 0 || proc.exitStatus() != QProcess::NormalExit) {
            QString e;
            for (const auto &l : trace.split('\n')) {
                auto reason = QJsonDocument::fromJson(l).object()["error"].toString();
                if (!reason.isEmpty())
                    e = reason;
            }
            const int backend = a.indexOf("--backend");
            if (!devices && !cpuFallback && backend >= 0 && a.value(backend + 1) != "cpu" &&
                (proc.exitStatus() == QProcess::CrashExit || e.contains("gpu", Qt::CaseInsensitive) ||
                 e.contains("backend", Qt::CaseInsensitive))) {
                a[backend + 1] = "cpu";
                const int device = a.indexOf("--device");
                if (device >= 0) {a.removeAt(device + 1); a.removeAt(device);}
                cpuFallback = true;
                if (!json) print("加速后端不可用，改用本地 CPU 重试。",stderr);
                --i;
                continue;
            }
            return error(e.isEmpty() ? "引擎未成功退出。" : e, json);
        }
        output = proc.readAllStandardOutput().trimmed();
        if (best < 0 || t.elapsed() < best)
            best = t.elapsed();
    }
    if (devices) {
        print(output);
        return 0;
    }
    auto o = QJsonDocument::fromJson(output).object();
    if (!o["text"].isString())
        return error("引擎返回无效结果。", json);
    o["text"] =
        Session::tidy(&db, o["text"].toString(),
                      o["translated"].toBool() ? QStringLiteral("en") : o["language"].toString());
    o["best_ms"] = double(best);
    o["repeat"] = repeat;
    o["cpuFallback"] = cpuFallback;
    print(json ? QJsonDocument(o).toJson(QJsonDocument::Compact) : o["text"].toString().toUtf8());
    return 0;
}
} // namespace
int main(int argc, char **argv) {
#ifdef Q_OS_LINUX
    // Qt may initialize its font/media plugins while constructing QApplication.
    // Resolve /proc/self/exe here; Store later uses applicationDirPath() as its authority.
    const auto actual = QFileInfo(QStringLiteral("/proc/self/exe")).canonicalFilePath();
    if (actual.isEmpty())
        return error("无法定位真实可执行文件。", false);
    const auto base = QFileInfo(actual).absolutePath(), temp = QDir(base).filePath("Data/temp");
    if (QFileInfo(QDir(base).filePath("Data")).isSymLink() || QFileInfo(temp).isSymLink() ||
        QFileInfo(QDir(temp).filePath("cache")).isSymLink())
        return error("便携数据路径不能指向外部链接。", false);
    qputenv("XDG_CACHE_HOME", QFile::encodeName(QDir(temp).filePath("cache")));
    qputenv("GST_REGISTRY_1_0", QFile::encodeName(QDir(temp).filePath("gst-registry.bin")));
    const auto plugins = QDir(base).filePath("gstreamer-1.0"),
               scanner = QDir(base).filePath("libexec/gst-plugin-scanner");
    if (QFileInfo(plugins).isDir() && QFileInfo(scanner).isExecutable()) {
        qputenv("GST_PLUGIN_SYSTEM_PATH_1_0", QFile::encodeName(plugins));
        qputenv("GST_PLUGIN_SCANNER_1_0", QFile::encodeName(scanner));
    }
#endif
    const bool controlOnly =
        rawArg(argc, argv, {"--cancel"})
#ifdef Q_OS_LINUX
        || (qEnvironmentVariableIsEmpty("DISPLAY") && qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY") &&
            rawArg(argc, argv, {"--toggle-transcription", "--toggle-post-process"}))
#endif
        ;
    const bool head = controlOnly || rawArg(argc, argv,
                                            {"--list-models", "--list-devices", "--transcribe-file",
                                             "-f", "--help", "-h", "--version", "-v"});
    std::unique_ptr<QCoreApplication> app;
    if (head)
        app.reset(new QCoreApplication(argc, argv));
    else {
        QCoreApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
        QCoreApplication::setAttribute(Qt::AA_UseHighDpiPixmaps);
        app.reset(new QApplication(argc, argv));
    }
    QCoreApplication::setApplicationName("VoxKey");
    QCoreApplication::setApplicationVersion(VOXKEY_VERSION);
    QCommandLineParser parser;
    parser.setApplicationDescription("VoxKey · 本地便携语音输入");
    parser.addHelpOption();
    parser.addVersionOption();
    for (const auto &a :
         QStringList{"start-hidden", "no-tray", "toggle-transcription", "toggle-post-process", "cancel",
                     "debug", "list-devices", "list-models", "json"})
        parser.addOption(QCommandLineOption(a));
    parser.addOption(QCommandLineOption(QStringList{"f", "transcribe-file"}, "本地音频文件", "file"));
    parser.addOption(QCommandLineOption("model", "已安装的模型 ID", "id"));
    parser.addOption(QCommandLineOption("device-index", "计算设备索引", "N"));
    parser.addOption(QCommandLineOption("repeat", "重复识别次数", "N"));
    parser.process(*app);
    Store db;
    QString msg;
    if (!db.open(&msg)) {
        if (!head)
            QMessageBox::critical(nullptr, "VoxKey · 便携存储", msg);
        return error(msg, parser.isSet("json"));
    }
    ModelLibrary models(&db);
    if (controlOnly) {
        const auto action = parser.isSet("cancel")                ? QString("cancel")
                            : parser.isSet("toggle-post-process") ? QString("toggle-post-process")
                                                                  : QString("toggle-transcription");
        if (!QFileInfo::exists(QDir(db.dataDir()).filePath("temp/instance.lock")))
            return action == "cancel" ? 0
                                      : error("没有正在运行的 VoxKey 桌面实例。", parser.isSet("json"));
        Bridge client(db.dataDir());
        return client.deliver(action, &msg) == 0 ? 0 : error(msg, parser.isSet("json"));
    }
    if (head)
        return cli(parser, db, models);
    QString cmd = "show";
    for (const auto &k : QStringList{"cancel", "toggle-post-process", "toggle-transcription"})
        if (parser.isSet(k)) {
            cmd = k;
            break;
        }
    Bridge bridge(db.dataDir());
    int primary = bridge.open(cmd, &msg);
    if (primary < 0) {
        QMessageBox::warning(nullptr, "VoxKey", msg);
        return 2;
    }
    if (!primary || cmd == "cancel")
        return 0;
    if (parser.isSet("no-tray"))
        app->setProperty("voxkeyNoTray", true);
    if (parser.isSet("debug"))
        app->setProperty("voxkeyDebug", true);
    QString loadedLocale;
    QList<QTranslator *> localTranslators;
    auto syncQtLanguage = [&] {
        const auto selected = db.value("app_language", "system").toString();
        const auto desired = selected == "system" ? QLocale::system().name() : selected;
        const QLocale locale(desired);
        const auto code = locale.language() != QLocale::Chinese ? QStringLiteral("en")
            : (locale.script() == QLocale::TraditionalChineseScript ? QStringLiteral("zh_TW") : QStringLiteral("zh_CN"));
        if (loadedLocale == code) return;
        loadedLocale = code;
        for(auto *t:localTranslators){app->removeTranslator(t);delete t;}
        localTranslators.clear();
        if(code=="en")return;
        const QString translations = QDir(app->applicationDirPath()).filePath("translations");
        for (const auto &prefix : QStringList{"qt_", "qtbase_", "qtmultimedia_"}) {
            auto *translator = new DesktopTranslator(app.get());
            if (translator->load(prefix+code, translations)) {
                app->installTranslator(translator);localTranslators.append(translator);
            } else delete translator;
        }
    };
    syncQtLanguage();
    MainWindow ui(&db);
    QObject::connect(&ui,&MainWindow::settingsChanged,app.get(),syncQtLanguage);
    PlatformIO platform;
    Session session(&db, &models, &platform, &ui);
    QObject::connect(&bridge, &Bridge::received, &session, &Session::command);
    QObject::connect(&ui, &MainWindow::quitRequested, app.get(), &QCoreApplication::quit);
#ifdef Q_OS_UNIX
    linuxSignal(&session);
#endif
    const bool hidden = parser.isSet("start-hidden") || db.value("start_hidden", false).toBool();
    if (!hidden || !ui.canHideToTray())
        ui.show();
    if (cmd != "show")
        QTimer::singleShot(0, &session, [&session, cmd] { session.command(cmd); });
    return app->exec();
}
