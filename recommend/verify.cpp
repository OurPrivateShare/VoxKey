#include "recommendations.h"
#include <QCoreApplication>
#include <QFile>
#include <QTemporaryDir>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QDebug>
#include <cmath>
namespace {
QJsonDocument load(const QString &p) {
    QFile f(p);
    if (!f.open(QIODevice::ReadOnly))
        qFatal("Cannot open given fixture");
    return QJsonDocument::fromJson(f.readAll());
}
QStringList strings(const QJsonArray &a) {
    QStringList l;
    for (const auto &v : a)
        l << v.toString();
    return l;
}
} // namespace
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    if (app.arguments().size() != 3)
        return 2;
    const auto c = load(app.arguments()[1]).object();
    const auto ref = load(app.arguments()[2]).array();
    int count = 0;
    bool changed = false;
    if (ref.size() < 50)
        return 3;
    for (const auto &v : ref) {
        auto f = v.toObject();
        auto ls = strings(f["languages"].toArray());
        auto rr = f["picks"].toArray();
        QHash<QString, QStringList> expected;
        QHash<QString, QString> status;
        for (const auto &e : rr) {
            auto p = e.toObject();
            auto id = p["id"].toString();
            expected[id] = strings(p["roles"].toArray());
            status[id] = p["status"].toString();
        }
        if (voxRecommendations(c, ls, true) != expected || voxRecommendations(c, ls, false) != expected ||
            voxRecommendationStatus(c, ls) != status) {
            qCritical() << "Mismatch" << ls << expected << voxRecommendations(c, ls, false);
            return 4;
        }
        if (ls == QStringList{"en"}) {
            const auto en = c["englishPicks"].toObject();
            for (auto i = en.begin(); i != en.end(); ++i) {
                if (!expected.value(i.value().toString()).contains(i.key()))
                    return 5;
            }
        }
        if (!ls.empty() && !changed)
            changed = voxRecommendationOrder(c, ls, false) != voxRecommendationOrder(c, ls, true);
        ++count;
    }
    if (!changed || voxEstimatedWaitSeconds(c, "absent", false) >= 0)
        return 6;
    for (const auto &v : c["models"].toArray()) {
        auto m = v.toObject();
        if (m["role"].toString() == "vad" &&
            voxRecommendationOrder(c, {"zh"}, false).contains(m["id"].toString()))
            return 7;
    }
    QTemporaryDir temp(QDir::current().absoluteFilePath("retired-oracle-XXXXXX"));
    if (!temp.isValid())
        return 8;
    QDir d(temp.path());
    if (!d.mkdir("moonshine-base") || !d.mkdir("unrelated"))
        return 8;
    QFile marker(d.filePath("giga-am-v3.int8.onnx"));
    if (!marker.open(QIODevice::WriteOnly))
        return 8;
    marker.close();
    const auto retired = voxRetiredModels(c, temp.path());
    if (retired.size() != 2 || retired[0].id != "moonshine-base" || retired[1].replacementId.isEmpty() ||
        !QFileInfo::exists(marker.fileName()))
        return 9;
    qInfo() << "PASS" << count
            << "official recommendation cases / both tiers / English picks / distinct hardware ranking";
    return 0;
}
