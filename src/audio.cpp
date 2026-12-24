#define MA_NO_DEVICE_IO
#define MA_NO_ENGINE
#define MA_NO_NODE_GRAPH
#define MA_NO_RESOURCE_MANAGER
#define MA_NO_GENERATION
#define MA_NO_ENCODING
#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"
#include "audio.h"
#include "mediafallback.h"
#include <QFile>
#include <QFileInfo>
#include <QDataStream>
#include <QDir>
#include <array>
#include <cstring>
namespace {
ma_result rd(ma_decoder *d, void *out, size_t n, size_t *read) {
    QFile *f = static_cast<QFile *>(d->pUserData);
    qint64 l = f->read(static_cast<char *>(out), qint64(n));
    if (read)
        *read = l > 0 ? size_t(l) : 0;
    return l < 0 ? MA_IO_ERROR : l == 0 ? MA_AT_END : MA_SUCCESS;
}
ma_result sk(ma_decoder *d, ma_int64 offset, ma_seek_origin origin) {
    QFile *f = static_cast<QFile *>(d->pUserData);
    qint64 start = origin == ma_seek_origin_start     ? 0
                   : origin == ma_seek_origin_current ? f->pos()
                                                      : f->size();
    return f->seek(start + offset) ? MA_SUCCESS : MA_BAD_SEEK;
}
void header(QFile &f, quint32 n) {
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
vox::Prepared vox::normalize(const QString &source, const QString &scratch,
                             const std::shared_ptr<std::atomic_bool> &cancel) {
    const QFileInfo inputInfo(source);
    const auto native = QDir::fromNativeSeparators(source);
    if (native.startsWith("//") || inputInfo.isSymLink() || !inputInfo.isFile())
        return {{}, "请选择本机普通音频文件，不能使用设备路径、网络共享或符号链接。"};
    QFile in(source);
    if (!in.open(QIODevice::ReadOnly))
        return {{}, in.errorString()};
    ma_decoder dec{};
    auto cfg = ma_decoder_config_init(ma_format_s16, 1, 16000);
    const ma_result init = ma_decoder_init(rd, sk, &in, &cfg, &dec);
    if (init != MA_SUCCESS) {
        in.close();
        return mediaNormalize(source, scratch, cancel);
    }
    struct End {
        ma_decoder *d;
        ~End() { ma_decoder_uninit(d); }
    } end{&dec};
    QFile out(scratch);
    if (!out.open(QIODevice::WriteOnly | QIODevice::NewOnly))
        return {{}, out.errorString()};
    auto abandon = [&](QString e) {
        out.close();
        out.remove();
        return Prepared{{}, e};
    };
    header(out, 0);
    quint64 total = 0;
    std::array<ma_int16, 8192> buf;
    while (!cancel->load()) {
        ma_uint64 got = 0;
        auto rc = ma_decoder_read_pcm_frames(&dec, buf.data(), buf.size(), &got);
        if (rc != MA_AT_END && rc != MA_SUCCESS)
            return abandon("音频解码失败。");
        if (got) {
            if (total + got * 2 > 0xffffffffu - 36u)
                return abandon("音频超过 RIFF 单文件上限，请分段转录。");
            auto bytes = qint64(got * 2);
            if (out.write(reinterpret_cast<const char *>(buf.data()), bytes) != bytes)
                return abandon("无法写入临时音频，请检查剩余空间。");
            total += quint64(bytes);
        }
        if (rc == MA_AT_END || !got)
            break;
    }
    if (cancel->load())
        return abandon("已取消。");
    if (!total)
        return abandon("音频没有可识别的采样。");
    if (!out.seek(0))
        return abandon("无法写入录音头。");
    header(out, quint32(total));
    if (!out.flush())
        return abandon("无法完成临时音频。");
    out.close();
    return {scratch, {}};
}
