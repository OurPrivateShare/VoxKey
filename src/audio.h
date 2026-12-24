#pragma once
#include <QString>
#include <atomic>
#include <memory>
namespace vox {
struct Prepared {
    QString name, error;
};
// Converts an existing file to the worker's PCM format. Destination must be a
// fresh VoxKey-owned scratch file, never the user's original.
Prepared normalize(const QString &source, const QString &scratch,
                   const std::shared_ptr<std::atomic_bool> &cancel);
} // namespace vox
