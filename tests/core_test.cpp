#include "session.h"
#include "languagepolicy.h"
#include "scripttext.h"
#include "vocabulary.h"
#include <QCoreApplication>
#include <QDir>
#include <QJsonObject>
#include <cstdio>
#include <QTemporaryDir>
struct StoreTestAccess {
    static std::unique_ptr<Store> make(const QString &path) {
        return std::unique_ptr<Store>(new Store(path));
    }
};
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QTemporaryDir directory(QDir(app.applicationDirPath()).filePath("core-test-XXXXXX"));
    auto scoped = StoreTestAccess::make(directory.path());
    auto &db = *scoped;
    QString err;
    if (!db.open(&err)) {
        fprintf(stderr, "%s\n", qPrintable(err));
        return 2;
    }
    ModelLibrary m(&db);
    QJsonArray a = m.rows();
    int asr = 0, other = 0;
    for (const auto &v : a) {
        if (v.toObject()["role"] == "asr")
            ++asr;
        else
            ++other;
    }
    if (asr < 78 || other < 6 || m.path("local:../escape.gguf").size() || !m.entry("invalid").isEmpty())
        return 1;
    db.setValue("filler_word_removal_enabled", true);
    db.setValue("custom_filler_words", QStringList{"um"});
    if (Session::tidy(&db, "um  number") != "number" || Session::tidy(&db, "dumb") != "dumb")
        return 3;
    auto args = Session::arguments(&db, "a path", "b.wav");
    if (!args.contains("--language") || !args.contains("a path") || !args.contains("--json"))
        return 4;
    if (voxChineseText(QString::fromUtf8("汉语"), "traditional_tw", "zh") !=
            QString::fromUtf8("漢語") ||
        voxChineseText(QString::fromUtf8("漢語"), "simplified", "zh") != QString::fromUtf8("汉语") ||
        voxChineseText(QString::fromUtf8("日本語かな"), "simplified", "ja") !=
            QString::fromUtf8("日本語かな"))
        return 5;
    if (voxApplyVocabulary("vox key!", QStringList{"VoxKey"}, 0.18) != "VoxKey!" ||
        voxFillerDefaults("de").contains("um") || !voxFillerDefaults("en-US").contains("um"))
        return 6;
    // A fixed language is a preference. Switching model families must not overwrite it.
    db.setValue("selected_language","yue");
    auto languageFor=[&](const QString &model){
        const auto params=Session::arguments(&db,"any.gguf","a.wav",model);
        return params.value(params.indexOf("--language")+1);
    };
    if(languageFor("SenseVoiceSmall")!="yue" || languageFor("whisper-tiny.en")!="en" ||
       db.value("selected_language")!="yue")return 7;
    db.setValue("spoken_languages",QStringList{"fr"});
    if(languageFor("canary-180m-flash")!="fr")return 8;
    const QJsonObject localized{{"languages",QJsonArray{"en-US","pt-BR","pt-PT","fr-FR"}}};
    if(voxlang::resolve(localized,"pt",{}, {},false).language!="pt-BR" ||
       voxlang::resolve(localized,"pt-PT",{}, {},false).language!="pt-PT")return 9;
    const QJsonObject manual{{"languages",QJsonArray{"en","fr"}}};
    const auto autoChoice=voxlang::resolve(manual,"auto",{"en","zh"},{"en","zh","fr"},false);
    if(!autoChoice.useDetector || autoChoice.allowed!=QStringList{"en"} ||
       voxlang::resolve(manual,"auto",{"zh"},{"zh"},false).language!="en" ||
       voxlang::resolve(manual,"auto",{"fr"},{"en","fr"},false,true).language!="fr")return 10;
    if(voxlang::match({"nb-NO"},"no")!="nb-NO"||voxlang::match({"zh-CN"},"yue")!="")return 11;
    printf("catalog, safe portable paths, word boundaries and worker arguments OK\n");
    return 0;
}
