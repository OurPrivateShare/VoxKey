#include "store.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QLockFile>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QSqlError>
#include <QTemporaryDir>
#include <QTextStream>
#include <QUuid>
#include <cstdlib>

struct StoreTestAccess {
    static std::unique_ptr<Store> create(const QString &root) {return std::unique_ptr<Store>(new Store(root));}
};
static int checks=0;
#define CHECK(e) do {++checks;if(!(e)){qFatal("storage check failed at line %d: %s",__LINE__,#e);}} while(false)
static void putFile(const QString &path,const QByteArray &bytes) {
    QFile f(path);CHECK(f.open(QIODevice::WriteOnly));CHECK(f.write(bytes)==bytes.size());f.close();
}
static QByteArray readFile(const QString &path) {
    QFile f(path);CHECK(f.open(QIODevice::ReadOnly));return f.readAll();
}
static void sql(const QString &path,const QStringList &statements) {
    const auto name=QUuid::createUuid().toString();
    {
        auto db=QSqlDatabase::addDatabase("QSQLITE",name);db.setDatabaseName(path);CHECK(db.open());
        for(const auto &stmt:statements){QSqlQuery q(db);CHECK(q.exec(stmt));}
    }
    QSqlDatabase::removeDatabase(name);
}
static int child(const QStringList &args){
    auto s=StoreTestAccess::create(args.at(2));QString why;
    if(!s->open(&why)){qWarning("%s",qPrintable(why));return 2;}
    for(int i=0;i<8;++i) {
        const auto name=args.at(3)+QString::number(i);HistoryDetails ds;
        ds.rawText="raw-"+name;ds.processedText="ai-"+name;ds.postPrompt="prompt-"+name;
        ds.postStatus="applied";ds.postRequested=true;ds.sourceName=name+".wav";ds.language="en";ds.languageSource="detected";
        if(s->addDetailedHistory(name,{},true,"parallel",ds)<=0)return 3;
    }
    return 0;
}

int main(int argc,char **argv) {
    QCoreApplication app(argc,argv);
    if(app.arguments().size()==4&&app.arguments().at(1)=="--child")return child(app.arguments());
    // Isolate everything under the test binary directory. No profile/global temp.
    QTemporaryDir suite(QCoreApplication::applicationDirPath()+"/store-check-XXXXXX");
    CHECK(suite.isValid());
    QDir root(suite.path());CHECK(root.mkdir(QStringLiteral("便携 安装 A")));CHECK(root.mkdir("workdir"));
    const QString install=root.filePath(QStringLiteral("便携 安装 A"));
    const QString moved=root.filePath(QStringLiteral("换盘后 B"));
    const QString source=root.filePath("original.fixture");
    const QByteArray payload="arbitrary inert binary for copy ownership tests; NOT audio";
    putFile(source,payload);
    const QString oldCwd=QDir::currentPath();CHECK(QDir::setCurrent(root.filePath("workdir")));
    const QString reservedUserFile="vk-aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee.fixture";
    qint64 keepId=0,fileId=0;QString firstCopy;
    {
        auto s=StoreTestAccess::create(install);QString why;CHECK(s->open(&why));CHECK(why.isEmpty());
        CHECK(s->dataDir()==QDir(install).filePath("Data"));CHECK(s->value("history_limit").toInt()==5);
        CHECK(s->value("recording_retention_period").toString()=="preserve_limit");
        for(const auto &dir:QStringList{"models","recordings","hooks","sounds","temp","logs"})CHECK(QFileInfo(QDir(s->dataDir()).filePath(dir)).isDir());
        CHECK(!QFileInfo::exists(root.filePath("workdir/Data")));
        QVariantMap m;m["enabled"]=true;m["input"]=QStringLiteral("声卡");m["list"]=QStringList{"x","y"};
        CHECK(s->setValue("fixture",m));CHECK(s->value("fixture").toMap().value("input").toString()==m.value("input").toString());
        CHECK(s->setValue("empty_string",QStringLiteral("")));CHECK(s->value("empty_string","missing").toString().isEmpty());
        CHECK(s->addHistory("regular",source)>0);
        firstCopy=s->history().first().audioPath;CHECK(readFile(firstCopy)==payload);
        keepId=s->addHistory("favorite",source);CHECK(keepId>0);CHECK(s->setFavorite(keepId,true));
        fileId=s->addHistory("imported",source,true,"unit-model");CHECK(fileId>0);
        CHECK(!s->setValue("recording_retention_period","typo"));
        CHECK(s->setValue("recording_retention_period","never"));CHECK(s->setHistoryLimit(0));
        CHECK(!QFileInfo::exists(firstCopy));CHECK(readFile(source)==payload);CHECK(s->history().size()==2);
        CHECK(s->addHistory("not persisted",source+".missing")==0);CHECK(s->lastError().isEmpty());
        CHECK(s->history(1,0,"favorite").first().id==keepId);CHECK(s->history(1,0,"file").first().id==fileId);
        CHECK(s->addHistory("import without original deletion",source,true)>0);
        CHECK(s->setValue("recording_retention_period","preserve_limit"));CHECK(s->setValue("history_limit",2));
        CHECK(!s->setHistoryLimit(-1));CHECK(s->value("history_limit").toInt()==2);
        for(int i=0;i<4;++i)CHECK(s->addHistory("r"+QString::number(i))>0);
        CHECK(s->history(10,0,"dictation").size()==3); // favorite + last two
        CHECK(s->updateTranscript(fileId,"retried"));CHECK(s->history(2,1,"file").first().text=="retried");
        CHECK(!s->updateTranscript(999999,"none"));CHECK(!s->removeHistory(999999));
        putFile(QDir(s->dataDir()).filePath("recordings/managed/"+reservedUserFile),"explicit user file");
    }
    CHECK(root.rename(install,moved)); // no attached SQLite handle, data movable
    const QString db=QDir(moved).filePath("Data/voxkey.db");
    const QString audio=QDir(moved).filePath("Data/recordings/managed");
    const QString unreaped="vk-01234567-abcd-abcd-abcd-0123456789ab.wav";
    // Simulate a crash in the middle of a recording copy. This is an inert fixture.
    putFile(QDir(audio).filePath(unreaped),"interrupted bytes");
    sql(db,{"INSERT INTO pending_cleanup(audio) VALUES('"+unreaped+"')"});
    {
        QLockFile liveLease(QDir(moved).filePath("Data/temp/"+unreaped+".lock"));
        liveLease.setStaleLockTime(0);CHECK(liveLease.tryLock(0));
        auto s=StoreTestAccess::create(moved);CHECK(s->open());CHECK(s->setValue("concurrent_writer","ok"));
        CHECK(QFileInfo::exists(QDir(audio).filePath(unreaped))); // still being copied; never reap
    }
    {
        auto s=StoreTestAccess::create(moved);CHECK(s->open());
        CHECK(!QFileInfo::exists(QDir(audio).filePath(unreaped)));CHECK(QFileInfo::exists(QDir(audio).filePath(reservedUserFile)));
        CHECK(s->value("fixture").toMap().value("enabled").toBool());
        const auto fav=s->history(10,0,"favorite").first();CHECK(fav.id==keepId);CHECK(fav.audioPath.startsWith(moved));CHECK(readFile(fav.audioPath)==payload);
        CHECK(s->removeHistory(fav.id));CHECK(!QFileInfo::exists(fav.audioPath));CHECK(readFile(source)==payload);
        CHECK(!s->setFavorite(fav.id,false));
    }
    // Time-based retention is evaluated at startup and on changes; imports and bookmarks survive.
    sql(db,{"UPDATE history SET created_ms=1"});
    {
        auto s=StoreTestAccess::create(moved);CHECK(s->open());CHECK(s->setValue("recording_retention_period","days3"));
        CHECK(s->history(10,0,"dictation").isEmpty());CHECK(s->history(10,0,"file").size()==2);
    }
    // Separate clients point to the same portable database; no lost file imports.
    QProcess p1,p2;
    for(auto *p:{&p1,&p2}){p->setWorkingDirectory(root.filePath("workdir"));p->start(app.applicationFilePath(),{"--child",moved,p==&p1?"a":"b"});CHECK(p->waitForStarted());}
    for(auto *p:{&p1,&p2}){CHECK(p->waitForFinished(30000));CHECK(p->exitStatus()==QProcess::NormalExit&&p->exitCode()==0);}
    {
        auto s=StoreTestAccess::create(moved);CHECK(s->open());CHECK(s->history(100,0,"file").size()==18);
    }
    {
        auto s=StoreTestAccess::create(moved);CHECK(s->open());
        int pairs=0;
        for(const auto &summary:s->history(100,0,"file")) {
            if(summary.model!="parallel")continue;
            CHECK(summary.rawText.isEmpty()&&summary.postPrompt.isEmpty()&&summary.processedText.isEmpty());
            CHECK(summary.postStatus=="applied"&&summary.postRequested&&summary.languageSource=="detected");
            auto r=s->historyEntry(summary.id);CHECK(r.rawText=="raw-"+r.text&&r.processedText=="ai-"+r.text&&r.postPrompt=="prompt-"+r.text);
            CHECK(r.language=="en"&&r.sourceName==r.text+".wav");++pairs;
        }
        CHECK(pairs==16);
        CHECK(s->setValues({{"profile/a","initial"},{"profile/b",10}}));
        CHECK(!s->setValues({{"profile/a","partial"},{"zz/invalid",QVariant()}}));CHECK(s->value("profile/a").toString()=="initial");
        CHECK(!s->setValues({{"history_limit",0},{"profile/a","partial"}}));CHECK(!s->setValues({{"recording_retention_period","never"}}));
        CHECK(s->setValues({{"profile/a","new"},{"profile/b",20}}));CHECK(s->value("profile/a").toString()=="new"&&s->value("profile/b").toInt()==20);
    }
    // Seed the documented earlier schema shape. Its byte-for-byte backup must
    // precede data/index/trigger changes, even for a non-ASCII path.
    sql(db,{"DROP TABLE history_details","DROP TRIGGER history_deleted","DROP TABLE pending_cleanup","DROP INDEX history_retention","DROP INDEX history_audio","PRAGMA user_version=1"});
    const auto before=readFile(db);
    {
        auto s=StoreTestAccess::create(moved);CHECK(s->open());CHECK(s->history(100,0,"file").size()==18);
    }
    QDir data(QDir(moved).filePath("Data"));
    const auto backups=data.entryList(QStringList{"voxkey.pre-v1-*.db"},QDir::Files);
    CHECK(backups.size()==1);CHECK(readFile(data.filePath(backups.first()))==before);
    // Opening a v2 database writes a byte-identical backup, keeps legacy final text,
    // and never represents it as source or AI output whose provenance is unknown.
    sql(db,{"DROP TABLE history_details","PRAGMA user_version=2"});
    const auto v2Bytes=readFile(db);
    {
        auto s=StoreTestAccess::create(moved);CHECK(s->open());
        auto old=s->historyEntry(fileId);CHECK(old.id==fileId&&old.text=="retried"&&old.postStatus=="unknown");
        CHECK(!old.translated);CHECK(old.rawText.isEmpty()&&old.processedText.isEmpty()&&old.postPrompt.isEmpty());
        const auto backups2=data.entryList(QStringList{"voxkey.pre-v2-*.db"},QDir::Files);
        CHECK(backups2.size()==1);CHECK(readFile(data.filePath(backups2.first()))==v2Bytes);
    }
    {
        auto s=StoreTestAccess::create(moved);CHECK(s->open());
        // Force an ordinary SQLite constraint error on the second part of an update;
        // the visible final transcript and prior details must remain together.
        sql(db,{"CREATE TRIGGER detail_fixture_abort BEFORE INSERT ON history_details WHEN NEW.raw_text='fixture-abort' BEGIN SELECT RAISE(ABORT,'fixture'); END"});
        CHECK(s->setHistoryLimit(3));HistoryDetails ds;
        ds.rawText="unique-raw-before";ds.processedText="unique-ai-before";ds.postPrompt="unique-private-prompt-before";
        ds.sourceName=QStringLiteral("C:\\private\\recordings\\sample.wav");ds.language="zh";ds.languageSource="selected";ds.postStatus="applied";ds.postRequested=true;
        const auto h=s->addDetailedHistory("unique-display-before",source,false,"model-one",ds);CHECK(h>0);
        const auto r=s->historyEntry(h);CHECK(r.postRequested&&r.postStatus=="applied"&&r.languageSource=="selected");
        CHECK(r.rawText==ds.rawText&&r.processedText==ds.processedText&&r.postPrompt==ds.postPrompt);
        CHECK(r.sourceName=="sample.wav");CHECK(readFile(r.audioPath)==payload);
        HistoryDetails bad=ds;bad.rawText="fixture-abort";
        CHECK(!s->updateDetailedTranscript(h,"MUST-NOT-COMMIT","model-two",bad));const auto preserved=s->historyEntry(h);
        CHECK(preserved.text==r.text&&preserved.model==r.model&&preserved.rawText==r.rawText&&preserved.postPrompt==r.postPrompt);
        CHECK(s->addDetailedHistory("MUST-NOT-COMMIT",source,false,"model-two",bad)<0);
        bad=ds;bad.postStatus="failed";CHECK(!s->updateDetailedTranscript(h,"must-not-commit","model-two",bad));
        HistoryDetails failure;failure.rawText="unique-failed-recognition";failure.postPrompt="unique-attempted-prompt";failure.postStatus="failed";failure.postRequested=true;
        CHECK(s->updateDetailedTranscript(h,failure.rawText,"model-two",failure));const auto after=s->historyEntry(h);
        CHECK(after.id==h&&after.text==failure.rawText&&after.rawText==failure.rawText&&after.postStatus=="failed"&&after.postRequested);
        CHECK(after.processedText.isEmpty()&&after.postPrompt==failure.postPrompt&&after.sourceName=="sample.wav"&&after.model=="model-two");
        for(const auto &origin:QStringList{"single","model","detected","selected"}) {
            failure.translated=true;failure.languageSource=origin;failure.language="zh";
            CHECK(s->updateDetailedTranscript(h,failure.rawText,"model-two",failure));
            const auto item=s->historyEntry(h);CHECK(item.translated&&item.language=="zh"&&item.languageSource==origin);
            bool matching=false;for(const auto &summary:s->history())if(summary.id==h) matching=summary.translated&&summary.language=="zh";
            CHECK(matching);
        }
        CHECK(s->setFavorite(h,true));CHECK(s->setHistoryLimit(0));CHECK(s->historyEntry(h).postPrompt==failure.postPrompt);
        CHECK(s->addDetailedHistory("unique-zero-final",source+".missing",false,"zero",ds)==0);
        auto imported=s->addDetailedHistory("kept-file",source,true,"model",ds);CHECK(imported>0);
        CHECK(s->historyEntry(imported).postPrompt==ds.postPrompt);CHECK(s->removeHistory(imported));CHECK(s->historyEntry(imported).id==0);
        CHECK(s->setFavorite(h,false));CHECK(s->historyEntry(h).id==0);CHECK(!QFileInfo::exists(after.audioPath));CHECK(readFile(source)==payload);
        const auto scrubbed=readFile(db);for(const QByteArray &marker:{QByteArray("unique-zero-final"),QByteArray("unique-private-prompt-before"),QByteArray("unique-attempted-prompt"),QByteArray("unique-failed-recognition"),QByteArray("MUST-NOT-COMMIT")})CHECK(!scrubbed.contains(marker));
        sql(db,{"DROP TRIGGER detail_fixture_abort"});
    }
    CHECK(root.mkpath("failed-upgrade/Data"));const auto failedPath=root.filePath("failed-upgrade/Data/voxkey.db");
    putFile(failedPath,v2Bytes);sql(failedPath,{"CREATE TABLE history_details(unexpected TEXT)"});
    const auto failedInput=readFile(failedPath);
    {auto s=StoreTestAccess::create(root.filePath("failed-upgrade"));QString error;CHECK(!s->open(&error));CHECK(!error.isEmpty());}
    CHECK(readFile(failedPath)==failedInput);const auto failedDir=QFileInfo(failedPath).dir();
    auto safeCopies=failedDir.entryList(QStringList{"voxkey.pre-v2-*.db"},QDir::Files);
    CHECK(safeCopies.size()==1);CHECK(readFile(failedDir.filePath(safeCopies.first()))==failedInput);
    // Windows' read-only file attribute is effective without changing ACLs.
#ifdef Q_OS_WIN
    const auto oldPerms=QFile::permissions(db);
    CHECK(QFile::setPermissions(db,QFile::ReadOwner|QFile::ReadGroup|QFile::ReadOther));
    {
        auto s=StoreTestAccess::create(moved);QString why;CHECK(!s->open(&why));CHECK(why.contains("voxkey.db"));
    }
    CHECK(QFile::setPermissions(db,oldPerms));
#endif
    CHECK(!before.contains("not persisted"));
    // Unrecognized/newer, damaged, or non-directory locations: fail visibly,
    // do not overwrite or fall back to the caller's working directory.
    sql(db,{"PRAGMA user_version=777"});
    const auto newer=readFile(db);
    {
        auto s=StoreTestAccess::create(moved);QString error;CHECK(!s->open(&error));CHECK(error.contains("voxkey.db"));CHECK(readFile(db)==newer);
    }
    CHECK(root.mkpath("broken/Data"));putFile(root.filePath("broken/Data/voxkey.db"),"not sqlite");
    {
        auto s=StoreTestAccess::create(root.filePath("broken"));QString error;CHECK(!s->open(&error));CHECK(error.contains("voxkey.db"));
        CHECK(readFile(root.filePath("broken/Data/voxkey.db"))=="not sqlite");
    }
    CHECK(root.mkdir("nodir"));putFile(root.filePath("nodir/Data"),"a file");
    { auto s=StoreTestAccess::create(root.filePath("nodir"));QString error;CHECK(!s->open(&error));CHECK(!error.isEmpty()); }
    CHECK(!QFileInfo::exists(root.filePath("workdir/Data")));CHECK(QDir::setCurrent(oldCwd));
    QTextStream(stdout)<<"storage: "<<checks<<" assertions passed\n";return 0;
}