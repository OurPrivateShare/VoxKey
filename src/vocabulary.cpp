#include "vocabulary.h"
#include <QRegularExpression>
#include <QVector>
#include <algorithm>
namespace {
QString key(QString w) {
    static const QRegularExpression junk("[^a-z0-9]");
    return w.toLower().remove(junk);
}
QString phonetic(const QString &s){if(s.isEmpty())return {};QString out=s.left(1).toUpper();const QByteArray codes("01230120022455012623010202");char previous=0;for(int i=0;i<s.size();++i){const ushort ch=s[i].unicode();if(ch<'a'||ch>'z')return {};const char code=codes[int(ch-'a')];if(i&&code!='0'&&code!=previous&&out.size()<4)out+=QChar::fromLatin1(code);if(ch!='h'&&ch!='w')previous=code;}return out.leftJustified(4,'0');}
int distance(const QString &a, const QString &b) {
    QVector<int> row(b.size() + 1);
    for (int j = 0; j < row.size(); ++j)
        row[j] = j;
    for (int i = 1; i <= a.size(); ++i) {
        int prev = row[0];
        row[0] = i;
        for (int j = 1; j <= b.size(); ++j) {
            int was = row[j];
            row[j] = std::min({was + 1, row[j - 1] + 1, prev + int(a[i - 1] != b[j - 1])});
            prev = was;
        }
    }
    return row.last();
}
} // namespace
QString voxApplyVocabulary(QString text, const QStringList &words, double tolerance,const std::atomic_bool *stop) {
    if (words.isEmpty() || text.isEmpty())
        return text;
    struct Term {
        QString raw, key;
    };
    QVector<Term> terms;
    static const QRegularExpression allowed("^[A-Za-z0-9 ._+#'-]+$"), token("[A-Za-z0-9]+");
    for (const auto &word : words) {
        auto w = word.trimmed(), k = key(w);
        if (w.size() <= 64 && allowed.match(w).hasMatch() && !k.isEmpty())
            terms.append({w, k});
        if (terms.size() >= 256)
            break;
    }
    if (terms.isEmpty())
        return text;
    struct Span {
        int start, len;
    };
    QVector<Span> spans;
    auto matches = token.globalMatch(text);
    while (matches.hasNext()) {
        auto m = matches.next();
        spans.append({m.capturedStart(), m.capturedLength()});
    }
    QString result;
    int previous = 0;
    for (int i = 0; i < spans.size();) {if(stop&&stop->load())return {};
        const int begin = spans[i].start;
        int chosen = 0, end = begin;
        QString replacement, candidate;
        double best = 1.1;
        for (int n = 1; n <= 3 && i + n <= spans.size(); ++n) {
            const auto part = spans[i + n - 1];
            if (n > 1) {
                auto prev = spans[i + n - 2];
                if (!text.mid(prev.start + prev.len, part.start - prev.start - prev.len)
                         .trimmed()
                         .isEmpty())
                    break;
            }
            candidate += text.mid(part.start, part.len).toLower();
            if (candidate.size() > 50)
                break;
            for (const auto &term : terms) {
                int big = qMax(candidate.size(), term.key.size());
                if (qAbs(candidate.size() - term.key.size()) > qMax(2, big / 4))
                    continue;
                double score = candidate == term.key ? 0. : double(distance(candidate, term.key)) / big;const auto sound=phonetic(candidate);if(!sound.isEmpty()&&sound==phonetic(term.key))score*=.3;
                if (score <= qBound(0., tolerance, .35) && score < best) {
                    best = score;
                    chosen = n;
                    end = part.start + part.len;
                    replacement = term.raw;
                }
            }
        }
        if (chosen) {
            result += text.mid(previous, begin - previous);
            result += replacement;
            previous = end;
            i += chosen;
        } else
            ++i;
    }
    return result + text.mid(previous);
}
QStringList voxFillerDefaults(QString lang) {
    QStringList list{"uh",
                     "uhm",
                     "umm",
                     "uhh",
                     "uhhh",
                     "ehh",
                     "ehm",
                     "ahm",
                     "hmm",
                     "hm",
                     "mmm",
                     QString::fromUtf8("хм"),
                     QString::fromUtf8("ммм")};
    lang = lang.toLower().section('-', 0, 0).section('_', 0, 0);
    if (lang == "en")
        list << "um" << "ah" << "eh";
    else if (lang == "de")
        list << QString::fromUtf8("äh") << QString::fromUtf8("ähm");
    else if (lang == "fr")
        list << "euh";
    return list;
}
