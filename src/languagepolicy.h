#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QLocale>
#include <QStringList>

// Keep user intent in storage. Resolve it against each model at the point of use.
namespace voxlang {
inline QString base(QString code) {
    code = code.trimmed().toLower().replace('_', '-').section('-', 0, 0);
    if (code == "tl") return "fil";
    if (code == "no") return "nb";
    if (code == "iw") return "he";
    if (code == "jw") return "jv";
    return code;
}
inline QStringList codes(const QJsonObject &model) {
    QStringList out;
    for (const auto &v : model["languages"].toArray()) {
        const auto code = v.toString().trimmed();
        if (!code.isEmpty() && !out.contains(code)) out << code;
    }
    return out;
}
inline QString match(const QStringList &supported, const QString &intent) {
    for (const auto &code : supported)
        if (code.compare(intent, Qt::CaseInsensitive) == 0) return code;
    const auto wanted = base(intent);
    for (const auto &code : supported)
        if (base(code) == wanted) return code;
    return {};
}
inline QStringList preferences(const QStringList &spoken, const QString &selected) {
    QStringList result;
    for (const auto &lang : spoken) {
        const auto key = base(lang);
        if (!key.isEmpty() && !result.contains(key)) result << key;
    }
    if (result.isEmpty()) {
        auto fallback = selected == "auto" ? base(QLocale::system().name()) : base(selected);
        result << (fallback.isEmpty() || fallback == "c" ? QStringLiteral("en") : fallback);
    }
    return result;
}
struct Selection {
    QString language;
    QStringList allowed;
    bool automatic = false;
    bool useDetector = false;
};

inline Selection resolve(const QJsonObject &model, const QString &intent, const QStringList &spoken,
                         const QStringList &detectorCodes, bool always, bool live = false) {
    const auto supported = codes(model);
    const auto caps = model["capabilities"].toObject();
    const bool native = caps["languageDetection"].toBool(caps["languageDetect"].toBool(supported.isEmpty()));
    Selection result;
    // The worker intersects detector labels with exact ASR labels. Never give it
    // an empty intersection, or use the batch detector during live recognition.
    if (!live && supported.size() != 1 && (always || !native)) {
        for (const auto &code : supported.isEmpty() ? detectorCodes : supported) {
            if (!detectorCodes.contains(code)) continue;
            if (!spoken.isEmpty() && match(spoken, code).isEmpty()) continue;
            result.allowed << code;
        }
    }
    result.automatic = supported.size() != 1 && (native || !result.allowed.isEmpty());
    if (intent != "auto" && !intent.isEmpty())
        result.language = supported.isEmpty() ? intent : match(supported, intent);
    if (result.language.isEmpty() && result.automatic) {
        result.language = "auto";
        result.useDetector = !result.allowed.isEmpty();
    }
    if (result.language.isEmpty() && spoken.size() == 1)
        result.language = match(supported, spoken.first());
    if (result.language.isEmpty()) result.language = match(supported, "en");
    if (result.language.isEmpty()) result.language = supported.value(0, "auto");
    return result;
}
} // namespace voxlang
