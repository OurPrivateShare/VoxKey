#include "scripttext.h"
#include <QFile>
#include <QHash>
#include <QLocale>
#include <QRegularExpression>
#include <QResource>
#include <QStringList>
static void openccResource() { Q_INIT_RESOURCE(opencc); }
namespace {
struct Table {
    QHash<QString, QString> words;
    int longest = 1;
    explicit Table(QStringList names) {
        openccResource();
        for (auto n : names) {
            QFile f(":/opencc/" + n);
            if (!f.open(QIODevice::ReadOnly))
                continue;
            while (!f.atEnd()) {
                const auto line = QString::fromUtf8(f.readLine()).trimmed();
                if (line.isEmpty() || line.startsWith('#'))
                    continue;
                const int tab = line.indexOf('\t');
                if (tab <= 0)
                    continue;
                auto key = line.left(tab), value = line.mid(tab + 1).section(' ', 0, 0);
                words.insert(key, value);
                longest = qMax(longest, key.size());
            }
        }
    }
    QString apply(const QString &s) const {
        QString out;
        out.reserve(s.size());
        for (int i = 0; i < s.size();) {
            if (s[i].unicode() < 128) {
                out += s[i++];
                continue;
            }
            bool found = false;
            for (int n = qMin(longest, s.size() - i); n > 0; --n) {
                auto v = words.constFind(s.mid(i, n));
                if (v != words.constEnd()) {
                    out += *v;
                    i += n;
                    found = true;
                    break;
                }
            }
            if (!found)
                out += s[i++];
        }
        return out;
    }
};
} // namespace
QString voxChineseDefault() {
    const auto s = QLocale::system();
    if (s.language() != QLocale::Chinese)
        return "as_transcribed";
    if (s.country() == QLocale::HongKong || s.country() == QLocale::Macau)
        return "traditional_hk";
    if (s.country() == QLocale::Taiwan)
        return "traditional_tw";
    return s.script() == QLocale::TraditionalHanScript ? "traditional_tw" : "simplified";
}
QString voxChineseText(QString text, const QString &style, const QString &lang) {
    if (style == "as_transcribed" || lang.startsWith("ja", Qt::CaseInsensitive) ||
        lang.startsWith("ko", Qt::CaseInsensitive))
        return text;
    static const QRegularExpression cjk("[\\x{3400}-\\x{9fff}]"),
        kana("[\\x{3040}-\\x{30ff}\\x{ac00}-\\x{d7a3}]");
    if (!text.contains(cjk) || text.contains(kana))
        return text;
    if (style == "simplified") {
        static const Table t({"TSCharacters", "TSPhrases"});
        return t.apply(text);
    }
    if (style == "traditional_tw" || style == "traditional_hk") {
        static const Table s({"STCharacters", "STPhrases"});
        auto common = s.apply(text);
        if (style == "traditional_hk") {
            static const Table hk(QStringList{"HKVariants"});
            return hk.apply(common);
        }
        static const Table tw({"TWVariants", "TWPhrasesIT", "TWPhrasesName", "TWPhrasesOther"});
        return tw.apply(common);
    }
    return text;
}
