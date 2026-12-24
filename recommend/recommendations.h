#pragma once
#include <QHash>
#include <QJsonObject>
#include <QStringList>
// Model IDs map to their genuine roles, in best/fast/accurate order. The
// upstream recommendation badges are the same for both machine tiers.
QHash<QString, QStringList> voxRecommendations(const QJsonObject &catalog, QStringList languages,
                                               bool accelerated);
double voxEstimatedWaitSeconds(const QJsonObject &catalog, const QString &modelId, bool accelerated);
QStringList voxRecommendationOrder(const QJsonObject &catalog, QStringList languages, bool accelerated);
// "eligible", "experimental", "unsupported" or "unbenchmarked", or empty.
QHash<QString, QString> voxRecommendationStatus(const QJsonObject &catalog, QStringList languages);

struct VoxRetiredModel {
    QString name, id, replacementRepository, replacementId;
    QStringList presentLeafNames;
};
// Only inspects known leaf names below the caller's portable Data/models root.
// No automatic deletion, migration or search in Handy/system/user directories.
QList<VoxRetiredModel> voxRetiredModels(const QJsonObject &catalog, const QString &modelsDirectory);