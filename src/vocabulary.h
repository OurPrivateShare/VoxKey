#pragma once
#include <QStringList>
#include <atomic>
QString voxApplyVocabulary(QString text, const QStringList &words, double tolerance,const std::atomic_bool *stop=nullptr);
QStringList voxFillerDefaults(QString language);
