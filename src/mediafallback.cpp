#include "mediafallback.h"
#include <QAudioDecoder>
#include <QAudioBuffer>
#include <QCoreApplication>
#include <QDataStream>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QTimer>
namespace {
void pcmHeader(QFile &f, quint32 n) {
    QDataStream s(&f);
    s.setByteOrder(QDataStream::LittleEndian);
    s.writeRawData("RIFF", 4);
    s << quint32(36 + n);
    s.writeRawData("WAVEfmt ", 8);
    s << quint32(16) << quint16(1) << quint16(1) << quint32(16000) << quint32(32000) << quint16(2)
      << quint16(16);
    s.writeRawData("data", 4);
    s << n;
}
} // namespace
// Runs on the file-decoding worker (or headless CLI), not the GUI thread.
// A packaged local-only helper, when available, is preferred to host codecs.
vox::Prepared vox::mediaNormalize(const QString &source, const QString &scratch,
                                  const std::shared_ptr<std::atomic_bool> &cancel) {
    const QString decodedName = QFileInfo(source).absoluteFilePath();
    QString format = QFileInfo(source).suffix().toLower();
    const QStringList supported{"m4a", "aac", "ogg",  "oga", "opus", "aif",  "aiff", "mp4",
                                "m4v", "mov", "webm", "wav", "mp3",  "flac", "mkv"};
    if (!supported.contains(format))
        return {{}, "未识别的音频格式。"};
    const auto helper = QDir(QCoreApplication::applicationDirPath())
                            .filePath(
#ifdef Q_OS_WIN
                                "media/VoxKeyMedia.exe"
#else
                                "media/VoxKeyMedia"
#endif
                            );
    QFile out(scratch);
    if (!out.open(QIODevice::WriteOnly | QIODevice::NewOnly))
        return {{}, out.errorString()};
    auto fail = [&](const QString &e) {
        out.close();
        out.remove();
        return Prepared{{}, e};
    };
    pcmHeader(out, 0);
    qint64 bytes = 0;
    auto write = [&](const char *p, int size) {
        if (size < 0 || bytes + size > 0xffffffffLL - 36 || out.write(p, size) != size)
            return false;
        bytes += size;
        return true;
    };
    if (QFileInfo(helper).isExecutable() && !QFileInfo(helper).isSymLink()) {
        QProcess codec;
        codec.setStandardErrorFile(QProcess::nullDevice());
        codec.start(helper, QStringList{"-nostdin",
                                        "-hide_banner",
                                        "-loglevel",
                                        "error",
                                        "-protocol_whitelist",
                                        "file,pipe",
                                        "-format_whitelist",
                                        "mov,mp3,wav,flac,ogg,matroska,webm,aac,aiff",
                                        "-i",
                                        decodedName,
                                        "-map",
                                        "0:a:0",
                                        "-vn",
                                        "-sn",
                                        "-dn",
                                        "-ac",
                                        "1",
                                        "-ar",
                                        "16000",
                                        "-f",
                                        "s16le",
                                        "pipe:1"});
        if (!codec.waitForStarted(5000))
            return fail("不能启动便携解码器：" + codec.errorString());
        auto take = [&]() {
            const auto b = codec.readAllStandardOutput();
            return write(b.constData(), b.size());
        };
        while (codec.state() != QProcess::NotRunning) {
            if (cancel->load() || !take()) {
                codec.kill();
                codec.waitForFinished(2500);
                return fail(cancel->load() ? "已取消。" : "磁盘无法写入音频。");
            }
            codec.waitForReadyRead(125);
        }
        if (!take() || codec.exitStatus() != QProcess::NormalExit || codec.exitCode() != 0)
            return fail("媒体中没有可解码的音轨，或文件已损坏。");
    } else {
        // Do not feed playlists or externally-referenced movie tracks to an unrestricted system plugin.
        QFile sniff(source);
        if (!sniff.open(QIODevice::ReadOnly))
            return fail("不能读取媒体格式。");
        const auto sig = sniff.peek(12);
        const bool selfContained =
            sig.startsWith("OggS") ||
            (sig.startsWith("FORM") && (sig.mid(8) == "AIFF" || sig.mid(8) == "AIFC"));
        sniff.close();
        if (!selfContained)
            return fail(
                "此媒体容器需要程序自带的离线音轨解码器。请解压完整便携包，或将文件先转换成 WAV。");
        QAudioDecoder decoder;
        if (decoder.availability() != QMultimedia::Available)
            return fail("当前系统没有可用的媒体解码插件；此文件请先转换为 WAV。");
        QAudioFormat request;
        request.setCodec("audio/pcm");
        request.setChannelCount(1);
        request.setSampleRate(16000);
        request.setSampleSize(16);
        request.setSampleType(QAudioFormat::SignedInt);
        request.setByteOrder(QAudioFormat::LittleEndian);
        decoder.setAudioFormat(request);
        QEventLoop loop;
        QTimer poll, stall;
        poll.setInterval(100);
        stall.setInterval(45000);
        stall.setSingleShot(true);
        QString msg;
        bool done = false;
        QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
            if (cancel->load()) {
                msg = "已取消。";
                loop.quit();
            }
        });
        QObject::connect(&stall, &QTimer::timeout, &loop, [&] {
            msg = "此媒体格式解码超时；请先转换为 WAV。";
            loop.quit();
        });
        QObject::connect(&decoder, QOverload<QAudioDecoder::Error>::of(&QAudioDecoder::error), &loop,
                         [&](QAudioDecoder::Error) {
                             msg = "媒体解码失败：" + decoder.errorString();
                             loop.quit();
                         });
        QObject::connect(&decoder, &QAudioDecoder::bufferReady, &loop, [&] {
            auto b = decoder.read();
            const auto f = b.format();
            if (!b.isValid() || f.channelCount() != 1 || f.sampleRate() != 16000 ||
                f.sampleSize() != 16 || f.sampleType() != QAudioFormat::SignedInt ||
                f.byteOrder() != QAudioFormat::LittleEndian) {
                msg = "系统解码器不支持所需的 PCM 格式。";
                loop.quit();
                return;
            }
            if (!write(b.constData<char>(), b.byteCount())) {
                msg = "无法写入临时音频。";
                loop.quit();
            } else
                stall.start();
        });
        QObject::connect(&decoder, &QAudioDecoder::finished, &loop, [&] {
            done = true;
            loop.quit();
        });
        decoder.setSourceFilename(decodedName);
        poll.start();
        stall.start();
        decoder.start();
        if (!done && msg.isEmpty())
            loop.exec();
        const auto declared = decoder.duration();
        decoder.stop();
        if (done && msg.isEmpty() &&
            (declared <= 0 || qAbs(bytes / 32 - declared) > qMax<qint64>(300, declared / 40)))
            msg = "系统解码器无法确认完整时长，未将部分音频作为完整结果。请使用带离线媒体解码器的完整包"
                  "。";
        if (!msg.isEmpty() || !done)
            return fail(msg.isEmpty() ? "没有取得音频数据。" : msg);
    }
    if (cancel->load() || bytes < 2 || (bytes % 2) || !out.seek(0))
        return fail("未得到完整音频或任务已取消。");
    pcmHeader(out, quint32(bytes));
    if (!out.flush())
        return fail("临时音频写入失败。");
    return {scratch, {}};
}
