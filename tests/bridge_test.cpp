#include "bridge.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QProcess>
#include <QTemporaryDir>
#include <QTimer>
#include <cstdio>
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    const auto args = app.arguments();
    if (args.contains("--server")) {
        auto dir = args.last();
        Bridge b(dir);
        QString err;
        const int status = b.open("show", &err);
        if (status != 1) {
            fprintf(stdout, "SKIP %s\n", qPrintable(err));
            fflush(stdout);
            return 77;
        }
        int count = 0;
        QObject::connect(&b, &Bridge::received, &app, [&](const QString &a) {
            if (a == "cancel") {
                ++count;
                QTimer::singleShot(25, &app, &QCoreApplication::quit);
            }
        });
        puts("READY");
        fflush(stdout);
        QTimer::singleShot(5000, &app, &QCoreApplication::quit);
        app.exec();
        return count == 1 ? 0 : 1;
    }
    QTemporaryDir temp(QDir(app.applicationDirPath()).filePath("ipc-test-XXXXXX"));
    if (!temp.isValid())
        return 2;
    const auto dir =
        QDir(temp.path()).filePath(QString::fromUtf8("长路径含空格 ").repeated(8) + "Data");
    if (!QDir().mkpath(QDir(dir).filePath("temp")))
        return 3;
    QProcess child;
    child.start(app.applicationFilePath(), QStringList{"--server", dir});
    if (!child.waitForStarted() || !child.waitForReadyRead(5000))
        return 4;
    const QByteArray ready = child.readLine();
    if (ready.startsWith("SKIP")) {
        child.waitForFinished();
        return 77;
    }
    if (!ready.startsWith("READY"))
        return 5;
    Bridge b(dir);
    QString err;
    if (b.open("cancel", &err) != 0) {
        fprintf(stderr, "%s\n", qPrintable(err));
        return 6;
    }
    if (!child.waitForFinished(5000) || child.exitCode() != 0)
        return 7;
    puts("One control delivered to separate instance under long UTF-8 path.");
}
