#include "models.h"
#include "languagepolicy.h"
#include "recommendations.h"
#include <QLocale>
#include <algorithm>
#include <QCryptographicHash>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QProcess>
#include <QCoreApplication>
#include <QTimer>
#include <QtConcurrent/QtConcurrentRun>
#include <QResource>
#include <QSet>
#ifdef Q_OS_WIN
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <cstdio>
#endif
static void catalogResource() { Q_INIT_RESOURCE(catalog); }
namespace {
bool leaf(const QString &s) {
    return !s.isEmpty() && s != "." && s != ".." && !s.contains('/') && !s.contains('\\') &&
           !s.contains(':');
}
bool noLink(const QString &p) {
    const QFileInfo f(p);
    return !f.isSymLink() && (!f.exists() || f.isFile());
}
QJsonObject asset(const QJsonObject &o) {
    return o["files"].toObject().value(o["quant"].toString()).toObject();
}
QString byteSize(qint64 n) {
    return n >= 1073741824 ? QString::number(n / 1073741824., 'f', 2) + " GiB"
                           : QString::number(n / 1048576., 'f', 1) + " MiB";
}
} // namespace
ModelLibrary::ModelLibrary(Store *s, QObject *p, QNetworkAccessManager *transport)
    : QObject(p), db(s), root(QDir(s->dataDir()).filePath("models")), testTransport(transport) {
    static const bool registered = []() {
        catalogResource();
        return true;
    }();
    Q_UNUSED(registered);
    QFile f(":/voxkey/catalog.json");
    if (f.open(QIODevice::ReadOnly)) {
        catalog = QJsonDocument::fromJson(f.readAll()).object();
        records = catalog["models"].toArray();
    }
    const auto q = s->value("model_quantizations").toMap();
    for (auto it = q.constBegin(); it != q.constEnd(); ++it)
        variants.insert(it.key(), it.value().toString());
    refreshRetired();
}
void ModelLibrary::refreshRetired() {
    retiredByReplacement.clear();
    installedNames.clear();
    if (!safeRoot())
        return;
    const auto names = root.entryList(QDir::Files | QDir::NoSymLinks);
    for (const auto &n : names)
        installedNames.insert(n);
    for (const auto &item : voxRetiredModels(catalog, root.absolutePath()))
        if (!item.replacementId.isEmpty())
            retiredByReplacement[item.replacementId] << item.presentLeafNames;
}
ModelLibrary::~ModelLibrary() {
    if (cancelJob)
        cancelJob->store(true);
    if (current) {
        current->disconnect(this);
        current->abort();
    }
}
bool ModelLibrary::safeRoot() const {
    const QFileInfo d(root.absolutePath()), base(db->dataDir());
    return d.exists() && d.isDir() && !d.isSymLink() && !base.isSymLink() &&
           QDir::cleanPath(d.canonicalFilePath()) ==
               QDir::cleanPath(QDir(base.canonicalFilePath()).filePath("models"));
}
QString ModelLibrary::activeId() const { return db->value("selected_model").toString(); }
QString ModelLibrary::installedAux(const QString &role) const {
    for (const auto &v : records) {
        const auto o = v.toObject();
        if (o["role"].toString() == role) {
            auto p = path(o["id"].toString());
            if (!p.isEmpty())
                return p;
        }
    }
    return {};
}
QStringList ModelLibrary::detectorLanguages() const {
    return voxlang::codes(entry(catalog["languageDetector"].toString()));
}
bool ModelLibrary::busy() const { return !transfer.isEmpty(); }
QString ModelLibrary::destination(const QJsonObject &o) const {
    const auto name =
        o.contains("localFile") ? o["localFile"].toString() : asset(o)["filename"].toString();
    return safeRoot() && leaf(name) ? root.filePath(name) : QString();
}
QJsonObject ModelLibrary::entry(const QString &id) const {
    for (const auto &v : records)
        if (v.toObject()["id"].toString() == id) {
            auto r = v.toObject();
            auto q = variants.value(id, r["quant"].toString());
            const auto files = r["files"].toObject();
            if (!variants.contains(id) &&
                !installedNames.contains(files[q].toObject()["filename"].toString())) {
                for (const auto &v :
                     QStringList{"Q8_0", "Q6_K", "Q5_K_M", "Q4_K_M", "F16", "BF16", "F32"})
                    if (files.contains(v) &&
                        installedNames.contains(files[v].toObject()["filename"].toString())) {
                        q = v;
                        break;
                    }
            }
            if (r["files"].toObject().contains(q))
                r["quant"] = q;
            return r;
        }
    if (id.startsWith("local:")) {
        const auto n = id.mid(6);
        if (leaf(n) &&
            (n.endsWith(".gguf", Qt::CaseInsensitive) || n.endsWith(".bin", Qt::CaseInsensitive))) {
            const auto caps = QJsonObject::fromVariantMap(db->value("model_caps/" + id).toMap());
            return QJsonObject{{"id", id},
                               {"name", n},
                               {"role", "asr"},
                               {"localFile", n},
                               {"family", caps["family"].toString("手动导入")},
                               {"languages", caps["languages"]},
                               {"capabilities", caps}};
        }
    }
    return {};
}
QString ModelLibrary::path(const QString &id) const {
    const auto p = destination(entry(id));
    return !p.isEmpty() && noLink(p) && QFileInfo(p).isFile() ? p : QString();
}
QJsonArray ModelLibrary::rows() const {
    const auto lang = voxlang::preferences(db->value("spoken_languages").toStringList(),
                                           db->value("selected_language", "auto").toString());
    const bool tier =
        acceleratedAvailable && db->value("transcribe_backend", "auto").toString() != "cpu";
    if (!ranked || lang != lastLanguages || tier != lastTier) {
        ranked = true;
        lastLanguages = lang;
        lastTier = tier;
        badges = voxRecommendations(catalog, lang, tier);
        statuses = voxRecommendationStatus(catalog, lang);
        ordering = voxRecommendationOrder(catalog, lang, tier);
    }
    QJsonArray out;
    const bool okRoot = safeRoot();
    const auto selected = activeId();
    QSet<QString> known;
    auto append = [&](QJsonObject r) {
        const auto id = r["id"].toString(), name = r.contains("localFile")
                                                       ? r["localFile"].toString()
                                                       : asset(r)["filename"].toString();
        if (!leaf(name))
            return;
        const auto p = root.filePath(name);
        const auto f = QFileInfo(p);
        const auto file = asset(r);
        qint64 n = qint64(file["size"].toDouble(f.size()));
        known.insert(f.fileName());
        r["bytes"] = double(n);
        r["size"] = byteSize(n);
        r["language"] = r["languages"].toArray().toVariantList().isEmpty()
                            ? QString()
                            : r["languages"].toVariant().toStringList().join(", ");
        r["installed"] = okRoot && f.isFile() && !f.isSymLink();
        r["active"] = id == selected && r["installed"].toBool();
        const auto stamp =
            r["installed"].toBool() ? db->value("verified_model/" + name).toString() : QString();
        r["outdated"] = r["installed"].toBool() && !file.isEmpty() &&
                        (f.size() != n || (!stamp.isEmpty() && stamp != file["sha256"].toString()));
        r["downloadProgress"] = id == transfer ? percent : -1;
        if (retiredByReplacement.contains(id)) {
            r["retiredFiles"] = QJsonArray::fromStringList(retiredByReplacement.value(id));
            r["description"] = r["description"].toString() + " · 检测到已停用的模型：" +
                               retiredByReplacement.value(id).join(", ") +
                               "；可改用此版本。旧文件不会自动删除。";
        }
        r["downloading"] = id == transfer;
        r["badges"] = QJsonArray::fromStringList(badges.value(id));
        r["recommendationStatus"] = statuses.value(id);
        r["estimatedSeconds"] = voxEstimatedWaitSeconds(catalog, id, tier);
        const auto ix = ordering.indexOf(id);
        r["recommendationOrder"] = ix < 0 ? 10000 : ix;
        out.append(r);
    };
    for (const auto &v : records) {
        auto r = entry(v.toObject()["id"].toString());
        append(r);
        const auto vars = r["files"].toObject();
        for (const auto &vv : vars)
            known.insert(vv.toObject()["filename"].toString());
    }
    if (safeRoot())
        for (const auto &n :
             root.entryList({"*.bin", "*.gguf"}, QDir::Files | QDir::NoSymLinks, QDir::Name))
            if (!known.contains(n))
                append(entry("local:" + n));
    QVector<QJsonObject> sorted;
    sorted.reserve(out.size());
    for (const auto &v : out)
        sorted << v.toObject();
    std::stable_sort(sorted.begin(), sorted.end(), [](const QJsonObject &a, const QJsonObject &b) {
        return a["recommendationOrder"].toInt() < b["recommendationOrder"].toInt();
    });
    QJsonArray arranged;
    for (const auto &v : sorted)
        arranged << v;
    return arranged;
}
void ModelLibrary::action(const QString &a, const QString &id) {
    if (a == "refresh") {
        refreshRetired();
        emit changed();
        return;
    }
    if (a == "cancel") {
        if (transfer.isEmpty() || (!id.isEmpty() && id != transfer))
            return;
        if (cancelJob)
            cancelJob->store(true);
        if (current)
            current->abort();
        return;
    }
    if (!safeRoot()) {
        emit message("模型目录不可用或是链接，未更改模型。");
        return;
    }
    if (a == "unload") {
        db->setValue("selected_model", "");
        emit changed();
        return;
    }
    if (busy()) {
        emit message("已有模型操作进行中，请先完成或取消。");
        return;
    }
    if (a == "import") {
        if (!QFileInfo(id).isFile() || QFileInfo(id).isSymLink()) {
            emit message("请选择本地模型文件。");
            return;
        }
        verify("import", id, true);
        return;
    }
    const auto e = entry(id);
    if (e.isEmpty()) {
        emit message("模型不存在。");
        return;
    }
    if (a.startsWith("quant/")) {
        auto q = a.mid(6);
        if (!e["files"].toObject().contains(q)) {
            emit message("此模型不含所选量化。");
            return;
        }
        if (e["quant"].toString() != q) {
            if (activeId() == id)
                db->setValue("selected_model", "");
            variants[id] = q;
            QVariantMap m;
            for (auto it = variants.cbegin(); it != variants.cend(); ++it)
                m.insert(it.key(), it.value());
            db->setValue("model_quantizations", m);
        }
        emit changed();
        return;
    }
    if (a == "download" || a == "update") {
        download(id);
        return;
    }
    if (a == "select") {
        if (path(id).isEmpty() || e["role"].toString() != "asr") {
            emit message("请选择已安装的语音识别模型；辅助模型不能用于听写。");
            return;
        }
        if (id.startsWith("local:")) {
            const auto file = path(id);
            auto *p = new QProcess(this);
            const auto exe = QDir(QCoreApplication::applicationDirPath())
                                 .filePath(
#ifdef Q_OS_WIN
                                     "VoxKeyEngine.exe"
#else
                                     "VoxKeyEngine"
#endif
                                 );
            if (!QFileInfo::exists(exe)) {
                p->deleteLater();
                emit message("无法验证本地模型：缺少 VoxKeyEngine。");
                return;
            }
            transfer = id;
            emit changed();
            p->setStandardErrorFile(QProcess::nullDevice());
            connect(p, &QProcess::errorOccurred, this, [this, p](QProcess::ProcessError e) {
                if (e == QProcess::FailedToStart) {
                    p->deleteLater();
                    reset();
                    emit message("无法启动模型检查。");
                }
            });
            connect(p, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
                    [this, p, id](int code, QProcess::ExitStatus st) {
                        auto caps = QJsonDocument::fromJson(p->readAllStandardOutput()).object();
                        p->deleteLater();
                        reset();
                        if (code || st != QProcess::NormalExit || !caps["asr"].toBool()) {
                            emit message("此文件不是本引擎可用的语音识别模型，未启用。");
                            return;
                        }
                        db->setValue("selected_model", id);
                        db->setValue("model_caps/" + id, caps.toVariantMap());
                        emit changed();
                    });
            QTimer::singleShot(10000, p, [p] {
                if (p->state() != QProcess::NotRunning)
                    p->kill();
            });
            p->start(exe, QStringList{"--probe", "--model", file, "--json"});
            return;
        }
        db->setValue("selected_model", id);
        emit changed();
        return;
    }
    if (a == "remove") {
        const auto p = path(id);
        if (p.isEmpty() || !QFile::remove(p)) {
            emit message("模型未删除，请检查目录权限。");
            return;
        }
        if (activeId() == id)
            db->setValue("selected_model", "");
        refreshRetired();
        emit changed();
        return;
    }
}
void ModelLibrary::reset() {
    if (current) {
        current->deleteLater();
        current = nullptr;
    }
    if (part.isOpen())
        part.close();
    transfer.clear();
    cancelJob.clear();
    refreshRetired();
    percent = -1;
    emit changed();
}
void ModelLibrary::download(const QString &id) {
    const auto e = entry(id), f = asset(e);
    const auto p = destination(e);
    if (f["sha256"].toString().size() != 64 || p.isEmpty() || !noLink(p) || !noLink(p + ".part")) {
        emit message("不能下载：目标已存在、无校验值或路径不可写。");
        return;
    }
    const qint64 total = qint64(f["size"].toDouble());
    part.setFileName(p + ".part");
    if (!part.open(QIODevice::ReadWrite)) {
        emit message("不能写入模型缓存：" + part.errorString());
        return;
    }
    qint64 offset = part.size();
    if (offset > total) {
        part.resize(0);
        offset = 0;
    }
    if (offset == total) {
        part.close();
        verify(id, p + ".part", false);
        return;
    }
    QString mirror =
        db->value("model_download_base_url", "https://huggingface.co").toString().trimmed();
    if (mirror.isEmpty())
        mirror = "https://huggingface.co";
    QUrl endpoint(mirror);
    if (!endpoint.isValid() || endpoint.scheme() != "https" || endpoint.host().isEmpty() ||
        !endpoint.userInfo().isEmpty() || endpoint.hasQuery() || endpoint.hasFragment()) {
        part.close();
        emit message("模型镜像需要有效的 HTTPS 地址，不能含凭据或查询参数。");
        return;
    }
    auto base = endpoint.path();
    while (base.endsWith('/'))
        base.chop(1);
    endpoint.setPath(base + "/" + e["repository"].toString() + "/resolve/" + e["revision"].toString() +
                     "/" + f["filename"].toString());
    const auto url = endpoint;
    QNetworkRequest req(url);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                     QNetworkRequest::NoLessSafeRedirectPolicy);
    if (offset)
        req.setRawHeader("Range", "bytes=" + QByteArray::number(offset) + "-");
    transfer = id;
    percent = int(offset * 100 / qMax<qint64>(total, 1));
    headerOK = false;
    failure.clear();
    auto *r = (testTransport ? testTransport : &net)->get(req);
    current = r;
    r->setReadBufferSize(512 * 1024);
    emit changed();
    auto drain = [this, r, offset, total]() {
        if (r != current || r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() / 100 != 2)
            return;
        if (!headerOK) {
            const int status = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (status == 206 &&
                r->rawHeader("Content-Range").startsWith("bytes " + QByteArray::number(offset) + "-")) {
                if (!part.seek(offset))
                    failure = "无法定位续传位置";
            } else if (status == 200) {
                if (!part.resize(0) || !part.seek(0))
                    failure = "无法重新开始下载";
            } else
                failure = "服务器返回了无效的续传范围";
            headerOK = failure.isEmpty();
        }
        while (failure.isEmpty() && r->bytesAvailable()) {
            auto b = r->read(256 * 1024);
            if (b.isEmpty())
                break;
            if (part.pos() + b.size() > total || part.write(b) != b.size())
                failure = "模型下载超过预期或磁盘空间不足";
        }
        if (!failure.isEmpty()) {
            r->abort();
            return;
        }
        int next = int(part.pos() * 100 / qMax<qint64>(1, total));
        if (next != percent) {
            percent = next;
            emit changed();
        }
    };
    connect(r, &QIODevice::readyRead, this, drain);
    connect(r, &QNetworkReply::finished, this, [this, id, p, r, drain]() {
        if (current != r)
            return;
        drain();
        part.close();
        QString why = failure;
        if (why.isEmpty() && r->error() != QNetworkReply::NoError)
            why = r->errorString();
        if (!why.isEmpty() || !headerOK) {
            if (why.isEmpty())
                why = "响应异常";
            reset();
            emit message("模型下载未完成，已保留可续传部分：" + why);
            return;
        }
        current = nullptr;
        r->deleteLater();
        verify(id, p + ".part", false);
    });
}
void ModelLibrary::verify(const QString &id, const QString &source, bool importing) {
    if (importing && !(source.endsWith(".gguf", Qt::CaseInsensitive) ||
                       source.endsWith(".bin", Qt::CaseInsensitive))) {
        emit message("请选择 .gguf 或 .bin 模型");
        return;
    }
    const auto out = importing ? root.filePath(QFileInfo(source).fileName()) : destination(entry(id));
    auto f = asset(entry(id));
    if (importing) {
        const auto name = QFileInfo(source).fileName();
        for (const auto &r : records) {
            const auto fs = r.toObject()["files"].toObject();
            for (const auto &v : fs)
                if (v.toObject()["filename"].toString() == name) {
                    f = v.toObject();
                    break;
                }
            if (!f.isEmpty())
                break;
        }
    }
    const QByteArray expected = f["sha256"].toString().toLatin1();
    const qint64 size = qint64(f["size"].toDouble());
    if (out.isEmpty() || !noLink(out)) {
        reset();
        emit message("目标路径不可用。");
        return;
    }
    transfer = id;
    cancelJob.reset(new std::atomic_bool(false));
    auto stop = cancelJob;
    auto *w = new QFutureWatcher<QString>(this);
    connect(w, &QFutureWatcher<QString>::finished, this, [this, w, importing, out, expected] {
        auto err = w->result();
        if (err.isEmpty() && !expected.isEmpty())
            db->setValue("verified_model/" + QFileInfo(out).fileName(), QString::fromLatin1(expected));
        w->deleteLater();
        reset();
        emit message(err.isEmpty() ? (importing ? "模型已导入。" : "模型完整性已验证，可以使用。")
                                   : err);
    });
    w->setFuture(QtConcurrent::run([source, out, expected, size, importing, stop]() -> QString {
        QFile in(source);
        if (!in.open(QIODevice::ReadOnly))
            return in.errorString();
        const bool same = QFileInfo(source).canonicalFilePath() == QFileInfo(out).canonicalFilePath();
        if (importing && !same && QFileInfo::exists(out))
            return "同名模型已存在，未覆盖。";
        const auto magic = in.peek(4);
        if (magic != "GGUF" && magic != "lmgg" && magic != "ggml")
            return "文件不是可识别的 GGUF 或 Whisper GGML 模型。";
        if (importing && same && expected.isEmpty())
            return {};
        if ((!expected.isEmpty() && size != in.size()) || (!importing && expected.isEmpty()))
            return "文件大小不符，未安装。";
        QSaveFile copy(out);
        copy.setDirectWriteFallback(false);
        if (importing && !same && !copy.open(QIODevice::WriteOnly))
            return copy.errorString();
        QCryptographicHash h(QCryptographicHash::Sha256);
        QByteArray chunk(512 * 1024, Qt::Uninitialized);
        while (!in.atEnd()) {
            if (stop->load())
                return "操作已取消。";
            const auto n = in.read(chunk.data(), chunk.size());
            if (n <= 0)
                return "读取模型失败。";
            if (!expected.isEmpty())
                h.addData(chunk.constData(), n);
            if (importing && !same) {
                if (copy.write(chunk.constData(), n) != n)
                    return copy.errorString();
            }
        }
        in.close();
        if (stop->load())
            return "操作已取消。";
        if (importing) {
            if (!expected.isEmpty() && h.result().toHex() != expected)
                return "同名文件与官方清单 SHA-256 不符，未覆盖模型。";
            return same || copy.commit() ? QString() : copy.errorString();
        }
        if (h.result().toHex() != expected) {
            QFile::remove(source);
            return "SHA-256 不符，已移除损坏的下载缓存。";
        }
        if (QFileInfo::exists(out)) {
#ifdef Q_OS_WIN
            const auto dest = QDir::toNativeSeparators(out), src = QDir::toNativeSeparators(source);
            if (ReplaceFileW(reinterpret_cast<LPCWSTR>(dest.utf16()),
                             reinterpret_cast<LPCWSTR>(src.utf16()), nullptr, 0, nullptr, nullptr))
                return {};
#else
            if (::rename(QFile::encodeName(source).constData(), QFile::encodeName(out).constData()) ==
                0)
                return {};
#endif
            return "新模型校验通过，但无法替换现有模型；原模型保持不变。";
        }
        return QFile::rename(source, out) ? QString() : "校验通过，但无法完成安装。";
    }));
    emit changed();
}
