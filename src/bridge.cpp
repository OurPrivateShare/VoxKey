#include "bridge.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QLocalSocket>
#include <QTimer>
#include <QThread>
#include <QFile>
#ifdef Q_OS_LINUX
#include <fcntl.h>
#include <unistd.h>
#endif
#include <QElapsedTimer>
namespace {
bool valid(const QByteArray &b) {
    return b == "toggle-transcription" || b == "toggle-post-process" || b == "cancel" || b == "show";
}
} // namespace
Bridge::Bridge(const QString &dir, QObject *p) : QObject(p) {
    const QDir root(dir);
    owner.reset(new QLockFile(root.filePath("temp/instance.lock")));
    owner->setStaleLockTime(0);
#ifdef Q_OS_WIN
    name = "VoxKey-" +
           QString::fromLatin1(QCryptographicHash::hash(root.canonicalPath().toCaseFolded().toUtf8(),
                                                        QCryptographicHash::Sha256)
                                   .toHex()
                                   .left(30));
#elif defined(Q_OS_LINUX)
    // Linux sun_path is short. /proc/self/fd aliases do not create any files
    // outside the real portable temp directory; each process resolves its own fd.
    socketDirectory = ::open(QFile::encodeName(root.filePath("temp")).constData(),
                             O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    name = socketDirectory >= 0 ? QString("/proc/self/fd/%1/control.sock").arg(socketDirectory)
                                : root.filePath("temp/control.sock");
#else
    name = root.filePath("temp/control.sock");
#endif
    connect(&server, &QLocalServer::newConnection, this, [this] {
        while (auto *s = server.nextPendingConnection()) {
            s->setReadBufferSize(128);
            auto consume = [this, s]() {
                if (s->property("processed").toBool())
                    return;
                if (!s->canReadLine()) {
                    if (s->bytesAvailable() > 63)
                        s->abort();
                    return;
                }
                auto cmd = s->readLine(64).trimmed();
                s->setProperty("processed", true);
                if (valid(cmd)) {
                    s->write("OK\n");
                    s->flush();
                    emit received(QString::fromLatin1(cmd));
                }
                s->disconnectFromServer();
            };
            connect(s, &QLocalSocket::readyRead, this, consume);
            connect(s, &QLocalSocket::disconnected, s, &QObject::deleteLater);
            QTimer::singleShot(2000, s, [s] {
                s->abort();
                s->deleteLater();
            });
            consume();
        }
    });
}
Bridge::~Bridge() {
    server.close();
#ifdef Q_OS_LINUX
    if (socketDirectory >= 0)
        ::close(socketDirectory);
#endif
}
int Bridge::open(const QString &command, QString *err) {
    if (owner->tryLock(0)) {
        server.setSocketOptions(QLocalServer::UserAccessOption);
        QLocalServer::removeServer(name);
        if (server.listen(name))
            return 1;
        *err = server.errorString();
        owner->unlock();
        return -1;
    }
    if (owner->error() != QLockFile::LockFailedError) {
        *err = "无法建立单实例锁，请检查 Data/temp 权限。";
        return -1;
    }
    return deliver(command, err);
}
int Bridge::deliver(const QString &command, QString *err) {
    if (!valid(command.toLatin1())) {
        *err = "不支持的控制命令。";
        return -1;
    }
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < 2200) {
        QLocalSocket sock;
        sock.connectToServer(name);
        if (sock.waitForConnected(250)) {
            sock.write(command.toLatin1() + '\n');
            sock.flush();
            if (sock.bytesAvailable() || sock.waitForReadyRead(1500)) {
                if (sock.readLine().trimmed() == "OK")
                    return 0;
            }
            break;
        }
        QThread::msleep(50);
    }
    *err = "检测到正在运行的实例，但没有收到命令回执。请检查该实例是否仍在启动或已无响应。";
    return -1;
}
