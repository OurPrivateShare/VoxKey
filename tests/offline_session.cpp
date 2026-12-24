#include "session.h"
#include <QApplication>
#include <QFileInfo>
#include <QTimer>
#include <cstdio>
// Run the executable from an isolated candidate directory. Existing sample
// audio only; never start recording, enable a global hotkey, or paste.
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    app.setProperty("voxkeyNoTray", true);
    if (argc != 4)
        return 64;
    Store db;
    QString err;
    if (!db.open(&err))
        return 2;
    if (!db.history().isEmpty())
        return 65;
    db.setValue("keyboard_implementation", "none");
    db.setValue("always_on_microphone", false);
    db.setValue("start_hidden", true);
    db.setValue("audio_feedback", false);
    db.setValue("selected_language", "en");
    db.setValue("vad_enabled", false);
    db.setValue("post_process_enabled", false);
    db.setValue("transcribe_backend", "cpu");
    db.setValue("overlay_style", "none");
    db.setHistoryLimit(0);
    ModelLibrary m(&db);
    const auto id = app.arguments()[1], wav = app.arguments()[2], word = app.arguments()[3];
    m.action("select", id);
    if (m.activeId() != id || !QFileInfo(wav).isFile())
        return 3;
    MainWindow ui(&db);
    PlatformIO platform;
    Session s(&db, &m, &platform, &ui);
    s.addFiles(QStringList{wav, wav});
    QTimer check;
    int result = 1;
    QObject::connect(&check, &QTimer::timeout, &app, [&] {
        auto entries = db.history();
        if (entries.size() < 2)
            return;
        for (const auto &row : entries) {
            const auto e = db.historyEntry(row.id);
            if (!e.isFile || !e.text.contains(word, Qt::CaseInsensitive) ||
                !QFileInfo::exists(e.audioPath) || e.rawText != e.text || !e.processedText.isEmpty() ||
                !e.postPrompt.isEmpty() || e.postStatus != "none" || e.postRequested || e.translated ||
                e.sourceName != QFileInfo(wav).fileName() || e.language != "en" ||
                e.languageSource != "selected") {
                result = 4;
                app.quit();
                return;
            }
        }
        result = 0;
        app.quit();
    });
    check.start(400);
    QTimer::singleShot(360000, &app, &QCoreApplication::quit);
    app.exec();
    fprintf(stdout, "queue_history=%d exit=%d\n", db.history().size(), result);
    return result;
}
