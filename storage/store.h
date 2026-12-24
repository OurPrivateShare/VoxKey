#pragma once
#include <QList>
#include <QString>
#include <QVariant>
#include <memory>

// Metadata for one completed recognition. Empty means unknown, not inferred.
struct HistoryDetails {
    QString rawText, processedText, postPrompt, sourceName, language;
    QString postStatus = QStringLiteral("none"); // none, applied, failed; unknown for legacy rows
    QString languageSource; // detected, selected, model, single, translated, or empty
    bool postRequested = false;
    bool translated = false; // output translated; language still describes the input
};

struct HistoryEntry {
    qint64 id = 0, createdAt = 0; // Unix milliseconds, UTC.
    bool favorite = false, isFile = false;
    QString text, audioPath, model;
    QString rawText, processedText, postPrompt, sourceName, language, postStatus, languageSource;
    bool postRequested = false;
    bool translated = false; // output translated; language still describes the input
};

// One Store per thread. Its SQLite connection is never shared with another thread.
class Store {
public:
    Store();
    ~Store();
    Store(const Store &) = delete;
    Store &operator=(const Store &) = delete;
    bool open(QString *error = nullptr);
    QString dataDir() const;
    QString lastError() const;
    QString cleanupWarning() const;
    QVariant value(const QString &key, const QVariant &fallback = {}) const;
    bool setValue(const QString &key, const QVariant &v);
    bool setValues(const QVariantMap &values); // one transaction; ordinary settings only
    bool setHistoryLimit(int limit);
    QList<HistoryEntry> history(int limit = 100, int offset = 0, const QString &filter = {}) const;
    // Paged rows omit long raw/processed/prompt strings. Read these only when selected.
    HistoryEntry historyEntry(qint64 id) const; // id=0 for missing/deleted
    // Copies input audio, never moves or deletes it. 0=disabled; -1=error.
    qint64 addHistory(const QString &text, const QString &wavPath = {},
                      bool isFile = false, const QString &model = {});
    qint64 addDetailedHistory(const QString &text, const QString &wavPath, bool isFile,
                              const QString &model, const HistoryDetails &details);
    bool updateDetailedTranscript(qint64 id, const QString &text, const QString &model,
                                  const HistoryDetails &details);
    bool setFavorite(qint64 id, bool favorite);
    bool removeHistory(qint64 id);
    bool updateTranscript(qint64 id, const QString &text);
private:
    struct Impl;
    std::unique_ptr<Impl> d;
    friend struct StoreTestAccess; // Allows isolated install roots only in tests.
    explicit Store(const QString &applicationDirectory);
};