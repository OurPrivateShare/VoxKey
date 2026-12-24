#include "recommendations.h"
#include <QJsonArray>
#include <QSet>
#include <QCollator>
#include <QLocale>
#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>
namespace {
constexpr double infinity = std::numeric_limits<double>::infinity();
QString canonical(QString s) {
    s = s.trimmed().toLower().section('-', 0, 0);
    if (s == "tl")
        return "fil";
    if (s == "no")
        return "nb";
    if (s == "iw")
        return "he";
    if (s == "jw")
        return "jv";
    return s;
}
QStringList prefs(const QStringList &ls) {
    QStringList ret;
    for (const auto &l : ls) {
        auto k = canonical(l);
        if (!k.isEmpty() && !ret.contains(k))
            ret << k;
    }
    return ret;
}
QSet<QString> codes(const QJsonObject &model) {
    QSet<QString> s;
    for (auto l : model["languages"].toArray())
        s.insert(canonical(l.toString()));
    return s;
}
bool offered(const QJsonObject &m) {
    auto f = m["files"].toObject()[m["quant"].toString()].toObject()["filename"].toString();
    return m["role"].toString() == "asr" && m["curated"].toBool() && !f.isEmpty() && !f.contains('/') &&
           !f.contains('\\');
}
double number(const QJsonObject &o, const char *k, double fallback = infinity) {
    auto v = o[QString::fromLatin1(k)];
    return v.isDouble() && std::isfinite(v.toDouble()) ? v.toDouble() : fallback;
}
struct Method {
    double duration, trade, offset, instant, wWorst, streamDisc, overall, quality, fast, accurate,
        experimental;
    explicit Method(const QJsonObject &m)
        : duration(number(m, "dictationSeconds", 30)), trade(number(m, "speedTradeErrorShare", .2)),
          offset(number(m, "errorOffsetPercent", 3)), instant(number(m, "instantWaitSeconds", 1.5)),
          wWorst(number(m, "worstLanguageWeight", .5)), streamDisc(number(m, "streamingErrorDiscount", .05)),
          overall(number(m, "overallMaxWaitSeconds", 5)), quality(number(m, "maxLanguageErrorPercent", 20)),
          fast(number(m, "fastCpuMaxWaitSeconds", 4)), accurate(number(m, "accurateMaxWaitSeconds", 10)),
          experimental(number(m, "experimentalMaxErrorPercent", 30)) {}
};
struct Item {
    QString id, name;
    int missing = 0;
    bool manual = false, stream = false;
    double error = infinity, worst = infinity, lower = infinity, accel = infinity, cpu = infinity;
};
double cost(const Method &m, const Item &i, double wait) {
    const double combined =
        (i.error * (1 - m.wWorst) + i.worst * m.wWorst) * (i.stream ? (1 - m.streamDisc) : 1);
    return std::log(combined + m.offset) +
           std::log(1 / (1 - m.trade)) / std::log(3.) * std::log(std::max(wait, m.instant));
}
std::vector<Item> items(const QJsonObject &c, const QStringList &wanted, const Method &m) {
    auto models = c["models"].toArray();
    auto results = c["results"].toObject();
    QSet<QString> detectable;
    for (auto entry : models) {
        auto o = entry.toObject();
        if (o["id"] == c["languageDetector"]) {
            detectable = codes(o);
            break;
        }
    }
    std::vector<Item> out;
    for (auto entry : models) {
        auto o = entry.toObject();
        if (!offered(o))
            continue;
        Item i;
        i.id = o["id"].toString();
        i.name = o["name"].toString();
        const auto ls = codes(o);
        const auto caps = o["capabilities"].toObject();
        i.stream = caps["streaming"].toBool();
        auto res = results[i.id].toObject();
        auto acc = res["accuracy"].toObject();
        auto perf = res["performance"].toObject();
        bool measured = !wanted.empty();
        double logs = 0, worst = -1;
        for (const auto &lang : wanted) {
            if (!ls.contains(lang))
                ++i.missing;
            if (wanted.size() > 1 && ls.size() > 1 && !caps["languageDetection"].toBool() &&
                ls.contains(lang) && !detectable.contains(lang))
                i.manual = true;
            const auto cell = acc[lang].toObject();
            const double e = number(cell, "error");
            if (!std::isfinite(e) || e < 0)
                measured = false;
            else {
                if (e > worst) {
                    worst = e;
                    i.lower = number(cell, "ciLower");
                }
                logs += std::log(e);
            }
        }
        if (measured) {
            i.worst = worst;
            i.error = std::exp(logs / wanted.size());
        }
        const double gpu = number(perf, "accelerated", 0), cpu = number(perf, "cpu", 0);
        if (gpu > 0)
            i.accel = m.duration / gpu;
        if (cpu > 0)
            i.cpu = m.duration / cpu;
        out.push_back(std::move(i));
    }
    return out;
}
using Pool = std::vector<const Item *>;
template <class F> Pool filter(const Pool &in, F pred) {
    Pool r;
    for (const Item *i : in)
        if (pred(*i))
            r.push_back(i);
    return r;
}
template <class F> const Item *lowest(const Pool &p, F key) {
    const Item *best = nullptr;
    for (auto i : p)
        if (!best || key(*i) < key(*best))
            best = i;
    return best;
}
struct Result {
    QHash<QString, QStringList> roles;
    QHash<QString, QString> status;
};
Result picks(const QJsonObject &catalog, const QStringList &langs) {
    Result r;
    const auto wanted = prefs(langs);
    if (wanted.isEmpty() || catalog["schema"].toInt() != 2)
        return r;
    const Method m(catalog["methodology"].toObject());
    const auto rows = items(catalog, wanted, m);
    Pool speaking;
    for (const auto &i : rows)
        if (!i.missing)
            speaking.push_back(&i);
    const auto scored =
        filter(speaking, [](const Item &i) { return std::isfinite(i.error) && std::isfinite(i.accel); });
    if (scored.empty()) {
        auto p = filter(speaking, [](const Item &i) { return !i.manual; });
        if (p.empty())
            p = speaking;
        if (p.empty())
            return r;
        QCollator collator{QLocale(QLocale::English)};
        collator.setCaseSensitivity(Qt::CaseInsensitive);
        const auto winner = *std::min_element(
            p.begin(), p.end(), [&](auto a, auto b) { return collator.compare(a->name, b->name) < 0; });
        r.roles[winner->id] = QStringList{"best", "fast", "accurate"};
        r.status[winner->id] = "unbenchmarked";
        return r;
    }
    auto good = filter(scored, [&](auto &i) { return i.worst < m.quality; });
    auto p = filter(good, [](auto &i) { return !i.manual; });
    if (p.empty())
        p = good.empty() ? scored : good;
    auto overallBudget = filter(p, [&](auto &i) { return i.accel <= m.overall; });
    auto accuracyBudget = filter(p, [&](auto &i) { return i.accel <= m.accurate; });
    auto speedBudget = filter(p, [&](auto &i) { return i.cpu <= m.fast; });
    auto withCpu = filter(p, [](auto &i) { return std::isfinite(i.cpu); });
    const Item *best = nullptr, *fast = nullptr, *accurate = nullptr;
    if (good.empty())
        best = fast = accurate = lowest(p, [](auto &i) { return i.worst + i.error / 1000; });
    else {
        auto score = [&](auto &i) { return cost(m, i, i.accel); };
        auto err = [](auto &i) { return i.error; };
        best = lowest(overallBudget, score);
        if (!best)
            best = lowest(accuracyBudget, score);
        if (!best)
            best = lowest(p, [](auto &i) { return i.accel + i.error / 1000; });
        fast = lowest(speedBudget, err);
        if (!fast)
            fast = lowest(withCpu, [](auto &i) { return i.cpu + i.error / 1000; });
        if (!fast)
            fast = best;
        accurate = lowest(accuracyBudget, err);
        if (!accurate)
            accurate = lowest(p, err);
    }
    auto add = [&](const Item *i, const QString &role) {
        r.roles[i->id] << role;
        r.status[i->id] = !good.empty()
                              ? "eligible"
                              : ((i->worst < m.experimental || i->lower <= m.experimental) ? "experimental"
                                                                                           : "unsupported");
    };
    add(best, "best");
    add(fast, "fast");
    add(accurate, "accurate");
    return r;
}
} // namespace
QHash<QString, QStringList> voxRecommendations(const QJsonObject &catalog, QStringList languages,
                                               bool accelerated) {
    Q_UNUSED(accelerated);
    return picks(catalog, languages).roles;
}
QHash<QString, QString> voxRecommendationStatus(const QJsonObject &catalog, QStringList languages) {
    return picks(catalog, languages).status;
}
double voxEstimatedWaitSeconds(const QJsonObject &c, const QString &id, bool accelerated) {
    auto p = c["results"].toObject()[id].toObject()["performance"].toObject();
    double x = number(p, accelerated ? "accelerated" : "cpu", 0);
    return x > 0 ? 30 / x : -1;
}
QStringList voxRecommendationOrder(const QJsonObject &c, QStringList languages, bool accelerated) {
    if (c["schema"].toInt() != 2)
        return {};
    auto wanted = prefs(languages);
    Method m(c["methodology"].toObject());
    auto rows = items(c, wanted, m);
    auto r = picks(c, wanted);
    auto byTier = [&](const Item &i) { return accelerated ? i.accel : i.cpu; };
    Pool scored;
    for (const auto &i : rows)
        if (!i.missing && std::isfinite(i.error) && std::isfinite(byTier(i)))
            scored.push_back(&i);
    auto ranked = filter(scored, [&](auto &i) { return i.worst <= m.quality; });
    if (ranked.empty())
        ranked = scored;
    std::stable_sort(ranked.begin(), ranked.end(),
                     [&](auto a, auto b) { return cost(m, *a, byTier(*a)) < cost(m, *b, byTier(*b)); });
    QHash<QString, int> rank;
    for (size_t j = 0; j < ranked.size(); ++j)
        rank.insert(ranked[j]->id, static_cast<int>(j));
    auto order = [&](const Item &i) {
        auto tags = r.roles.value(i.id);
        if (!tags.empty())
            return std::make_pair(0, tags.contains("best") ? 0. : tags.contains("fast") ? 1. : 2.);
        double value =
            rank.contains(i.id) ? rank.value(i.id) : 100 + (std::isfinite(i.error) ? i.error : 99.);
        return std::make_pair(i.missing ? 2 + i.missing : 1, value);
    };
    std::stable_sort(rows.begin(), rows.end(),
                     [&](const auto &a, const auto &b) { return order(a) < order(b); });
    QStringList result;
    for (const auto &i : rows)
        result << i.id;
    return result;
}

#include <QDir>
#include <QFileInfo>
QList<VoxRetiredModel> voxRetiredModels(const QJsonObject &catalog, const QString &modelsDirectory) {
    if (modelsDirectory.isEmpty())
        return {};
    QFileInfo dirInfo(modelsDirectory);
    if (!dirInfo.isAbsolute() || !dirInfo.isDir() || dirInfo.isSymLink())
        return {};
    const QDir dir(modelsDirectory);
    const auto all = catalog["models"].toArray();
    QHash<QString, QString> ids;
    for (const auto &v : all) {
        const auto m = v.toObject();
        if (m["role"].toString() == "asr")
            ids.insert(m["repository"].toString(), m["id"].toString());
    }
    struct Old {
        const char *id;
        const char *name;
        const char *first;
        const char *second;
        const char *repo;
    };
    static constexpr Old table[] = {
        {"parakeet-tdt-0.6b-v2", "Parakeet V2", "parakeet-tdt-0.6b-v2-int8", nullptr,
         "parakeet-tdt-0.6b-v2-gguf"},
        {"parakeet-tdt-0.6b-v3", "Parakeet V3", "parakeet-tdt-0.6b-v3-int8", nullptr,
         "parakeet-tdt-0.6b-v3-gguf"},
        {"moonshine-base", "Moonshine Base", "moonshine-base", nullptr, "moonshine-base-gguf"},
        {"moonshine-tiny-streaming-en", "Moonshine V2 Tiny", "moonshine-tiny-streaming-en", nullptr,
         "moonshine-streaming-tiny-gguf"},
        {"moonshine-small-streaming-en", "Moonshine V2 Small", "moonshine-small-streaming-en", nullptr,
         "moonshine-streaming-small-gguf"},
        {"moonshine-medium-streaming-en", "Moonshine V2 Medium", "moonshine-medium-streaming-en", nullptr,
         "moonshine-streaming-medium-gguf"},
        {"sense-voice-int8", "SenseVoice", "sense-voice-int8", nullptr, "SenseVoiceSmall-gguf"},
        {"gigaam-v3-e2e-ctc", "GigaAM v3", "giga-am-v3-int8", "giga-am-v3.int8.onnx",
         "gigaam-v3-e2e-ctc-gguf"},
        {"canary-180m-flash", "Canary 180M Flash", "canary-180m-flash", nullptr, "canary-180m-flash-gguf"},
        {"canary-1b-v2", "Canary 1B v2", "canary-1b-v2", nullptr, "canary-1b-v2-gguf"},
        {"cohere-int8", "Cohere", "cohere-int8", nullptr, "cohere-transcribe-03-2026-gguf"}};
    QList<VoxRetiredModel> result;
    for (const auto &f : table) {
        VoxRetiredModel old;
        old.name = QString::fromLatin1(f.name);
        old.id = QString::fromLatin1(f.id);
        old.replacementRepository = "handy-computer/" + QString::fromLatin1(f.repo);
        old.replacementId = ids.value(old.replacementRepository);
        for (const char *n : {f.first, f.second}) {
            if (!n)
                continue;
            const auto leaf = QString::fromLatin1(n);
            const QFileInfo found(dir.filePath(leaf));
            if (found.exists() && !found.isSymLink())
                old.presentLeafNames << leaf;
        }
        if (!old.presentLeafNames.isEmpty())
            result << old;
    }
    return result;
}