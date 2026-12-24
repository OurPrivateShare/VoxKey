#include "warmworker.h"
#include <QJsonDocument>
#include <QJsonObject>
#include <QFileInfo>
#include <QDateTime>
WarmWorker::WarmWorker(QObject *p) : QObject(p) {
    idle.setSingleShot(true);
    loadDeadline.setSingleShot(true);
    taskDeadline.setSingleShot(true);
    taskDeadline.setInterval(600000);
    connect(&taskDeadline, &QTimer::timeout, this, [this] { broken("驻留识别连续十分钟没有进度。"); });
    connect(&idle, &QTimer::timeout, this, &WarmWorker::stop);
    connect(&loadDeadline, &QTimer::timeout, this, [this] { broken("模型加载超时。"); });
}
WarmWorker::~WarmWorker() { stop(); }
void WarmWorker::stop() {
    active = 0;
    idle.stop();
    loadDeadline.stop();
    taskDeadline.stop();
    if (process) {
        auto p = process;
        process = nullptr;
        p->disconnect(this);
        p->kill();
        p->waitForFinished(1500);
        p->deleteLater();
    }
    payload.clear();
    file.clear();
    ready = sent = false;
    identity.clear();
    stdoutLines.clear();
    stderrLines.clear();
}
void WarmWorker::broken(const QString &why) {
    const auto token = active;
    stop();
    if (token)
        emit failed(token, why);
}
void WarmWorker::run(const QString &exe, QStringList options, const QString &wav, const QByteArray &pcm,
                     bool ram, quint64 token, int idleMs) {
    const int input = options.indexOf("--input");
    if (input < 0 || input + 1 >= options.size()) {
        emit failed(token, "识别参数无效。");
        return;
    }
    options.removeAt(input + 1);
    options.removeAt(input);
    options << "--serve";
    const auto model = QFileInfo(options.value(options.indexOf("--model") + 1));
    QStringList key = options;
    key << QString::number(model.size()) << QString::number(model.lastModified().toMSecsSinceEpoch());
    for (const auto &flag : QStringList{"--vad-model", "--langid-model"}) {
        const int ix = options.indexOf(flag);
        if (ix >= 0) {
            const QFileInfo aux(options.value(ix + 1));
            key << QString::number(aux.size())
                << QString::number(aux.lastModified().toMSecsSinceEpoch());
        }
    }
    if (process && identity != key)
        stop();
    idle.stop();
    active = token;
    file = wav;
    payload = pcm;
    memory = ram;
    lifetime = idleMs;
    sent = false;
    if (process && ready) {
        submit();
        return;
    }
    if (process)
        return;
    identity = key;
    auto *p = new QProcess(this);
    process = p;
    p->setProgram(exe);
    p->setArguments(options);
    connect(p, &QProcess::readyReadStandardError, this, &WarmWorker::readErr);
    connect(p, &QProcess::readyReadStandardOutput, this, &WarmWorker::readOut);
    connect(p, &QProcess::errorOccurred, this, [this, p](QProcess::ProcessError e) {
        if (process == p && e == QProcess::FailedToStart)
            broken("驻留识别进程无法启动：" + p->errorString());
    });
    connect(p, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            [this, p](int, QProcess::ExitStatus) {
                if (process == p)
                    broken("驻留识别进程结束。");
            });
    loadDeadline.start(180000);
    p->start();
}
void WarmWorker::submit() {
    if (!process || !ready || !active || sent)
        return;
    sent = true;
    taskDeadline.start();
    const auto id = QByteArray::number(active);
    if (memory) {
        process->write("PCM " + id + " " + QByteArray::number(payload.size()) + "\n");
        process->write(payload);
        payload.clear();
    } else
        process->write("FILE " + id + " " + file.toUtf8().toBase64() + "\n");
}
void WarmWorker::readErr() {
    if (!process)
        return;
    stderrLines += process->readAllStandardError();
    if (stderrLines.size() > 65536)
        stderrLines = stderrLines.right(65536);
    int i;
    while ((i = stderrLines.indexOf('\n')) >= 0) {
        auto o = QJsonDocument::fromJson(stderrLines.left(i)).object();
        stderrLines.remove(0, i + 1);
        if (o["phase"] == "ready") {
            loadDeadline.stop();
            ready = true;
            submit();
        } else if (o["totalSamples"].toDouble() > 0 && active) {
            taskDeadline.start();
            emit progress(
                active,
                qBound(0, int(100 * o["doneSamples"].toDouble() / o["totalSamples"].toDouble()), 100));
        }
    }
}
void WarmWorker::readOut() {
    if (!process)
        return;
    stdoutLines += process->readAllStandardOutput();
    if (stdoutLines.size() > 16 * 1024 * 1024) {
        broken("识别返回数据过大。");
        return;
    }
    int i;
    while ((i = stdoutLines.indexOf('\n')) >= 0) {
        auto o = QJsonDocument::fromJson(stdoutLines.left(i)).object();
        stdoutLines.remove(0, i + 1);
        if (!active || o["id"].toString() != QString::number(active)) {
            broken("识别任务标识不符。");
            return;
        }
        const auto token = active;
        if (o.contains("error") || !o["text"].isString()) {
            broken(o["error"].toString("无法解析识别结果。"));
            return;
        }
        active = 0;
        taskDeadline.stop();
        sent = false;
        file.clear();
        if (lifetime >= 0)
            idle.start(lifetime);
        emit result(token, o["text"].toString(), o["language"].toString(),
                    o["languageSource"].toString(), o["translated"].toBool());
        if (!process)
            return;
    }
}
