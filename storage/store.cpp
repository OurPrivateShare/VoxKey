#include "store.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLockFile>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QTemporaryFile>
#include <QThread>
#include <QUuid>
#ifdef Q_OS_WIN
#define NOMINMAX
#include <windows.h>
#include <io.h>
#else
#include <unistd.h>
#endif

namespace {
constexpr int kSchema = 3;
constexpr int kApp = 0x564b4559;
const QString limitKey = QStringLiteral("history_limit");
const QString retentionKey = QStringLiteral("recording_retention_period");
const QString tableHistory = QStringLiteral("CREATE TABLE history(id INTEGER PRIMARY KEY AUTOINCREMENT, created_ms INTEGER NOT NULL, text TEXT NOT NULL, audio TEXT NOT NULL DEFAULT '', model TEXT NOT NULL DEFAULT '', favorite INTEGER NOT NULL DEFAULT 0 CHECK(favorite IN (0,1)), is_file INTEGER NOT NULL DEFAULT 0 CHECK(is_file IN (0,1)))");
const QString tableSettings = QStringLiteral("CREATE TABLE settings(key TEXT PRIMARY KEY NOT NULL,value TEXT NOT NULL)");
const QString indexOrder = QStringLiteral("CREATE INDEX IF NOT EXISTS history_retention ON history(is_file,favorite,created_ms DESC,id DESC)");
const QString indexAudio = QStringLiteral("CREATE UNIQUE INDEX IF NOT EXISTS history_audio ON history(audio) WHERE audio<>''");
const QString tableDetails = QStringLiteral(
    "CREATE TABLE history_details(history_id INTEGER PRIMARY KEY REFERENCES history(id) ON DELETE CASCADE,"
    "raw_text TEXT NOT NULL,processed_text TEXT NOT NULL,post_prompt TEXT NOT NULL,source_name TEXT NOT NULL,"
    "language TEXT NOT NULL,post_status TEXT NOT NULL CHECK(post_status IN ('none','applied','failed','unknown')),"
    "language_source TEXT NOT NULL,post_requested INTEGER NOT NULL CHECK(post_requested IN (0,1)),translated INTEGER NOT NULL CHECK(translated IN (0,1)))");
const QString historySummary = QStringLiteral(
    "SELECT h.id,h.created_ms,h.text,h.audio,h.model,h.favorite,h.is_file,"
    "d.source_name,d.language,coalesce(d.post_status,'unknown'),d.language_source,d.post_requested,d.translated");
const QString historyFrom = QStringLiteral(" FROM history h LEFT JOIN history_details d ON d.history_id=h.id");
QString leafSource(QString s) {
    s.replace(QChar(0x005c), QLatin1Char('/')); // Windows or Unix paths, regardless of current OS
    return s.section(QLatin1Char('/'),-1);
}
QString guid() {return QUuid::createUuid().toString(QUuid::WithoutBraces);}
QString normalizeText(const QString &s) {return s.isNull() ? QStringLiteral("") : s;}
bool linkLike(const QString &path) {
    if (QFileInfo(path).isSymLink()) return true;
#ifdef Q_OS_WIN
    const DWORD attrs = GetFileAttributesW(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(path).utf16()));
    if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_REPARSE_POINT)) return true;
#endif
    return false;
}
bool ownedLeaf(const QString &leaf) {
    static const QRegularExpression rx(QStringLiteral("^vk-[0-9a-f]{8}-(?:[0-9a-f]{4}-){3}[0-9a-f]{12}\\.[a-z0-9]{1,8}$"));
    return rx.match(leaf).hasMatch();
}
QString withAdvice(const QString &path, const QString &why) {
    return QStringLiteral("%1：%2。请检查磁盘空间和写入权限，必要时退出后备份并还原整个 Data 目录。").arg(QDir::toNativeSeparators(path), why);
}
}

struct Store::Impl {
    explicit Impl(QString root) : base(QDir(root).absolutePath()), data(QDir(base).filePath("Data")), name("voxkey-"+guid()), owner(QThread::currentThread()) {}
    QString base, data, name;
    QThread *owner;
    QSqlDatabase db;
    bool ready = false;
    mutable QString err;
    QString warning;
    QString dbPath() const {return QDir(data).filePath("voxkey.db");}
    QString audioDir() const {return QDir(data).filePath("recordings/managed");}
    bool fail(const QString &message) const {err=message;return false;}
    bool sqlFail(const QSqlQuery &q) const {return fail(withAdvice(dbPath(),q.lastError().text()));}
    bool ensure() const {
        if (QThread::currentThread()!=owner) return false; // never cross threads, including for error state
        err.clear();
        return ready || fail(QStringLiteral("便携数据库尚未打开。"));
    }
    bool run(QSqlQuery &q, const QString &sql, const QVariantList &args={}) const {
        if (!q.prepare(sql)) return sqlFail(q);
        for(const auto &arg:args) q.addBindValue(arg);
        return q.exec() || sqlFail(q);
    }
    bool exec(const QString &sql) const {
        QSqlQuery q(db);return q.exec(sql)||sqlFail(q);
    }
    bool scalar(const QString &sql, QVariant *result) const {
        QSqlQuery q(db);
        if (!q.exec(sql)||!q.next()) return sqlFail(q);
        *result=q.value(0);return true;
    }
    void rollback() {QSqlQuery q(db);q.exec("ROLLBACK");}
    bool begin() {return exec("BEGIN IMMEDIATE");}
    bool commit() {if(exec("COMMIT"))return true;rollback();return false;}
    bool readableDirs() const {
        const QString rec=QDir(data).filePath("recordings");
        return !linkLike(data)&&!linkLike(rec)&&!linkLike(audioDir())&&QFileInfo(audioDir()).isDir();
    }
    QString audioPath(const QString &leaf) const {
        if (!ownedLeaf(leaf)||!readableDirs()) return {};
        const QString path=QDir(audioDir()).filePath(leaf);
        return !linkLike(path)&&QFileInfo(path).isFile()?path:QString();
    }
    bool createDirs() {
        QDir root(base);
        if (!root.exists() || linkLike(data)) return fail(withAdvice(data,QStringLiteral("程序目录不存在，或 Data 是链接/重解析点")));
        if (!root.mkpath("Data")) return fail(withAdvice(data,QStringLiteral("无法创建便携目录")));
        QDir dir(data);
        for (const QString &sub:QStringList{"models","recordings","recordings/managed","sounds","hooks","logs","temp"}) {
            const QString p=dir.filePath(sub);
            if (linkLike(p)||!dir.mkpath(sub)||!QFileInfo(p).isDir()) return fail(withAdvice(p,QStringLiteral("无法使用便携子目录")));
            QTemporaryFile probe(QDir(p).filePath(".voxkey-write-XXXXXX"));
            if(!probe.open()||probe.write("v",1)!=1||!probe.flush())
                return fail(withAdvice(p,QStringLiteral("无法写入便携子目录：%1").arg(probe.errorString())));
        }
        for(const QString &suffix:QStringList{"","-journal","-wal","-shm"}) {
            const QString p=dbPath()+suffix;
            if (linkLike(p)||(QFileInfo::exists(p)&&!QFileInfo(p).isFile())) return fail(withAdvice(p,QStringLiteral("拒绝数据库链接或非普通文件")));
        }
        return true;
    }
    bool copyStream(const QString &src,const QString &dst) {
        QFile in(src);QSaveFile out(dst);
        out.setDirectWriteFallback(false);
        if (!in.open(QIODevice::ReadOnly)) return fail(withAdvice(src,in.errorString()));
        if (!out.open(QIODevice::WriteOnly)) return fail(withAdvice(dst,out.errorString()));
        QByteArray buf(256*1024,0);
        for (;;) {
            const auto n=in.read(buf.data(),buf.size());
            if(n<0)return fail(withAdvice(src,in.errorString()));
            if(n==0)break;
            if(out.write(buf.constData(),n)!=n)return fail(withAdvice(dst,out.errorString()));
        }
        return out.commit() || fail(withAdvice(dst,out.errorString()));
    }
    bool get(const QString &key,const QVariant &fallback,QVariant *out) const {
        QSqlQuery q(db);
        if(!run(q,"SELECT value FROM settings WHERE key=?",{key}))return false;
        if(!q.next()) {
            if(q.lastError().isValid())return sqlFail(q);
            *out=fallback;
            return true;
        }
        const auto doc=QJsonDocument::fromJson(q.value(0).toByteArray());
        if(!doc.isArray()||doc.array().size()!=1) return fail(withAdvice(dbPath(),QStringLiteral("设置项格式损坏：%1").arg(key)));
        *out=doc.array().at(0).toVariant();return true;
    }
    bool put(const QString &key,const QVariant &val) {
        if(key.trimmed().isEmpty()||key.size()>256)return fail(QStringLiteral("设置键无效。"));
        const auto j=val.type()==QVariant::String?QJsonValue(normalizeText(val.toString())):QJsonValue::fromVariant(val);
        if(!val.isValid()||j.isNull()||j.isUndefined())return fail(QStringLiteral("不支持的设置值。"));
        const QString encoded=QString::fromUtf8(QJsonDocument(QJsonArray{j}).toJson(QJsonDocument::Compact));
        QSqlQuery q(db);return run(q,"INSERT OR REPLACE INTO settings(key,value) VALUES(?,?)",{key,encoded});
    }
    bool policy(int *count,QString *mode) const {
        QVariant v,m;bool ok=false;
        if(!get(limitKey,5,&v)||!get(retentionKey,"preserve_limit",&m))return false;
        *count=v.toInt(&ok);*mode=m.toString();
        const QStringList modes={"never","preserve_limit","days3","weeks2","months3"};
        if(!ok||*count<0||!modes.contains(*mode))return fail(withAdvice(dbPath(),QStringLiteral("历史保留策略无效")));
        return true;
    }
    bool expire() {
        int count;QString mode;
        if(!policy(&count,&mode))return false;
        if(count>0 && mode=="never")return true;
        QSqlQuery q(db);
        if(count==0||mode=="preserve_limit")
            return run(q,"DELETE FROM history WHERE id IN (SELECT id FROM history WHERE favorite=0 AND is_file=0 ORDER BY created_ms DESC,id DESC LIMIT -1 OFFSET ?)",{count});
        const int days=(mode=="days3"?3:(mode=="weeks2"?14:90));
        return run(q,"DELETE FROM history WHERE favorite=0 AND is_file=0 AND created_ms<?",{QDateTime::currentMSecsSinceEpoch()-qint64(days)*86400000});
    }
    bool installV2() {
        return exec(indexOrder)&&exec(indexAudio)&&
          exec("CREATE TABLE pending_cleanup(audio TEXT PRIMARY KEY NOT NULL)")&&
          exec("CREATE TRIGGER history_deleted AFTER DELETE ON history WHEN old.audio<>'' BEGIN INSERT OR IGNORE INTO pending_cleanup(audio) VALUES(old.audio); END")&&
          exec("PRAGMA user_version=2");
    }
    bool installV3() {
        // Never derive ASR/AI provenance from an older display-only string.
        return exec(tableDetails) && exec(QStringLiteral("PRAGMA user_version=%1").arg(kSchema));
    }
    bool validateColumns() const {
        return exec("SELECT key,value FROM settings LIMIT 0")&&
               exec("SELECT id,created_ms,text,audio,model,favorite,is_file FROM history LIMIT 0");
    }
    bool validDetails(const HistoryDetails &item) const {
        static const QStringList status{"none","applied","failed","unknown"};
        static const QStringList languageSources{QString(),"selected","detected","model","single","translated"};
        if(!status.contains(item.postStatus)||!languageSources.contains(item.languageSource)||
           ((item.postStatus==QStringLiteral("applied"))!=!item.processedText.isEmpty()))
            return fail(QStringLiteral("历史记录的处理状态与结果不一致。"));
        return true;
    }
    bool writeDetails(qint64 id,const HistoryDetails &item,bool retainSource) {
        QString source=leafSource(item.sourceName);
        if(retainSource&&source.isEmpty()) {
            QSqlQuery previous(db);
            if(!run(previous,"SELECT source_name FROM history_details WHERE history_id=?",{id}))return false;
            if(previous.next()) source=previous.value(0).toString();
            if(previous.lastError().isValid())return sqlFail(previous);
        }
        QSqlQuery q(db);
        return run(q,"INSERT OR REPLACE INTO history_details(history_id,raw_text,processed_text,post_prompt,"
                   "source_name,language,post_status,language_source,post_requested,translated) VALUES(?,?,?,?,?,?,?,?,?,?)",
                   {id,normalizeText(item.rawText),normalizeText(item.processedText),normalizeText(item.postPrompt),
                    normalizeText(source),normalizeText(item.language),item.postStatus,normalizeText(item.languageSource),
                    item.postRequested ? 1 : 0,item.translated ? 1 : 0});
    }
    HistoryEntry readRow(const QSqlQuery &q,bool withDetails) const {
        HistoryEntry r;
        r.id=q.value(0).toLongLong();r.createdAt=q.value(1).toLongLong();r.text=q.value(2).toString();
        r.audioPath=audioPath(q.value(3).toString());r.model=q.value(4).toString();
        r.favorite=q.value(5).toBool();r.isFile=q.value(6).toBool();r.sourceName=q.value(7).toString();
        r.language=q.value(8).toString();r.postStatus=q.value(9).toString();r.languageSource=q.value(10).toString();
        r.postRequested=q.value(11).toBool();r.translated=q.value(12).toBool();
        if(withDetails){r.rawText=q.value(13).toString();r.processedText=q.value(14).toString();r.postPrompt=q.value(15).toString();}
        return r;
    }
    bool prepareSchema(bool existed) {
        QVariant check,version,appid,count;
        if(!scalar("PRAGMA quick_check(1)",&check))return false;
        if(check.toString()!="ok")return fail(withAdvice(dbPath(),QStringLiteral("SQLite 完整性检查失败：%1").arg(check.toString())));
        if(!scalar("PRAGMA application_id",&appid)||!scalar("PRAGMA user_version",&version))return false;
        const int v=version.toInt();
        if(existed&&(appid.toInt()!=kApp||v<1||v>kSchema))return fail(withAdvice(dbPath(),QStringLiteral("不是受支持的 VoxKey 数据库，原文件未覆盖")));
        if(!existed){
            if(!scalar("SELECT COUNT(*) FROM sqlite_master",&count))return false;
            if(appid.toInt()!=0||v!=0||count.toInt()!=0)return fail(withAdvice(dbPath(),QStringLiteral("发现未知数据库，拒绝覆盖")));
            return exec(tableHistory)&&exec(tableSettings)&&exec(QStringLiteral("PRAGMA application_id=%1").arg(kApp))&&installV2()&&installV3();
        }
        if(!validateColumns())return false;
        if(v<kSchema) {
            // BEGIN EXCLUSIVE with DELETE journalling: no writer can change bytes
            // during the copy. This is before any modifying SQL in this transaction.
            const QString backup=QDir(data).filePath(QStringLiteral("voxkey.pre-v%1-%2.db").arg(v).arg(guid()));
            if(!copyStream(dbPath(),backup)||(v==1&&!installV2())||!installV3())return false;
        }
        QVariant trigger;
        if(!scalar("SELECT COUNT(*) FROM sqlite_master WHERE type='trigger' AND name='history_deleted'",&trigger))return false;
        return (trigger.toInt()==1&&exec("SELECT audio FROM pending_cleanup LIMIT 0")&&exec("SELECT history_id,raw_text,processed_text,post_prompt,source_name,language,post_status,language_source,post_requested,translated FROM history_details LIMIT 0"))||fail(withAdvice(dbPath(),QStringLiteral("数据库清理结构不完整")));
    }
    void close() {
        ready=false;
        if(!db.isValid())return;
        db.close();db=QSqlDatabase();QSqlDatabase::removeDatabase(name);
    }
    std::unique_ptr<QLockFile> audioLock(const QString &leaf) const {
        const QString tmp=QDir(data).filePath("temp");
        const QString path=QDir(tmp).filePath(leaf+".lock");
        if(!ownedLeaf(leaf)||linkLike(tmp)||linkLike(path))return {};
        std::unique_ptr<QLockFile> lock(new QLockFile(path));
        lock->setStaleLockTime(0);
        if(!lock->tryLock(0))return {};
        return lock;
    }
    void maintenance() {
        // The deletion trigger queues only managed names. Another process can
        // die after committing metadata but before unlinking the audio.
        const auto old=err;warning.clear();
        if(!begin()){warning=err;err=old;return;}
        if(!readableDirs()){
            rollback();warning=withAdvice(audioDir(),QStringLiteral("录音目录被移动，未清理文件"));err=old;return;
        }
        QSqlQuery pending(db);QStringList candidates;
        if(!pending.exec("SELECT audio FROM pending_cleanup")){warning=pending.lastError().text();rollback();err=old;return;}
        while(pending.next())candidates.append(pending.value(0).toString());
        if(pending.lastError().isValid()){warning=pending.lastError().text();rollback();err=old;return;}
        pending.finish();
        for(const auto &leaf:candidates) {
            if(!ownedLeaf(leaf)){warning=QStringLiteral("遇到非程序生成的录音名称，未删除文件。");continue;}
            // A live writer owns this name while copying outside the SQL
            // transaction. Never wait here while holding a database lock.
            auto lease=audioLock(leaf);
            if(!lease)continue;
            const QString path=QDir(audioDir()).filePath(leaf);
            QSqlQuery refs(db);
            if(!run(refs,"SELECT 1 FROM history WHERE audio=? LIMIT 1",{leaf})){warning=err;break;}
            const bool keep=refs.next();
            if(refs.lastError().isValid()){warning=refs.lastError().text();break;}
            refs.finish();
            if(!keep) {
                if(linkLike(path)){warning=withAdvice(path,QStringLiteral("遇到录音链接，未删除"));continue;}
                if(QFileInfo::exists(path)&&(!QFileInfo(path).isFile()||!QFile::remove(path))){
                    warning=withAdvice(path,QStringLiteral("录音被占用或只读，稍后将重试"));continue;
                }
            }
            QSqlQuery done(db);
            if(!run(done,"DELETE FROM pending_cleanup WHERE audio=?",{leaf})){warning=err;break;}
        }
        if(!commit())warning=err;
        err=old;
    }
    bool start() {
        if(ready)return true;
        if(QThread::currentThread()!=owner)return false;
        close();err.clear();warning.clear();
        if(!createDirs())return false;
        const QString lockPath=QDir(data).filePath("store-init.lock");
        if(linkLike(lockPath)) return fail(withAdvice(lockPath,QStringLiteral("初始化锁不能是链接")));
        QLockFile lock(lockPath);lock.setStaleLockTime(0);
        if(!lock.tryLock(5000)) return fail(withAdvice(lockPath,QStringLiteral("无法取得启动锁。若另一个 VoxKey 正在初始化，请稍后重试")));
        const bool existed=QFileInfo::exists(dbPath());
        if(!QSqlDatabase::isDriverAvailable("QSQLITE"))return fail(QStringLiteral("找不到 SQLite 插件；请保留程序旁的 sqldrivers/qsqlite 库或重新解压完整便携包。"));
        db=QSqlDatabase::addDatabase("QSQLITE",name);db.setDatabaseName(dbPath());db.setConnectOptions("QSQLITE_BUSY_TIMEOUT=5000");
        if(!db.open())return fail(withAdvice(dbPath(),db.lastError().text()));
        QVariant mode;
        if(!exec("PRAGMA temp_store=MEMORY")||!exec("PRAGMA busy_timeout=5000")||!exec("PRAGMA synchronous=FULL")||
           !exec("PRAGMA foreign_keys=ON")||!exec("PRAGMA secure_delete=ON")||!scalar("PRAGMA journal_mode",&mode))return false;
        if(mode.toString()!="delete")return fail(withAdvice(dbPath(),QStringLiteral("不支持的日志模式；未擅自转换该数据库")));
        if(!exec("BEGIN EXCLUSIVE"))return false;
        if(!prepareSchema(existed)||!expire()){rollback();return false;}
        if(!commit())return false;
        ready=true;maintenance();return true;
    }
    bool set(const QString &key,const QVariant &val) {
        if(!ensure()||!begin())return false;
        if(!put(key,val)||((key==limitKey||key==retentionKey)&&!expire())){rollback();return false;}
        if(!commit())return false;
        if(key==limitKey||key==retentionKey)maintenance();
        return true;
    }
    bool modify(const QString &sql,const QVariantList &args,bool prune) {
        if(!ensure()||!begin())return false;
        QSqlQuery q(db);
        if(!run(q,sql,args)){rollback();return false;}
        if(q.numRowsAffected()!=1){rollback();return fail(QStringLiteral("找不到这条历史记录，可能已被删除。"));}
        q.finish();
        if(prune&&!expire()){rollback();return false;}
        if(!commit())return false;
        maintenance();return true;
    }
    bool copyNew(const QString &src,const QString &dst) {
        QFile in(src),out(dst);
        if(!in.open(QIODevice::ReadOnly))return fail(withAdvice(src,in.errorString()));
        // Qt >=5.11: NewOnly is exclusive; a collision cannot replace a file.
        if(!out.open(QIODevice::WriteOnly|QIODevice::NewOnly))return fail(withAdvice(dst,out.errorString()));
        QByteArray buf(256*1024,0);
        for(;;){
            auto got=in.read(buf.data(),buf.size());
            if(got<0){out.remove();return fail(withAdvice(src,in.errorString()));}
            if(got==0)break;
            if(out.write(buf.constData(),got)!=got){const auto why=out.errorString();out.remove();return fail(withAdvice(dst,why));}
        }
        if(!out.flush()){const auto why=out.errorString();out.remove();return fail(withAdvice(dst,why));}
        // Metadata cannot be committed ahead of the recording's file data.
#ifdef Q_OS_WIN
        const auto osHandle=reinterpret_cast<HANDLE>(_get_osfhandle(out.handle()));
        const bool synced=osHandle!=INVALID_HANDLE_VALUE && FlushFileBuffers(osHandle);
#else
        const bool synced=(::fsync(out.handle())==0);
#endif
        if(!synced){out.remove();return fail(withAdvice(dst,QStringLiteral("操作系统无法将录音同步到磁盘")));}
        out.close();return true;
    }
};

Store::Store():Store(QCoreApplication::applicationDirPath()){}
Store::Store(const QString &applicationDirectory):d(new Impl(applicationDirectory)){}
Store::~Store(){d->close();}
bool Store::open(QString *error) {
    const bool ok=d->start();
    if(!ok&&QThread::currentThread()==d->owner){d->close();}
    if(error)*error=ok?QString():d->err;
    return ok;
}
QString Store::dataDir() const{return d->data;}
QString Store::lastError() const{return d->err;}
QString Store::cleanupWarning() const{return d->warning;}
QVariant Store::value(const QString &key,const QVariant &fallback) const{
    if(!d->ensure())return fallback;
    QVariant out;
    QVariant def=fallback;
    if(!def.isValid()&&key==limitKey)def=5;
    if(!def.isValid()&&key==retentionKey)def=QStringLiteral("preserve_limit");
    return d->get(key,def,&out)?out:def;
}
bool Store::setValue(const QString &key,const QVariant &v){
    if(key==limitKey) {
        bool ok=false;
        const int lim=v.toInt(&ok);
        if(!ok||lim<0||v.toDouble()!=double(lim))return d->fail(QStringLiteral("历史上限必须为非负整数。"));
        return setHistoryLimit(lim);
    }
    return d->set(key,v);
}
bool Store::setValues(const QVariantMap &values) {
    if(!d->ensure())return false;
    if(values.contains(limitKey)||values.contains(retentionKey))
        return d->fail(QStringLiteral("请通过历史保留设置调整记录清理策略。"));
    if(values.isEmpty())return true;
    if(!d->begin())return false;
    for(auto i=values.cbegin();i!=values.cend();++i)
        if(!d->put(i.key(),i.value())){d->rollback();return false;}
    return d->commit();
}
bool Store::setHistoryLimit(int limit){
    if(limit<0)return d->fail(QStringLiteral("历史上限不能为负数。"));
    return d->set(limitKey,limit);
}
QList<HistoryEntry> Store::history(int limit,int offset,const QString &filter) const{
    QList<HistoryEntry> result;
    if(!d->ensure())return result;
    if(limit<0||offset<0){d->fail(QStringLiteral("历史分页参数无效。"));return result;}
    QSqlQuery q(d->db);
    QString predicate;
    if(filter=="favorite")predicate=" WHERE favorite=1";
    else if(filter=="file")predicate=" WHERE is_file=1";
    else if(filter=="dictation")predicate=" WHERE is_file=0";
    else if(!filter.isEmpty()&&filter!="all"){d->fail(QStringLiteral("历史筛选器无效。"));return result;}
    if(!d->run(q,historySummary+historyFrom+predicate+" ORDER BY h.created_ms DESC,h.id DESC LIMIT ? OFFSET ?",{qMin(limit,1000),offset}))return result;
    while(q.next())result.append(d->readRow(q,false));
    if(q.lastError().isValid()){d->sqlFail(q);result.clear();}
    return result;
}
qint64 Store::addHistory(const QString &text,const QString &wavPath,bool isFile,const QString &model){
    HistoryDetails details;details.postStatus="unknown";
    return addDetailedHistory(text,wavPath,isFile,model,details);
}
HistoryEntry Store::historyEntry(qint64 id) const {
    if(!d->ensure())return {};
    QSqlQuery q(d->db);
    if(!d->run(q,historySummary+",d.raw_text,d.processed_text,d.post_prompt"+historyFrom+" WHERE h.id=?",{id}))return {};
    if(q.next())return d->readRow(q,true);
    if(q.lastError().isValid())d->sqlFail(q);
    return {};
}
qint64 Store::addDetailedHistory(const QString &text,const QString &wavPath,bool isFile,const QString &model,
                                 const HistoryDetails &details) {
    if(!d->ensure()||!d->begin())return -1;
    int limit;QString mode;
    if(!d->policy(&limit,&mode)){d->rollback();return -1;}
    if(limit==0&&!isFile){d->rollback();return 0;}
    if(!d->validDetails(details)){d->rollback();return -1;}
    QString leaf=QStringLiteral(""),dst;
    std::unique_ptr<QLockFile> lease;
    if(!wavPath.isEmpty()){
        if(!d->readableDirs()||!QFileInfo(wavPath).isFile()){d->rollback();d->fail(withAdvice(wavPath,QStringLiteral("无法读取待保存的录音")));return -1;}
        QString ext=QFileInfo(wavPath).suffix().toLower();
        static const QRegularExpression allowedExt(QStringLiteral("^[a-z0-9]{1,8}$"));
        if(!allowedExt.match(ext).hasMatch())ext=QStringLiteral("audio");
        // Durably reserve a previously absent path before creating bytes:
        // a killed process leaves a cleanup record, not an untracked recording.
        for(int attempt=0;attempt<4&&!lease;++attempt){
            leaf="vk-"+guid()+"."+ext;dst=QDir(d->audioDir()).filePath(leaf);
            if(!QFileInfo::exists(dst)&&!linkLike(dst))lease=d->audioLock(leaf);
        }
        if(!lease){d->rollback();d->fail(QStringLiteral("暂时无法保留录音路径，请重试。"));return -1;}
        QSqlQuery ins(d->db);
        if(!d->run(ins,"INSERT INTO pending_cleanup(audio) VALUES(?)",{leaf})){d->rollback();return -1;}
        ins.finish();
        if(!d->commit())return -1;
        // Do not block settings/favorites or other imports while copying a
        // multi-gigabyte file. Only this UUID's per-record lock is held.
        if(!d->copyNew(wavPath,dst)){lease.reset();d->maintenance();return -1;}
        if(!d->begin()){lease.reset();d->maintenance();return -1;}
        if(!d->policy(&limit,&mode)){d->rollback();lease.reset();d->maintenance();return -1;}
        if(!isFile&&limit==0){d->rollback();lease.reset();d->maintenance();return 0;}
        QSqlQuery claimed(d->db);
        if(!d->run(claimed,"DELETE FROM pending_cleanup WHERE audio=?",{leaf})){d->rollback();return -1;}
    }
    QSqlQuery q(d->db);
    if(!d->run(q,"INSERT INTO history(created_ms,text,audio,model,is_file) VALUES(?,?,?,?,?)",
                {QDateTime::currentMSecsSinceEpoch(),normalizeText(text),leaf,normalizeText(model),isFile?1:0})){
        if(!dst.isEmpty())QFile::remove(dst);
        d->rollback();return -1;
    }
    const auto id=q.lastInsertId().toLongLong();q.finish();
    if(!d->writeDetails(id,details,false)||!d->expire()){if(!dst.isEmpty())QFile::remove(dst);d->rollback();return -1;}
    // On an ambiguous I/O failure, don't unlink here; after restart a sweep
    // rechecks actual committed references and removes only unreferenced files.
    if(!d->commit())return -1;
    lease.reset();d->maintenance();return id;
}
bool Store::setFavorite(qint64 id,bool fav){return d->modify("UPDATE history SET favorite=? WHERE id=?",{fav?1:0,id},true);}
bool Store::removeHistory(qint64 id){return d->modify("DELETE FROM history WHERE id=?",{id},false);}
bool Store::updateTranscript(qint64 id,const QString &text){
    HistoryDetails details;details.postStatus="unknown";
    return updateDetailedTranscript(id,text,{},details);
}
bool Store::updateDetailedTranscript(qint64 id,const QString &text,const QString &model,const HistoryDetails &details) {
    if(!d->ensure()||!d->validDetails(details)||!d->begin())return false;
    QSqlQuery row(d->db);
    if(!d->run(row,"UPDATE history SET text=?,model=coalesce(nullif(?,''),model) WHERE id=?",
               {normalizeText(text),normalizeText(model),id})){d->rollback();return false;}
    if(row.numRowsAffected()!=1){
        d->rollback();return d->fail(QStringLiteral("找不到这条历史记录，可能已被删除。"));
    }
    row.finish();
    if(!d->writeDetails(id,details,true)){d->rollback();return false;}
    return d->commit();
}
