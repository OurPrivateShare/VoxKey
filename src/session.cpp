#include "session.h"
#include "languagepolicy.h"
#include "scripttext.h"
#include "vocabulary.h"
#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QUuid>
#include <QtConcurrent/QtConcurrentRun>
namespace {
QString lastReason(const QByteArray &data) {
    const auto lines = data.split('\n');
    for (int i = lines.size() - 1; i >= 0; --i) {
        const auto s = QJsonDocument::fromJson(lines[i]).object()["error"].toString();
        if (!s.isEmpty())
            return s.left(230);
    }
    return {};
}
QStringList stringList(QVariant v) {
    if (v.type() == QVariant::String)
        return v.toString().split(QRegularExpression("[,，;；\\n]"), Qt::SkipEmptyParts);
    return v.toStringList();
}
} // namespace
Session::Session(Store *s, ModelLibrary *m, PlatformIO *p, MainWindow *w, QObject *parent)
    : QObject(parent), db(s), models(m), io(p), ui(w), post(s) {
    connect(ui, &MainWindow::dictationRequested, this, [this](bool ai) { toggle(ai, true); });
    connect(io, &PlatformIO::pcmReady, this, &Session::onPcm);
    connect(ui, &MainWindow::fileTaskRequested, this, &Session::taskAction);
    connect(ui, &MainWindow::cancelRequested, this, &Session::cancel);
    connect(ui, &MainWindow::filesRequested, this, &Session::addFiles);
    connect(ui, &MainWindow::retranscribeRequested, this, [this](qint64 id, const QString &f) {
        if (id > 0 && QFileInfo(f).isFile()) {
            Task t{f, id, false, false, QUuid::createUuid().toString(QUuid::WithoutBraces)};
            queue.enqueue(t);
            queueState(t, "queued", "等待重新转录");
            next();
        }
    });
    connect(
        &warm, &WarmWorker::result, this,
        [this](quint64 id, const QString &t, const QString &l, const QString &src, bool translated) {
            if (id == generation)
                acceptTranscript(t, l, src, translated);
        });
    connect(&warm, &WarmWorker::failed, this, [this](quint64 id, const QString &) {
        if (id != generation)
            return;
        log("驻留任务失败，改用独立单次识别。");
        launch(scratch, false, true);
    });
    connect(&warm, &WarmWorker::progress, this, [this](quint64 id, int v) {
        if (id == generation) {
            state("transcribing", "本地语音识别", v);
            queueState(current, "running", "本地语音识别", v);
        }
    });
    connect(ui, &MainWindow::modelActionRequested, this, [this](const QString &a, const QString &id) {
        if (!idle() && (a == "remove" || a == "select" || a == "unload" || a.startsWith("quant/"))) {
            ui->showError("请在当前转录结束后更改模型。");
            return;
        }
        if (a == "remove" || a == "unload" || a == "select" || a.startsWith("quant/"))
            warm.stop();
        models->action(a, id);
    });
    connect(ui, &MainWindow::settingsChanged, this, [this] {
        refreshSettings();
        ui->setModelCatalog(models->rows());
        if (idle() && db->value("model_unload_timeout", "min5").toString() == "immediately")
            warm.stop();
    });
    connect(ui, &MainWindow::aiModelsRequested, &post, &Processor::listModels);
    connect(&post, &Processor::modelsListed, ui, &MainWindow::setAiModels);
    connect(&post, &Processor::notice, ui, &MainWindow::showError);
    connect(&post, &Processor::done, this,
            [this](quint64 id, const QString &t, const QString &w, const QString &ai,
                   const QString &prompt, const QString &status) {
                if (id != generation || idle())
                    return;
                details.processedText = ai;
                details.postPrompt = prompt;
                details.postStatus = status;
                finish(t, w);
            });
    connect(models, &ModelLibrary::changed, this, [this] { ui->setModelCatalog(models->rows()); });
    connect(models, &ModelLibrary::message, ui, &MainWindow::showError);
    connect(io, &PlatformIO::levelChanged, ui, &MainWindow::setLevel);
    connect(io, &PlatformIO::startRequested, this, [this](bool ai) {
        if (idle() || yieldingFile())
            toggle(ai, false);
        else
            ui->showError("当前任务尚未结束。");
    });
    connect(io, &PlatformIO::hotkeyPendingChanged, this, [this](bool pending) {
        if (!pending && idle())
            QTimer::singleShot(0, this, &Session::next);
    });
    connect(io, &PlatformIO::stopRequested, this, &Session::stopRecord);
    connect(io, &PlatformIO::recordingStopped, this, &Session::completeRecording);
    connect(io, &PlatformIO::cancelRequested, this, &Session::cancel);
    connect(io, &PlatformIO::notice, ui, &MainWindow::showError);
    connect(io, &PlatformIO::failure, this, [this](const QString &e) {
        if (phase == "recording")
            fail(e);
        else
            ui->showError(e);
    });
    connect(io, &PlatformIO::outputFinished, this, [this](bool ok, const QString &msg) {
        if (phase != "output")
            return;
        if (!ok)
            ui->showError(msg + "；结果仍可在主窗口复制。");
        release();
        state("idle", ok ? "已完成" : "请手动复制结果");
        QTimer::singleShot(0, this, &Session::next);
    });
    ui->setModelCatalog(models->rows());
    ui->setDevices(io->inputDevices(), io->outputDevices());
    ui->setTypingTools(io->typingTools());
    if (QFileInfo::exists(workerPath())) {
        auto *probe = new QProcess(this);
        probe->setStandardErrorFile(QProcess::nullDevice());
        connect(probe, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
                [this, probe](int code, QProcess::ExitStatus st) {
                    if (!code && st == QProcess::NormalExit) {
                        const auto devices = QJsonDocument::fromJson(probe->readAllStandardOutput())
                                                 .object()["devices"]
                                                 .toArray();
                        bool accelerated = false;
                        for (const auto &device : devices)
                            if (device.toObject()["type"] == "gpu")
                                accelerated = true;
                        models->setAccelerationAvailable(accelerated);
                        ui->setComputeDevices(devices);
                    }
                    probe->deleteLater();
                });
        connect(probe, &QProcess::errorOccurred, this, [probe](QProcess::ProcessError e) {
            if (e == QProcess::FailedToStart)
                probe->deleteLater();
        });
        QTimer::singleShot(8000, probe, [probe] {
            if (probe->state() != QProcess::NotRunning)
                probe->kill();
        });
        probe->start(workerPath(), QStringList{"--devices", "--json"});
    }
    refreshSettings(true);
    log("准备就绪。" + io->platformHint());
}
Session::~Session() {
    ++generation;
    io->cancelPendingOutput();
    io->cancelRecording();
    post.cancel();
    release();
}
void Session::refreshSettings(bool initial) {
    QVariantMap o;
    for (const auto &key :
         QStringList{"transcribe", "transcribe_with_post_process", "cancel", "shortcut_activation",
                     "hold_threshold_ms", "keyboard_implementation"}) {
        auto v = db->value(key);
        if (v.isValid())
            o.insert(key, v);
    }
    if (initial || o != hotkeys) {
        hotkeys = o;
        QString err;
        if (!io->configureHotkeys(o, &err) && !err.isEmpty())
            ui->showError(err);
    }
    QVariantMap audioOptions;
    for (const auto &key :
         QStringList{"always_on_microphone", "lazy_stream_close", "selected_channel", "audio_feedback",
                     "audio_feedback_volume", "mute_while_recording", "selected_output_device",
                     "sound_theme", "input_device", "extra_recording_buffer_ms"}) {
        auto v = db->value(key);
        if (v.isValid())
            audioOptions.insert(key, v);
    }
    audioOptions["selected_microphone"] = db->value("input_device");
    if (idle()) {
        QString err;
        if (!io->configureAudio(audioOptions, &err) && !err.isEmpty())
            ui->showError(err);
    }
    const bool autoStart = db->value("autostart", false).toBool();
    if (!initial && autoStart != appAutostart) {
        QString e;
        if (!io->setAutostart(autoStart, &e)) {
            db->setValue("autostart", appAutostart);
            ui->showError(e);
            return;
        }
    }
    appAutostart = autoStart;
}
void Session::log(const QString &s, const QString &level) {
    static const QHash<QString, int> levels{
        {"debug", 0}, {"info", 1}, {"warning", 2}, {"error", 3}, {"off", 4}};
    const auto threshold = QCoreApplication::instance()->property("voxkeyDebug").toBool()
                               ? 0
                               : levels.value(db->value("log_level", "info").toString(), 1);
    if (levels.value(level, 1) < threshold)
        return;
    const auto line = QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss") + " [" +
                      level.toUpper() + "] " + s;
    ui->appendLog(line);
    const QDir logs(QDir(db->dataDir()).filePath("logs"));
    if (QFileInfo(logs.path()).isSymLink())
        return;
    const auto name = logs.filePath("voxkey.log");
    if (QFileInfo(name).isSymLink())
        return;
    if (QFileInfo(name).size() > 1024 * 1024) {
        const auto old = name + ".1";
        if (QFileInfo(old).isSymLink())
            return;
        QFile::remove(old);
        QFile::rename(name, old);
    }
    QFile f(name);
    if (f.open(QIODevice::Append))
        f.write(line.toUtf8() + '\n');
}
void Session::state(const QString &s, const QString &detail, int progress) {
    if (phase != s)
        log("状态：" + phase + " → " + s, "debug");
    phase = s;
    io->setFileMayYield(yieldingFile());
    io->setTaskActive(!idle());
    ui->setActivity(s, detail, progress);
}
bool Session::idle() const { return phase == "idle" || phase == "error"; }
void Session::command(const QString &a) {
    if (a == "cancel")
        cancel();
    else if (a == "toggle-transcription" || a == "toggle-post-process")
        toggle(a == "toggle-post-process", true);
    else if (a == "show") {
        ui->showNormal();
        ui->raise();
        ui->activateWindow();
    }
}
QString Session::tempAudio() const {
    const auto d = QDir(QDir(db->dataDir()).filePath("temp"));
    if (QFileInfo(d.path()).isSymLink() || !d.exists())
        return {};
    return d.filePath(QUuid::createUuid().toString(QUuid::WithoutBraces) + ".wav");
}
bool Session::yieldingFile() const {
    return !current.spoken && !current.id.isEmpty() &&
           (phase == "transcribing" || phase == "postprocessing");
}
void Session::yieldFile() {
    // Imported originals are never edited. Restart the interrupted iteration
    // from its original only after the foreground dictation has finished.
    const Task interrupted = current;
    ++generation;
    post.cancel();
    release();
    queue.prepend(interrupted);
    queueState(interrupted, "queued", "等待当前听写结束后继续");
    phase = "idle"; // keep native hotkey and captured target for this same press
}
void Session::toggle(bool ai, bool focus) {
    if (phase == "recording") {
        stopRecord();
        return;
    }
    if (yieldingFile())
        yieldFile();
    if (phase == "saving" && !current.spoken && focus) {
        manualAfterSave = !manualAfterSave;
        manualAfterSaveAi = ai;
        if (manualAfterSave)
            io->captureTarget();
        ui->setActivity("saving",
                        manualAfterSave ? "正在提交文件记录，随后优先听写" : "正在提交文件记录", -1);
        return;
    }
    if (!idle()) {
        ui->showError("当前任务尚未完成，可以先取消。");
        return;
    }
    if (models->path(models->activeId()).isEmpty()) {
        fail("请先在模型页面下载或导入识别模型，然后选择使用。");
        return;
    }
    if (focus)
        io->captureTarget();
    io->cancelPendingOutput();
    ++generation;
    current = {{}, 0, true, ai};
    modelId = models->activeId();
    memoryOnly = db->value("history_limit", 5).toInt() == 0;
    scratch = memoryOnly ? QString() : tempAudio();
    if (!memoryOnly && scratch.isEmpty()) {
        fail("程序旁的 Data/temp 不可用。");
        return;
    }
    QString err;
    if (!io->startRecording(scratch, db->value("input_device").toString(), &err)) {
        fail(err);
        return;
    }
    state("recording", "正在聆听，再次触发即可结束");
    startLive();
    log("已开始听写");
}
void Session::stopRecord() {
    if (phase != "recording")
        return;
    QString e;
    if (!io->requestStopRecording(&e)) {
        if (phase == "recording")
            fail(e);
        return;
    }
    if (phase == "recording" && db->value("extra_recording_buffer_ms", 0).toInt() > 0)
        ui->setActivity("recording", "正在收尾录音，可取消", -1);
}
void Session::completeRecording(bool ok, const QString &error) {
    if (phase != "recording")
        return;
    if (!ok) {
        fail(error);
        return;
    }
    state("transcribing", "正在准备本地识别");
    if (live) {
        waitingLive = true;
        const auto token=generation;
        const QPointer<QProcess> finalizing=live;
        live->closeWriteChannel();
        QTimer::singleShot(120000,this,[this,token,finalizing]{
            if(token!=generation || !waitingLive || !finalizing || finalizing!=live) return;
            stopLive();
            log("实时识别长时间没有给出最终结果，改用原始录音离线重试。","warning");
            launch(scratch);
        });
    } else
        launch(scratch);
}
void Session::addFiles(const QStringList &files) {
    int accepted = 0;
    for (const auto &f : files) {
        if (queue.size() >= 1000)
            break;
        if (QFileInfo(f).isFile()) {
            Task t{QFileInfo(f).absoluteFilePath(), 0, false, false,
                   QUuid::createUuid().toString(QUuid::WithoutBraces)};
            queue.enqueue(t);
            queueState(t, "queued", "等待处理");
            ++accepted;
        }
    }
    if (!accepted) {
        ui->showError("未加入文件：请选择可读音频文件。");
        return;
    }
    log(QString("文件转录：已加入 %1 个，等待 %2 个。").arg(accepted).arg(queue.size()));
    next();
}
void Session::next() {
    if (!idle())
        return;
    if (io->drainPendingHotkey()) {
        manualAfterSave = false;
        return;
    }
    if (manualAfterSave) {
        manualAfterSave = false;
        toggle(manualAfterSaveAi, false);
        return;
    }
    if (queue.isEmpty())
        return;
    if (models->path(models->activeId()).isEmpty()) {
        int n = queue.size();
        while (!queue.isEmpty()) {
            auto t = queue.dequeue();
            retryable.insert(t.id, t);
            queueState(t, "failed", "未选择模型");
        }
        fail(QString("未选择已安装的识别模型；未执行 %1 个文件。").arg(n));
        return;
    }
    ++generation;
    current = queue.dequeue();
    queueState(current, "running", "正在解码");
    modelId = models->activeId();
    prepare();
}
void Session::prepare() {
    scratch = tempAudio();
    if (scratch.isEmpty()) {
        fail("程序旁的 Data/temp 不可用。");
        return;
    }
    state(
        "transcribing",
        QString("正在解码 %1（后续 %2 项）").arg(QFileInfo(current.file).fileName()).arg(queue.size()));
    auto stop = std::make_shared<std::atomic_bool>(false);
    stopDecode = stop;
    const auto id = generation;
    auto *w = new QFutureWatcher<vox::Prepared>(this);
    const auto tmp = scratch;
    connect(w, &QFutureWatcher<vox::Prepared>::finished, this, [this, w, id, tmp] {
        const auto r = w->result();
        w->deleteLater();
        if (id != generation) {
            QFile::remove(tmp);
            return;
        }
        stopDecode.reset();
        if (!r.error.isEmpty())
            fail(r.error);
        else
            launch(r.name);
    });
    w->setFuture(QtConcurrent::run(vox::normalize, current.file, scratch, stop));
}
QString Session::workerPath() {
    return QDir(QCoreApplication::applicationDirPath())
        .filePath(
#ifdef Q_OS_WIN
            "VoxKeyEngine.exe"
#else
            "VoxKeyEngine"
#endif
        );
}
QStringList Session::arguments(Store *s, const QString &model, const QString &input,
                               const QString &chosenId, bool liveMode) {
    ModelLibrary aux(s);
    const auto chosen = aux.entry(chosenId.isEmpty() ? aux.activeId() : chosenId);
    const auto lid = aux.installedAux("langid");
    const auto detector = lid.isEmpty() ? QStringList() : aux.detectorLanguages();
    const auto selection = voxlang::resolve(chosen, s->value("selected_language", "auto").toString(),
        stringList(s->value("spoken_languages")), detector,
        s->value("language_detection", "when_needed").toString() == "always", liveMode ||
        chosen["capabilities"].toObject()["streaming"].toBool());
    QStringList a{"--model",    model,
                  "--input",    input,
                  "--language", selection.language,
                  "--backend",  s->value("transcribe_backend", "auto").toString(),
                  "--json"};
    const int explicitDevice = s->value("transcribe_device_index", -1).toInt();
    if (explicitDevice >= 0)
        a << "--device" << QString::number(explicitDevice);
    const auto caps = chosen["capabilities"].toObject();
    if (s->value("translate_to_english", false).toBool() && caps["translate"].toBool())
        a << "--translate";
    if (!s->value("long_form_chunking", true).toBool())
        a << "--no-long-form";
    const int n = s->value("transcribe_threads", 0).toInt();
    if (n > 0)
        a << "--threads" << QString::number(qMin(n, 64));
    const auto vad = aux.installedAux("vad");
    if (s->value("vad_enabled", true).toBool()) {
        const bool earshot = s->value("vad_backend", "silero").toString() == "earshot";
        if (earshot)
            a << "--vad-backend" << "earshot" << "--vad-model"
              << QDir(s->dataDir()).filePath("models/earshot-v1.2.2.weights");
        else if (!vad.isEmpty())
            a << "--vad-model" << vad;
    }
    if (selection.useDetector) {
        a << "--langid-model" << lid << "--langid-seconds"
          << QString::number(qBound(2, s->value("language_detection_window_secs", 5).toInt(), 30));
        if (s->value("language_detection", "when_needed").toString() == "when_needed")
            a << "--langid-when-needed";
        for (const auto &code : selection.allowed)
            a << "--allow-language" << code;
    }
    for (auto word : stringList(s->value("custom_words"))) {
        word = word.trimmed();
        if (!word.isEmpty())
            a << "--hint-word" << word;
    }
    return a;
}
void Session::launch(const QString &wav, bool cpuFallback, bool single) {
    const auto model = models->path(modelId);
    if (model.isEmpty()) {
        fail("识别模型文件不存在。");
        return;
    }
    if (!QFileInfo::exists(workerPath())) {
        fail("缺少 VoxKeyEngine，请解压完整便携包。");
        return;
    }
    state("transcribing", cpuFallback ? "GPU 不可用，正在使用 CPU" : "正在本地识别");
    auto a = arguments(db, model, wav);
    const auto retire = db->value("model_unload_timeout", "min5").toString();
    if (!cpuFallback && !single && retire != "immediately") {
        const QHash<QString, int> limits{{"never", -1},     {"sec15", 15000},  {"min2", 120000},
                                         {"min5", 300000},  {"min10", 600000}, {"min15", 900000},
                                         {"hour1", 3600000}};
        warm.run(workerPath(), a, wav, pcm, memoryOnly, generation, limits.value(retire, 300000));
        return;
    }
    if (memoryOnly) {
        int idx = a.indexOf("--input");
        a.removeAt(idx + 1);
        a[idx] = "--pcm-stdin";
    }
    if (cpuFallback) {
        a[a.indexOf("--backend") + 1] = "cpu";
        const int device = a.indexOf("--device");
        if (device >= 0) {
            a.removeAt(device + 1);
            a.removeAt(device);
        }
    }
    const auto backend = a.value(a.indexOf("--backend") + 1);
    const auto job = generation;
    auto *p = new QProcess(this);
    worker = p;
    auto *deadline = new QTimer(p);
    deadline->setSingleShot(true);
    deadline->setInterval(600000);
    connect(deadline, &QTimer::timeout, this, [this, p, job, backend, cpuFallback, wav] {
        if (p != worker || job != generation)
            return;
        worker = nullptr;
        p->disconnect(this);
        p->kill();
        p->waitForFinished(1500);
        p->deleteLater();
        if (!cpuFallback && backend != "cpu") {
            log("加速识别超过十分钟没有进度，重试 CPU。", "warning");
            launch(wav, true, true);
        } else
            fail("本地识别连续十分钟没有进度，已停止子进程。可更换较小模型后重试。");
    });
    connect(p, &QProcess::started, deadline, qOverload<>(&QTimer::start));
    auto lines = QSharedPointer<QByteArray>::create();
    auto tail = QSharedPointer<QByteArray>::create(), events = QSharedPointer<QByteArray>::create();
    connect(p, &QProcess::readyReadStandardError, this, [this, p, job, tail, events, deadline] {
        auto b = p->readAllStandardError();
        if (job != generation)
            return;
        tail->append(b);
        if (tail->size() > 16384)
            *tail = tail->right(16384);
        *events += b;
        if (events->size() > 65536)
            *events = events->right(65536);
        int nl;
        while ((nl = events->indexOf('\n')) >= 0) {
            const auto ev = QJsonDocument::fromJson(events->left(nl)).object();
            events->remove(0, nl + 1);
            const auto total = ev["totalSamples"].toDouble();
            if (total > 0) {
                deadline->start();
                int pct = qBound(0, int(100 * ev["doneSamples"].toDouble() / total), 100);
                state("transcribing", "正在本地识别", pct);
                queueState(current, "running", "本地语音识别", pct);
            }
        }
    });
    connect(p, &QProcess::readyReadStandardOutput, this, [p, lines] {
        lines->append(p->readAllStandardOutput());
        if (lines->size() > 16 * 1024 * 1024)
            p->kill();
    });
    connect(p, &QProcess::errorOccurred, this, [this, job, p](QProcess::ProcessError e) {
        if (job == generation && p == worker && e == QProcess::FailedToStart)
            fail("无法启动识别子进程：" + p->errorString());
    });
    connect(p, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            [this, p, job, lines, tail, wav, cpuFallback, backend](int code, QProcess::ExitStatus st) {
                if (job != generation || p != worker)
                    return;
                worker = nullptr;
                lines->append(p->readAllStandardOutput());
                tail->append(p->readAllStandardError());
                p->deleteLater();
                if (st != QProcess::NormalExit || code != 0) {
                    const auto why = lastReason(*tail);
                    if (!cpuFallback && backend != "cpu" &&
                        (why.contains("GPU", Qt::CaseInsensitive) ||
                         why.contains("backend", Qt::CaseInsensitive) || st == QProcess::CrashExit)) {
                        log("加速引擎不可用，改用 CPU。");
                        launch(wav, true);
                        return;
                    }
                    fail(why.isEmpty() ? "本地识别进程异常退出。" : why);
                    return;
                }
                const QJsonObject out = QJsonDocument::fromJson(*lines).object();
                QString t = out["text"].toString().trimmed();
                if (t.isEmpty()) {
                    fail("没有识别到可用语音。");
                    return;
                }
                acceptTranscript(t, out["language"].toString(), out["languageSource"].toString(),
                                 out["translated"].toBool());
            });
    if (memoryOnly)
        connect(p, &QProcess::started, this, [this, p] {
            p->write(pcm);
            p->closeWriteChannel();
        });
    p->setProgram(workerPath());
    p->setArguments(a);
    p->start();
}
namespace {
QVariantMap tidySettings(Store *s) {
    QVariantMap m;
    for (const auto &k : QStringList{"translate_to_english", "selected_language", "custom_words",
                                     "word_correction_threshold", "filler_word_removal_enabled",
                                     "custom_filler_words", "chinese_script"}) {
        auto v = s->value(k);
        if (v.isValid())
            m[k] = v;
    }
    return m;
}
QString tidyFrom(const QVariantMap *s, QString t, QString language, const std::atomic_bool *stop);
} // namespace
void Session::acceptTranscript(const QString &t, const QString &language, const QString &source,
                               bool translated) {
    if (t.trimmed().isEmpty()) {
        fail("没有识别到可用语音。");
        return;
    }
    const auto token = generation;
    details = HistoryDetails{};
    details.postRequested = current.ai;
    if (!current.spoken && !current.history)
        details.sourceName = QFileInfo(current.file).fileName();
    details.language = (language == "auto" || language == "unknown") ? QString() : language;
    if (!details.language.isEmpty()) {
        if (source == "selected")
            details.languageSource = "selected";
        else if (source == "model" || source == "detected" || source == "single")
            details.languageSource = source;
    }
    // A translation reports English output, not necessarily English input.
    // Keep the identified input and the separately reported translation flag.
    details.translated = translated;
    const auto textLanguage = translated ? QStringLiteral("en") : language;
    const auto options = tidySettings(db);
    state("postprocessing", "正在整理文本");
    auto stop = std::make_shared<std::atomic_bool>(false);
    stopText = stop;
    auto *watch = new QFutureWatcher<QString>(this);
    connect(watch, &QFutureWatcher<QString>::finished, this, [this, token, watch] {
        const auto result = watch->result();
        watch->deleteLater();
        if (token != generation)
            return;
        stopText.reset();
        original = result;
        details.rawText = original;
        if (current.spoken)
            post.process(original, current.ai, token);
        else
            finish(original, {});
    });
    watch->setFuture(QtConcurrent::run(
        [options, t, textLanguage, stop] { return tidyFrom(&options, t, textLanguage, stop.get()); }));
}
QString Session::tidy(Store *s, QString t, QString language) {
    const auto opts = tidySettings(s);
    return tidyFrom(&opts, t, language, nullptr);
}
namespace {
QString tidyFrom(const QVariantMap *s, QString t, QString language, const std::atomic_bool *stop) {
    // Prefer the worker's output language over a stale preference for a different model.
    if (language.isEmpty() || language == "auto")
        language = s->value("selected_language", "auto").toString();
    t = voxApplyVocabulary(t, stringList(s->value("custom_words")),
                           s->value("word_correction_threshold", .18).toDouble(), stop);
    if (stop && stop->load())
        return {};
    if (s->value("filler_word_removal_enabled", true).toBool()) {
        auto words = stringList(s->value("custom_filler_words"));
        if (words.isEmpty())
            words = voxFillerDefaults(language);
        for (auto w : words) {
            w = w.trimmed();
            if (w.isEmpty())
                continue;
            auto rx = QRegularExpression("(?<![\\p{L}\\p{N}])" + QRegularExpression::escape(w) +
                                             "(?![\\p{L}\\p{N}])",
                                         QRegularExpression::CaseInsensitiveOption |
                                             QRegularExpression::UseUnicodePropertiesOption);
            t.remove(rx);
        }
        t.replace(QRegularExpression("[ \\t]{2,}"), " ");
    }
    return voxChineseText(t.trimmed(), s->value("chinese_script", voxChineseDefault()).toString(),
                          language);
}
} // namespace
QVariantMap Session::outputOptions() const {
    QVariantMap o;
    for (const auto &k :
         QStringList{"paste_method", "clipboard_handling", "paste_delay_ms", "paste_delay_after_ms",
                     "append_trailing_space", "auto_submit", "auto_submit_key", "external_script_path",
                     "reliable_paste", "typing_tool"}) {
        auto v = db->value(k);
        if (v.isValid())
            o.insert(k, v);
    }
    return o;
}
void Session::finish(const QString &text, const QString &warning) {
    if (text.isEmpty()) {
        fail("处理后没有可用文字。");
        return;
    }
    ui->setResult(text);
    if (!warning.isEmpty())
        ui->showError(warning);
    const auto job = generation;
    if (!current.spoken && !current.history) {
        state("saving", "正在保存文件转录历史");
        auto *w = new QFutureWatcher<QString>(this);
        connect(w, &QFutureWatcher<QString>::finished, this, [this, w, job, text] {
            QString err = w->result();
            w->deleteLater();
            afterSaved(text, job, err.isEmpty(), err);
        });
        // Keep only the normalized audio, not an entire source video. The job
        // owns this generated scratch until SQLite and its managed copy commit.
        const auto file = scratch, model = modelId;
        scratch.clear();
        const auto meta = details;
        w->setFuture(QtConcurrent::run([file, text, model, meta]() {
            struct Cleanup {
                QString p;
                ~Cleanup() { QFile::remove(p); }
            } owned{file};
            Store local;
            QString err;
            if (!local.open(&err))
                return err;
            if (local.addDetailedHistory(text, file, true, model, meta) < 0)
                return local.lastError();
            return QString();
        }));
        return;
    }
    bool ok = current.history > 0
                  ? db->updateDetailedTranscript(current.history, text, modelId, details)
                  : db->addDetailedHistory(text, scratch, false, modelId, details) >= 0;
    afterSaved(text, job, ok, db->lastError());
}
void Session::afterSaved(const QString &text, quint64 job, bool ok, QString err) {
    if (job != generation)
        return;
    if (!ok)
        ui->showError("文本可复制，但写入历史失败：" + err);
    ui->refreshHistory();
    queueState(current, ok ? "done" : "failed", ok ? "转录完成" : err, 100);
    log(current.spoken ? "听写识别完毕。" : "文件识别完毕。");
    if (current.spoken) {
        state("output", "正在输出到原窗口");
        QString e;
        if (io->outputText(text, outputOptions(), &e))
            return;
        ui->showError(e + "；可在主窗口复制结果。");
    }
    release();
    state("idle", queue.isEmpty() ? "已完成" : "准备处理下一项");
    QTimer::singleShot(0, this, &Session::next);
}
void Session::release() {
    if (stopText) {
        stopText->store(true);
        stopText.reset();
    }
    stopLive();
    if (warm.busy())
        warm.stop();
    pcm.clear();
    memoryOnly = false;
    if (stopDecode) {
        stopDecode->store(true);
        stopDecode.reset();
    }
    if (worker) {
        auto p = worker;
        worker = nullptr;
        p->disconnect(this);
        p->kill();
        p->waitForFinished(1500);
        p->deleteLater();
    }
    if (!scratch.isEmpty()) {
        QFile::remove(scratch);
        scratch.clear();
    }
    current = {};
    original.clear();
    details = HistoryDetails{};
}
void Session::fail(const QString &err) {
    io->cancelPendingOutput();
    if (!current.id.isEmpty()) {
        retryable.insert(current.id, current);
        queueState(current, "failed", err);
    }
    ++generation;
    if (phase == "recording")
        io->cancelRecording();
    post.cancel();
    release();
    state("error", err);
    ui->showError(err);
    log("操作未完成：" + err.left(230), "error");
    QTimer::singleShot(0, this, &Session::next);
}
void Session::cancel() {
    manualAfterSave = false;
    io->clearPendingHotkey();
    if (phase == "saving") {
        while (!queue.isEmpty()) {
            auto t = queue.dequeue();
            queueState(t, "cancelled", "已取消");
        }
        ui->showError("其余任务已取消；当前记录已经在写入，完成后停止。");
        return;
    }
    ++generation;
    io->cancelPendingOutput();
    io->cancelRecording();
    post.cancel();
    const int waiting = queue.size();
    while (!queue.isEmpty()) {
        auto t = queue.dequeue();
        queueState(t, "cancelled", "已取消");
    }
    queueState(current, "cancelled", "已取消");
    release();
    state("idle", "已取消");
    log(QString("已取消当前任务及 %1 个等待项。").arg(waiting));
}
