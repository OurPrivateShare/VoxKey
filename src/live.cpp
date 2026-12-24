#include "session.h"
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
void Session::queueState(const Task &t, const QString &s, const QString &d, int val) {
    if (!t.id.isEmpty())
        ui->setFileTask(t.id, QFileInfo(t.file).fileName(), s, val, d);
}
void Session::taskAction(const QString &action, const QString &id) {
    if (action == "retry" && retryable.contains(id)) {
        Task t = retryable.take(id);
        queue.enqueue(t);
        queueState(t, "queued", "等待重试");
        next();
        return;
    }
    if (action != "cancel")
        return;
    for (int i = 0; i < queue.size(); ++i)
        if (queue[i].id == id) {
            const Task t = queue.takeAt(i);
            retryable.insert(t.id, t);
            queueState(t, "cancelled", "已从队列取消");
            return;
        }
    if (current.id == id && !id.isEmpty()) {
        if (phase == "saving") {
            ui->showError("已开始保存记录，将完成当前写入。");
            return;
        }
        ++generation;
        queueState(current, "cancelled", "已取消");
        retryable.insert(id, current);
        post.cancel();
        release();
        state("idle", "已取消本项");
        QTimer::singleShot(0, this, &Session::next);
    }
}
void Session::onPcm(const QByteArray &b) {
    if (phase != "recording" || b.isEmpty())
        return;
    if (memoryOnly) {
        constexpr qint64 maxBytes = 96 * 1024 * 1024;
        if (pcm.size() + qint64(b.size()) > maxBytes) {
            QTimer::singleShot(0, this, [this] {
                if (phase == "recording")
                    fail("本次听写超过内存上限，请分段听写。没有保存临时音频。");
            });
            return;
        }
        pcm += b;
    }
    if (live) {
        if (live->bytesToWrite() + b.size() > 4 * 1024 * 1024) {
            stopLive();
            ui->setPreview({});
            log("实时预览积压，结束录音时改为批量识别。");
        } else
            live->write(b);
    }
}
void Session::startLive() {
#ifdef Q_OS_WIN
    const auto style = db->value("overlay_style", "live").toString();
#else
    const auto style = db->value("overlay_style", "none").toString();
#endif
    if (style != "live" || !models->entry(modelId)["capabilities"].toObject()["streaming"].toBool() ||
        !QFileInfo::exists(workerPath()))
        return;
    warm.stop();
    auto args = arguments(db, models->path(modelId), {}, modelId, true);
    int pos = args.indexOf("--input");
    args.removeAt(pos + 1);
    args[pos] = "--live";
    const auto token = generation;
    auto *p = new QProcess(this);
    live = p;
    waitingLive = false;
    liveLines.clear();
    liveResult.clear();
    p->setProgram(workerPath());
    p->setArguments(args);
    connect(p, &QProcess::readyReadStandardError, this, [this, p, token] {
        if (p != live || token != generation)
            return;
        liveLines += p->readAllStandardError();
        if (liveLines.size() > 256 * 1024) {
            stopLive();
            return;
        }
        int at;
        while ((at = liveLines.indexOf('\n')) >= 0) {
            auto o = QJsonDocument::fromJson(liveLines.left(at)).object();
            liveLines.remove(0, at + 1);
            if (o["phase"] == "preview")
                ui->setPreview(o["text"].toString());
        }
    });
    connect(p, &QProcess::readyReadStandardOutput, this, [this, p, token] {
        if (p != live || token != generation)
            return;
        liveResult += p->readAllStandardOutput();
        if (liveResult.size() > 16 * 1024 * 1024)
            p->kill();
    });
    connect(p, &QProcess::errorOccurred, this, [this, p, token](QProcess::ProcessError e) {
        if (p == live && token == generation && e == QProcess::FailedToStart) {
            bool pending = waitingLive;
            live = nullptr;
            p->deleteLater();
            if (pending)
                launch(scratch);
        }
    });
    connect(p, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            [this, p, token](int code, QProcess::ExitStatus st) {
                if (p != live || token != generation)
                    return;
                const bool final = waitingLive;
                live = nullptr;
                waitingLive = false;
                liveResult += p->readAllStandardOutput();
                p->deleteLater();
                if (!final)
                    return;
                auto txt = QJsonDocument::fromJson(liveResult).object()["text"].toString().trimmed();
                if (st != QProcess::NormalExit || code || txt.isEmpty()) {
                    log("实时识别未完成，使用原录音重新识别。");
                    launch(scratch);
                    return;
                }
                const auto out = QJsonDocument::fromJson(liveResult).object();
                acceptTranscript(txt, out["language"].toString(), out["languageSource"].toString(),
                                 out["translated"].toBool());
            });
    p->start();
}
void Session::stopLive() {
    waitingLive = false;
    if (live) {
        auto p = live;
        live = nullptr;
        p->disconnect(this);
        p->kill();
        p->waitForFinished(1500);
        p->deleteLater();
    }
    liveLines.clear();
    liveResult.clear();
}
