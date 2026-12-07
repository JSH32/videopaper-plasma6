#include "videowallpaperitem.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMetaObject>
#include <QQuickWindow>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <limits>
#include <map>
#include <thread>
#include <unordered_map>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_drm.h>
#include <libavutil/imgutils.h>
#include <libavutil/pixdesc.h>
#include <libswscale/swscale.h>
}

struct DecoderConsumer {
    std::mutex mutex;
    LiteVideoItem *item = nullptr;
    bool playing = false;
    int maxFps = 0;
    std::chrono::steady_clock::time_point lastDelivery = std::chrono::steady_clock::time_point::min();
};

namespace {

std::string toLocalPath(const QUrl &url)
{
    if (url.isLocalFile()) {
        return url.toLocalFile().toStdString();
    }
    return url.toString().toStdString();
}

QRectF computeDestRect(const QRectF &bounds, const QSize &frameSize, int fillMode)
{
    if (frameSize.isEmpty() || bounds.isEmpty() || fillMode == LiteVideoItem::Stretch) {
        return bounds;
    }

    const qreal frameAspect = static_cast<qreal>(frameSize.width()) / static_cast<qreal>(frameSize.height());
    const qreal viewAspect = bounds.width() / bounds.height();

    if (fillMode == LiteVideoItem::PreserveAspectFit) {
        if (frameAspect > viewAspect) {
            const qreal h = bounds.width() / frameAspect;
            return QRectF(bounds.x(), bounds.y() + (bounds.height() - h) * 0.5, bounds.width(), h);
        }
        const qreal w = bounds.height() * frameAspect;
        return QRectF(bounds.x() + (bounds.width() - w) * 0.5, bounds.y(), w, bounds.height());
    }

    if (frameAspect > viewAspect) {
        const qreal w = bounds.height() * frameAspect;
        return QRectF(bounds.x() + (bounds.width() - w) * 0.5, bounds.y(), w, bounds.height());
    }
    const qreal h = bounds.width() / frameAspect;
    return QRectF(bounds.x(), bounds.y() + (bounds.height() - h) * 0.5, bounds.width(), h);
}

struct VaapiDeviceInfo {
    std::string path;
    std::string vendorLabel;
    bool isNvidia = false;
};

struct VaapiOpenResult {
    AVBufferRef *ctx = nullptr;
    std::string devicePath;
    std::string vendorLabel;
    bool skippedNvidiaOnly = false;
    bool openFailed = false;
    std::string failedDevice;
};

struct DecoderStatus {
    QString activeBackend;
    QString fallbackReason;
    bool fallbackIsWarning = false;
};

std::string vendorNameFromId(const QString &vendor)
{
    if (vendor == QLatin1String("0x8086")) return "Intel";
    if (vendor == QLatin1String("0x1002")) return "AMD";
    if (vendor == QLatin1String("0x10de")) return "NVIDIA";
    return {};
}

std::vector<VaapiDeviceInfo> discoverVaapiDevices()
{
    std::vector<VaapiDeviceInfo> devices;
    QDir drmDir(QStringLiteral("/sys/class/drm"));
    const QStringList entries = drmDir.entryList({QStringLiteral("renderD*")}, QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);

    for (const QString &name : entries) {
        QFile vendorFile(QStringLiteral("/sys/class/drm/%1/device/vendor").arg(name));
        QString vendor;
        if (vendorFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
            vendor = QString::fromLatin1(vendorFile.readAll()).trimmed().toLower();
        }
        const QString devPath = QStringLiteral("/dev/dri/%1").arg(name);
        if (QFileInfo::exists(devPath)) {
            devices.push_back({
                devPath.toStdString(),
                vendorNameFromId(vendor),
                vendor == QLatin1String("0x10de"),
            });
        }
    }
    return devices;
}

QString friendlyCodecName(AVCodecID id, const AVCodec *decoder)
{
    switch (id) {
    case AV_CODEC_ID_H264: return QStringLiteral("H.264");
    case AV_CODEC_ID_HEVC: return QStringLiteral("HEVC");
    case AV_CODEC_ID_VP9: return QStringLiteral("VP9");
    case AV_CODEC_ID_AV1: return QStringLiteral("AV1");
    case AV_CODEC_ID_VP8: return QStringLiteral("VP8");
    default:
        return decoder && decoder->name ? QString::fromLatin1(decoder->name).toUpper() : QStringLiteral("this codec");
    }
}

bool isPatentRestrictedCodec(AVCodecID id)
{
    return id == AV_CODEC_ID_H264 || id == AV_CODEC_ID_HEVC;
}

bool codecSupportsVaapi(const AVCodec *decoder)
{
    for (int i = 0; ; ++i) {
        const AVCodecHWConfig *cfg = avcodec_get_hw_config(decoder, i);
        if (!cfg) {
            break;
        }
        if ((cfg->methods & AV_CODEC_HW_CONFIG_METHOD_HW_DEVICE_CTX)
            && cfg->device_type == AV_HWDEVICE_TYPE_VAAPI) {
            return true;
        }
    }
    return false;
}

AVPixelFormat selectVaapiFormat(AVCodecContext *, const AVPixelFormat *pixFmts)
{
    for (const AVPixelFormat *p = pixFmts; *p != AV_PIX_FMT_NONE; ++p) {
        if (*p == AV_PIX_FMT_VAAPI) {
            return AV_PIX_FMT_VAAPI;
        }
    }
    for (const AVPixelFormat *p = pixFmts; *p != AV_PIX_FMT_NONE; ++p) {
        const AVPixFmtDescriptor *desc = av_pix_fmt_desc_get(*p);
        if (desc && !(desc->flags & AV_PIX_FMT_FLAG_HWACCEL)) {
            return *p;
        }
    }
    return pixFmts[0];
}

VaapiOpenResult openVaapiDevice(int decodeMode)
{
    VaapiOpenResult res;
    if (decodeMode == LiteVideoItem::DecodeCpu) {
        return res;
    }

    const auto devices = discoverVaapiDevices();
    bool sawNvidia = false;
    bool sawNonNvidia = false;

    for (const auto &dev : devices) {
        if (dev.isNvidia) {
            sawNvidia = true;
            continue;
        }
        sawNonNvidia = true;
        AVBufferRef *ctx = nullptr;
        if (av_hwdevice_ctx_create(&ctx, AV_HWDEVICE_TYPE_VAAPI, dev.path.c_str(), nullptr, 0) == 0 && ctx) {
            res.ctx = ctx;
            res.devicePath = dev.path;
            res.vendorLabel = dev.vendorLabel;
            return res;
        }
        if (res.failedDevice.empty()) {
            res.failedDevice = dev.path;
        }
    }

    if (decodeMode == LiteVideoItem::DecodeVaapi) {
        AVBufferRef *ctx = nullptr;
        if (av_hwdevice_ctx_create(&ctx, AV_HWDEVICE_TYPE_VAAPI, nullptr, nullptr, 0) == 0 && ctx) {
            res.ctx = ctx;
            if (sawNvidia && !sawNonNvidia) {
                res.vendorLabel = "NVIDIA";
            }
            return res;
        }
        res.openFailed = true;
        return res;
    }

    if (!sawNonNvidia && sawNvidia) {
        res.skippedNvidiaOnly = true;
    } else if (sawNonNvidia) {
        res.openFailed = true;
    }
    return res;
}

constexpr uint32_t drmFourcc(char a, char b, char c, char d)
{
    return static_cast<uint32_t>(a)
        | (static_cast<uint32_t>(b) << 8)
        | (static_cast<uint32_t>(c) << 16)
        | (static_cast<uint32_t>(d) << 24);
}

constexpr uint32_t kDrmFormatR8 = drmFourcc('R', '8', ' ', ' ');
constexpr uint32_t kDrmFormatGR88 = drmFourcc('G', 'R', '8', '8');
constexpr uint32_t kDrmFormatNV12 = drmFourcc('N', 'V', '1', '2');

std::shared_ptr<DmaBufFrame> mapVaapiToDmaBuf(const AVFrame *vaFrame)
{
    AVFrame *rawDrm = av_frame_alloc();
    if (!rawDrm) {
        return nullptr;
    }
    std::shared_ptr<AVFrame> drmOwner(rawDrm, [](AVFrame *f) { av_frame_free(&f); });
    rawDrm->format = AV_PIX_FMT_DRM_PRIME;
    if (av_hwframe_map(rawDrm, vaFrame, AV_HWFRAME_MAP_READ | AV_HWFRAME_MAP_DIRECT) < 0) {
        return nullptr;
    }

    const auto *desc = reinterpret_cast<const AVDRMFrameDescriptor *>(rawDrm->data[0]);
    if (!desc || desc->nb_objects <= 0 || desc->nb_layers <= 0) {
        return nullptr;
    }

    const int w = vaFrame->width;
    const int h = vaFrame->height;
    const int cW = (w + 1) / 2;
    const int cH = (h + 1) / 2;

    auto out = std::make_shared<DmaBufFrame>();
    out->owner = std::move(drmOwner);

    auto fillPlane = [&](DmaBufPlane &dst, const AVDRMPlaneDescriptor &src,
                         uint32_t fmt, int pw, int ph) -> bool {
        if (src.object_index < 0 || src.object_index >= desc->nb_objects) {
            return false;
        }
        const auto &obj = desc->objects[src.object_index];
        if (obj.fd < 0) {
            return false;
        }
        dst.fd = obj.fd;
        dst.offset = static_cast<uint32_t>(src.offset);
        dst.pitch = static_cast<uint32_t>(src.pitch);
        dst.fourcc = fmt;
        dst.modifier = obj.format_modifier;
        dst.width = pw;
        dst.height = ph;
        return true;
    };

    if (desc->nb_layers >= 2
        && desc->layers[0].format == kDrmFormatR8 && desc->layers[0].nb_planes >= 1
        && desc->layers[1].format == kDrmFormatGR88 && desc->layers[1].nb_planes >= 1) {
        if (!fillPlane(out->planeY, desc->layers[0].planes[0], kDrmFormatR8, w, h)
            || !fillPlane(out->planeUV, desc->layers[1].planes[0], kDrmFormatGR88, cW, cH)) {
            return nullptr;
        }
        return out;
    }

    if (desc->nb_layers >= 1
        && desc->layers[0].format == kDrmFormatNV12 && desc->layers[0].nb_planes >= 2) {
        if (!fillPlane(out->planeY, desc->layers[0].planes[0], kDrmFormatR8, w, h)
            || !fillPlane(out->planeUV, desc->layers[0].planes[1], kDrmFormatGR88, cW, cH)) {
            return nullptr;
        }
        return out;
    }

    return nullptr;
}

YuvFrame::ColorSpace resolveColorSpace(const AVFrame *frame)
{
    switch (frame->colorspace) {
    case AVCOL_SPC_BT709:
        return YuvFrame::ColorSpace::BT709;
    case AVCOL_SPC_BT470BG:
    case AVCOL_SPC_SMPTE170M:
        return YuvFrame::ColorSpace::BT601;
    case AVCOL_SPC_BT2020_NCL:
    case AVCOL_SPC_BT2020_CL:
        return YuvFrame::ColorSpace::BT2020;
    default:
        return (frame->width >= 1280 || frame->height >= 720)
            ? YuvFrame::ColorSpace::BT709
            : YuvFrame::ColorSpace::BT601;
    }
}

QImage packPlaneR8(const uint8_t *src, int linesize, int width, int height)
{
    const int texW = (width + 3) / 4;
    QImage img(texW, height, QImage::Format_RGBA8888_Premultiplied);
    const int pad = texW * 4 - width;
    for (int y = 0; y < height; ++y) {
        uint8_t *dst = img.scanLine(y);
        const uint8_t *row = src + static_cast<size_t>(y) * linesize;
        std::memcpy(dst, row, static_cast<size_t>(width));
        if (pad > 0) {
            std::memset(dst + width, row[width - 1], static_cast<size_t>(pad));
        }
    }
    return img;
}

QImage packPlaneNV12UV(const uint8_t *src, int linesize, int chromaWidth, int chromaHeight)
{
    const int texW = (chromaWidth + 1) / 2;
    QImage img(texW, chromaHeight, QImage::Format_RGBA8888_Premultiplied);
    const int rowBytes = chromaWidth * 2;
    const bool oddChroma = (chromaWidth & 1) != 0;
    for (int y = 0; y < chromaHeight; ++y) {
        uint8_t *dst = img.scanLine(y);
        const uint8_t *row = src + static_cast<size_t>(y) * linesize;
        std::memcpy(dst, row, static_cast<size_t>(rowBytes));
        if (oddChroma) {
            dst[rowBytes] = row[rowBytes - 2];
            dst[rowBytes + 1] = row[rowBytes - 1];
        }
    }
    return img;
}

std::shared_ptr<YuvFrame> packAvFrame(const AVFrame *src, const AVFrame *metaFrame,
                                      SwsContext *&swsCtx, AVFrame *&convFrame,
                                      int &cachedW, int &cachedH, int &cachedFmt)
{
    const int w = src->width;
    const int h = src->height;
    if (w <= 0 || h <= 0) {
        return nullptr;
    }

    const AVFrame *planar = src;
    AVPixelFormat fmt = static_cast<AVPixelFormat>(src->format);
    bool fullRange = (metaFrame->color_range == AVCOL_RANGE_JPEG)
        || (fmt == AV_PIX_FMT_YUVJ420P);

    if (fmt != AV_PIX_FMT_NV12 && fmt != AV_PIX_FMT_YUV420P && fmt != AV_PIX_FMT_YUVJ420P) {
        if (!swsCtx || w != cachedW || h != cachedH || src->format != cachedFmt) {
            if (swsCtx) {
                sws_freeContext(swsCtx);
            }
            swsCtx = sws_getContext(w, h, fmt, w, h, AV_PIX_FMT_NV12,
                                    SWS_BILINEAR, nullptr, nullptr, nullptr);
            if (!convFrame) {
                convFrame = av_frame_alloc();
            } else {
                av_frame_unref(convFrame);
            }
            if (convFrame) {
                convFrame->format = AV_PIX_FMT_NV12;
                convFrame->width = w;
                convFrame->height = h;
                if (av_frame_get_buffer(convFrame, 32) < 0) {
                    av_frame_free(&convFrame);
                }
            }
            cachedW = w;
            cachedH = h;
            cachedFmt = src->format;
        }
        if (!swsCtx || !convFrame) {
            return nullptr;
        }
        sws_scale(swsCtx, src->data, src->linesize, 0, h, convFrame->data, convFrame->linesize);
        planar = convFrame;
        fmt = AV_PIX_FMT_NV12;
    }

    auto out = std::make_shared<YuvFrame>();
    out->width = w;
    out->height = h;
    out->chromaWidth = (w + 1) / 2;
    out->chromaHeight = (h + 1) / 2;
    out->colorSpace = resolveColorSpace(metaFrame);
    out->fullRange = fullRange;
    out->planeY = packPlaneR8(planar->data[0], planar->linesize[0], w, h);

    if (fmt == AV_PIX_FMT_NV12) {
        out->format = YuvFrame::Format::NV12;
        out->planeU = packPlaneNV12UV(planar->data[1], planar->linesize[1], out->chromaWidth, out->chromaHeight);
    } else {
        out->format = YuvFrame::Format::YUV420P;
        out->planeU = packPlaneR8(planar->data[1], planar->linesize[1], out->chromaWidth, out->chromaHeight);
        out->planeV = packPlaneR8(planar->data[2], planar->linesize[2], out->chromaWidth, out->chromaHeight);
    }

    return out;
}

} // namespace

class SharedDecoder : public std::enable_shared_from_this<SharedDecoder>
{
public:
    enum class DmaBufState : int {
        Probe = 0,
        Active = 1,
        Disabled = 2,
    };

    SharedDecoder(std::string path, int decodeMode, int64_t resumePtsUs)
        : m_path(std::move(path))
        , m_decodeMode(decodeMode)
        , m_lastPtsUs(resumePtsUs)
    {
    }

    ~SharedDecoder()
    {
        stopAndJoin();
    }

    void start()
    {
        m_stop.store(false, std::memory_order_release);
        m_worker = std::thread(&SharedDecoder::decodeLoop, this);
    }

    void stopAndJoin()
    {
        m_stop.store(true, std::memory_order_release);
        {
            std::lock_guard<std::mutex> lock(m_ctrlMutex);
        }
        m_ctrlCv.notify_all();
        if (m_worker.joinable()) {
            m_worker.join();
        }
    }

    void addConsumer(const std::shared_ptr<DecoderConsumer> &consumer)
    {
        DecoderStatus currentStatus;
        {
            std::lock_guard<std::mutex> lock(m_consumersMutex);
            m_consumers.push_back(consumer);
        }
        {
            std::lock_guard<std::mutex> sLock(m_statusMutex);
            currentStatus = m_status;
        }
        if (!currentStatus.activeBackend.isEmpty()) {
            std::lock_guard<std::mutex> cLock(consumer->mutex);
            if (consumer->item) {
                consumer->item->deliverStatus(currentStatus.activeBackend,
                                              currentStatus.fallbackReason,
                                              currentStatus.fallbackIsWarning);
            }
        }
        refreshPlaybackState();
    }

    bool removeConsumer(const std::shared_ptr<DecoderConsumer> &consumer)
    {
        bool empty = false;
        {
            std::lock_guard<std::mutex> lock(m_consumersMutex);
            m_consumers.erase(
                std::remove(m_consumers.begin(), m_consumers.end(), consumer),
                m_consumers.end());
            empty = m_consumers.empty();
        }
        refreshPlaybackState();
        return empty;
    }

    void refreshPlaybackState()
    {
        bool anyPlaying = false;
        {
            std::lock_guard<std::mutex> lock(m_consumersMutex);
            for (const auto &c : m_consumers) {
                std::lock_guard<std::mutex> cLock(c->mutex);
                if (c->item && c->playing) {
                    anyPlaying = true;
                    break;
                }
            }
        }
        m_paused.store(!anyPlaying, std::memory_order_release);
        {
            std::lock_guard<std::mutex> lock(m_ctrlMutex);
        }
        m_ctrlCv.notify_all();
    }

    int64_t lastPtsUs() const
    {
        return m_lastPtsUs.load(std::memory_order_relaxed);
    }

    void reportDmaBufResult(bool succeeded)
    {
        if (succeeded) {
            int expected = static_cast<int>(DmaBufState::Probe);
            if (m_dmabufState.compare_exchange_strong(expected, static_cast<int>(DmaBufState::Active),
                                                      std::memory_order_acq_rel)) {
                QString vendor;
                {
                    std::lock_guard<std::mutex> lock(m_statusMutex);
                    vendor = m_vaapiVendor;
                }
                const QString backend = vendor.isEmpty()
                    ? QStringLiteral("VA-API (DMA-BUF)")
                    : QStringLiteral("VA-API (%1, DMA-BUF)").arg(vendor);
                publishStatus(backend, QStringLiteral("Zero-copy DMA-BUF active."));
            }
        } else {
            const int prev = m_dmabufState.exchange(static_cast<int>(DmaBufState::Disabled),
                                                    std::memory_order_acq_rel);
            if (prev != static_cast<int>(DmaBufState::Disabled)) {
                QString vendor;
                {
                    std::lock_guard<std::mutex> lock(m_statusMutex);
                    vendor = m_vaapiVendor;
                }
                const QString backend = vendor.isEmpty()
                    ? QStringLiteral("VA-API")
                    : QStringLiteral("VA-API (%1)").arg(vendor);
                publishStatus(backend);
            }
        }
    }

private:
    bool anyConsumerNeedsFrame(std::chrono::steady_clock::time_point now)
    {
        std::lock_guard<std::mutex> lock(m_consumersMutex);
        for (const auto &c : m_consumers) {
            std::lock_guard<std::mutex> cLock(c->mutex);
            if (!c->item || !c->playing) {
                continue;
            }
            if (c->maxFps <= 0 || c->lastDelivery == std::chrono::steady_clock::time_point::min()) {
                return true;
            }
            const auto minInterval = std::chrono::microseconds(static_cast<int64_t>(1000000.0 / c->maxFps));
            if (now - c->lastDelivery >= minInterval) {
                return true;
            }
        }
        return false;
    }

    void publishStatus(const QString &backend, const QString &reason = {}, bool isWarning = false)
    {
        {
            std::lock_guard<std::mutex> sLock(m_statusMutex);
            if (m_status.activeBackend == backend
                && m_status.fallbackReason == reason
                && m_status.fallbackIsWarning == isWarning) {
                return;
            }
            m_status = {backend, reason, isWarning};
        }
        std::lock_guard<std::mutex> lock(m_consumersMutex);
        for (const auto &c : m_consumers) {
            std::lock_guard<std::mutex> cLock(c->mutex);
            if (c->item) {
                c->item->deliverStatus(backend, reason, isWarning);
            }
        }
    }

    void broadcastFrame(const std::shared_ptr<const YuvFrame> &frame,
                        std::chrono::steady_clock::time_point now)
    {
        std::lock_guard<std::mutex> lock(m_consumersMutex);
        for (const auto &c : m_consumers) {
            std::lock_guard<std::mutex> cLock(c->mutex);
            if (!c->item || !c->playing) {
                continue;
            }
            if (c->maxFps > 0 && c->lastDelivery != std::chrono::steady_clock::time_point::min()) {
                const auto minInterval = std::chrono::microseconds(static_cast<int64_t>(1000000.0 / c->maxFps));
                if (now - c->lastDelivery < minInterval) {
                    continue;
                }
            }
            c->lastDelivery = now;
            c->item->deliverFrame(frame, weak_from_this());
        }
    }

    void decodeLoop()
    {
        AVFormatContext *fmtCtx = nullptr;
        AVCodecContext *codecCtx = nullptr;
        AVBufferRef *hwDeviceCtx = nullptr;
        AVFrame *frame = nullptr;
        AVFrame *swFrame = nullptr;
        AVFrame *convFrame = nullptr;
        AVPacket *pkt = nullptr;
        SwsContext *swsCtx = nullptr;

        auto closeCodec = [&]() {
            if (codecCtx) {
                avcodec_free_context(&codecCtx);
            }
            if (hwDeviceCtx) {
                av_buffer_unref(&hwDeviceCtx);
            }
        };

        auto cleanup = [&]() {
            if (convFrame) av_frame_free(&convFrame);
            if (swsCtx) sws_freeContext(swsCtx);
            if (pkt) av_packet_free(&pkt);
            if (swFrame) av_frame_free(&swFrame);
            if (frame) av_frame_free(&frame);
            closeCodec();
            if (fmtCtx) avformat_close_input(&fmtCtx);
        };

        if (avformat_open_input(&fmtCtx, m_path.c_str(), nullptr, nullptr) < 0) {
            cleanup();
            return;
        }
        if (avformat_find_stream_info(fmtCtx, nullptr) < 0) {
            cleanup();
            return;
        }

        const AVCodec *decoder = nullptr;
        const int videoStream = av_find_best_stream(fmtCtx, AVMEDIA_TYPE_VIDEO, -1, -1, &decoder, 0);
        if (videoStream < 0 || !decoder) {
            cleanup();
            return;
        }

        AVStream *stream = fmtCtx->streams[videoStream];
        const QString codecLabel = friendlyCodecName(stream->codecpar->codec_id, decoder);
        VaapiOpenResult vaapiInfo;

        auto openCodec = [&](bool allowVaapi) -> bool {
            closeCodec();
            codecCtx = avcodec_alloc_context3(decoder);
            if (!codecCtx || avcodec_parameters_to_context(codecCtx, stream->codecpar) < 0) {
                closeCodec();
                return false;
            }

            if (allowVaapi && m_decodeMode != LiteVideoItem::DecodeCpu && codecSupportsVaapi(decoder)) {
                vaapiInfo = openVaapiDevice(m_decodeMode);
                hwDeviceCtx = vaapiInfo.ctx;
                if (hwDeviceCtx) {
                    codecCtx->hw_device_ctx = av_buffer_ref(hwDeviceCtx);
                    codecCtx->get_format = selectVaapiFormat;
                    codecCtx->thread_count = 1;
                }
            }

            if (!hwDeviceCtx) {
                codecCtx->thread_count = 2;
                codecCtx->thread_type = FF_THREAD_FRAME | FF_THREAD_SLICE;
            }

            if (avcodec_open2(codecCtx, decoder, nullptr) < 0) {
                closeCodec();
                return false;
            }
            return true;
        };

        auto publishCpuStatus = [&](bool codecFallback) {
            if (m_decodeMode == LiteVideoItem::DecodeCpu) {
                publishStatus(QStringLiteral("CPU"));
                return;
            }
            if (codecFallback) {
                QString reason;
                if (isPatentRestrictedCodec(stream->codecpar->codec_id)) {
                    reason = QStringLiteral("VA-API driver does not support %1 decoding. Install full VA-API codec drivers (e.g. intel-media-driver or mesa-va-drivers-freeworld) to enable hardware decoding.")
                        .arg(codecLabel);
                } else {
                    reason = QStringLiteral("VA-API does not support %1 decoding on this GPU. Using CPU instead.")
                        .arg(codecLabel);
                }
                publishStatus(QStringLiteral("CPU (VA-API fallback)"), reason, true);
                return;
            }
            if (!codecSupportsVaapi(decoder)) {
                publishStatus(QStringLiteral("CPU"),
                              QStringLiteral("FFmpeg has no VA-API decoder for %1. Using CPU instead.").arg(codecLabel),
                              false);
                return;
            }
            if (vaapiInfo.skippedNvidiaOnly) {
                publishStatus(QStringLiteral("CPU"),
                              QStringLiteral("NVIDIA GPU detected. Using CPU decode to keep GPU idle and avoid CUDA VRAM."),
                              false);
                return;
            }
            if (vaapiInfo.openFailed) {
                const QString reason = vaapiInfo.failedDevice.empty()
                    ? QStringLiteral("No working VA-API driver found. Install libva drivers for your GPU.")
                    : QStringLiteral("Could not open VA-API on %1. Check that VA-API drivers (intel-media-driver or mesa-va-drivers) are installed.")
                        .arg(QString::fromStdString(vaapiInfo.failedDevice));
                publishStatus(QStringLiteral("CPU (VA-API unavailable)"), reason, true);
                return;
            }
            publishStatus(QStringLiteral("CPU"));
        };

        bool usingVaapi = true;
        if (!openCodec(true)) {
            usingVaapi = false;
            if (!openCodec(false)) {
                cleanup();
                return;
            }
        }
        usingVaapi = (hwDeviceCtx != nullptr);
        if (!usingVaapi) {
            publishCpuStatus(false);
        }

        frame = av_frame_alloc();
        swFrame = av_frame_alloc();
        pkt = av_packet_alloc();
        if (!frame || !swFrame || !pkt) {
            cleanup();
            return;
        }

        const int64_t initialResumePts = m_lastPtsUs.load(std::memory_order_relaxed);
        auto seekToPts = [&](int64_t ptsUs) {
            if (ptsUs > 0) {
                const int64_t seekTarget = av_rescale_q(ptsUs, AVRational{1, 1000000}, stream->time_base);
                av_seek_frame(fmtCtx, videoStream, seekTarget, AVSEEK_FLAG_BACKWARD);
            } else {
                avformat_seek_file(fmtCtx, videoStream, std::numeric_limits<int64_t>::min(), 0,
                                   std::numeric_limits<int64_t>::max(), 0);
            }
            avcodec_flush_buffers(codecCtx);
        };

        if (initialResumePts > 0) {
            seekToPts(initialResumePts);
        }

        double nativeFps = av_q2d(av_guess_frame_rate(fmtCtx, stream, nullptr));
        if (!std::isfinite(nativeFps) || nativeFps <= 1.0 || nativeFps > 240.0) {
            nativeFps = 30.0;
        }

        int cachedW = 0;
        int cachedH = 0;
        int cachedFmt = -1;
        bool receivedAnyFrame = false;

        auto fallbackToCpu = [&]() -> bool {
            if (!usingVaapi) {
                return false;
            }
            usingVaapi = false;
            if (!openCodec(false)) {
                return false;
            }
            publishCpuStatus(true);
            seekToPts(m_lastPtsUs.load(std::memory_order_relaxed));
            return true;
        };

        auto nextFrameTime = std::chrono::steady_clock::now();

        while (!m_stop.load(std::memory_order_acquire)) {
            if (m_paused.load(std::memory_order_acquire)) {
                std::unique_lock<std::mutex> lock(m_ctrlMutex);
                m_ctrlCv.wait(lock, [&]() {
                    return m_stop.load(std::memory_order_acquire) || !m_paused.load(std::memory_order_acquire);
                });
                nextFrameTime = std::chrono::steady_clock::now();
                continue;
            }

            const int ret = av_read_frame(fmtCtx, pkt);
            if (ret == AVERROR_EOF) {
                if (usingVaapi && !receivedAnyFrame && fallbackToCpu()) {
                    continue;
                }
                seekToPts(0);
                m_lastPtsUs.store(0, std::memory_order_relaxed);
                continue;
            }
            if (ret < 0) {
                break;
            }

            if (pkt->stream_index != videoStream) {
                av_packet_unref(pkt);
                continue;
            }

            const int sendRet = avcodec_send_packet(codecCtx, pkt);
            av_packet_unref(pkt);
            if (sendRet < 0) {
                if (usingVaapi && !receivedAnyFrame && fallbackToCpu()) {
                    continue;
                }
                continue;
            }

            while (!m_stop.load(std::memory_order_acquire)) {
                const int recvRet = avcodec_receive_frame(codecCtx, frame);
                if (recvRet == AVERROR(EAGAIN) || recvRet == AVERROR_EOF) {
                    break;
                }
                if (recvRet < 0) {
                    if (usingVaapi && !receivedAnyFrame && fallbackToCpu()) {
                        break;
                    }
                    break;
                }

                if (frame->best_effort_timestamp != AV_NOPTS_VALUE) {
                    const int64_t ptsUs = av_rescale_q(frame->best_effort_timestamp, stream->time_base, AVRational{1, 1000000});
                    m_lastPtsUs.store(ptsUs, std::memory_order_relaxed);
                }

                const auto nowBeforePack = std::chrono::steady_clock::now();
                if (anyConsumerNeedsFrame(nowBeforePack)) {
                    std::shared_ptr<YuvFrame> packed;
                    bool transferFailed = false;

                    if (frame->format == AV_PIX_FMT_VAAPI) {
                        const auto dmaState = static_cast<DmaBufState>(m_dmabufState.load(std::memory_order_acquire));
                        std::shared_ptr<DmaBufFrame> dma;
                        if (dmaState != DmaBufState::Disabled) {
                            dma = mapVaapiToDmaBuf(frame);
                            if (!dma && dmaState == DmaBufState::Probe) {
                                m_dmabufState.store(static_cast<int>(DmaBufState::Disabled), std::memory_order_release);
                            }
                        }

                        if (dma && dmaState == DmaBufState::Active) {
                            packed = std::make_shared<YuvFrame>();
                            packed->format = YuvFrame::Format::DmaBufNV12;
                            packed->colorSpace = resolveColorSpace(frame);
                            packed->fullRange = (frame->color_range == AVCOL_RANGE_JPEG);
                            packed->width = frame->width;
                            packed->height = frame->height;
                            packed->chromaWidth = (frame->width + 1) / 2;
                            packed->chromaHeight = (frame->height + 1) / 2;
                            packed->dmabuf = std::move(dma);
                        } else {
                            av_frame_unref(swFrame);
                            if (av_hwframe_transfer_data(swFrame, frame, 0) < 0) {
                                transferFailed = true;
                            } else {
                                packed = packAvFrame(swFrame, frame, swsCtx, convFrame, cachedW, cachedH, cachedFmt);
                                av_frame_unref(swFrame);
                                if (packed && dma) {
                                    packed->dmabuf = std::move(dma);
                                }
                            }
                        }
                    } else {
                        packed = packAvFrame(frame, frame, swsCtx, convFrame, cachedW, cachedH, cachedFmt);
                    }

                    if (transferFailed) {
                        av_frame_unref(frame);
                        if (usingVaapi && !receivedAnyFrame && fallbackToCpu()) {
                            break;
                        }
                        continue;
                    }

                    if (packed && packed->isValid()) {
                        if (!receivedAnyFrame && usingVaapi) {
                            if (frame->format == AV_PIX_FMT_VAAPI) {
                                const QString vendor = QString::fromStdString(vaapiInfo.vendorLabel);
                                {
                                    std::lock_guard<std::mutex> lock(m_statusMutex);
                                    m_vaapiVendor = vendor;
                                }
                                const QString backend = vendor.isEmpty()
                                    ? QStringLiteral("VA-API")
                                    : QStringLiteral("VA-API (%1)").arg(vendor);
                                publishStatus(backend);
                            } else {
                                usingVaapi = false;
                                publishCpuStatus(true);
                            }
                        }
                        receivedAnyFrame = true;
                        broadcastFrame(packed, nowBeforePack);
                    }
                } else {
                    receivedAnyFrame = true;
                }

                av_frame_unref(frame);

                const auto frameDuration = std::chrono::microseconds(static_cast<int64_t>(1000000.0 / nativeFps));
                nextFrameTime += frameDuration;
                const auto now = std::chrono::steady_clock::now();
                if (nextFrameTime > now) {
                    std::unique_lock<std::mutex> lock(m_ctrlMutex);
                    m_ctrlCv.wait_until(lock, nextFrameTime, [&]() {
                        return m_stop.load(std::memory_order_acquire) || m_paused.load(std::memory_order_acquire);
                    });
                } else if (now - nextFrameTime > std::chrono::milliseconds(200)) {
                    nextFrameTime = now;
                }
            }
        }

        cleanup();
    }

    std::string m_path;
    int m_decodeMode;

    std::thread m_worker;
    std::atomic<bool> m_stop{false};
    std::atomic<bool> m_paused{false};
    std::atomic<int64_t> m_lastPtsUs{0};

    std::mutex m_ctrlMutex;
    std::condition_variable m_ctrlCv;

    std::mutex m_consumersMutex;
    std::vector<std::shared_ptr<DecoderConsumer>> m_consumers;

    std::mutex m_statusMutex;
    DecoderStatus m_status;
    QString m_vaapiVendor;
    std::atomic<int> m_dmabufState{static_cast<int>(DmaBufState::Probe)};
};

namespace {

struct DecoderKey {
    std::string path;
    int decodeMode = 0;

    bool operator<(const DecoderKey &o) const
    {
        if (decodeMode != o.decodeMode) {
            return decodeMode < o.decodeMode;
        }
        return path < o.path;
    }
};

class DecoderRegistry
{
public:
    static DecoderRegistry &instance()
    {
        static DecoderRegistry reg;
        return reg;
    }

    std::shared_ptr<SharedDecoder> attach(const std::string &path, int decodeMode,
                                          const std::shared_ptr<DecoderConsumer> &consumer)
    {
        const DecoderKey key{path, decodeMode};
        std::shared_ptr<SharedDecoder> decoder;
        bool needStart = false;

        {
            std::lock_guard<std::mutex> lock(m_mutex);
            auto it = m_decoders.find(key);
            if (it == m_decoders.end()) {
                int64_t resumePts = 0;
                auto ptsIt = m_lastPts.find(path);
                if (ptsIt != m_lastPts.end()) {
                    resumePts = ptsIt->second;
                }
                decoder = std::make_shared<SharedDecoder>(path, decodeMode, resumePts);
                m_decoders.emplace(key, decoder);
                needStart = true;
            } else {
                decoder = it->second;
            }
            decoder->addConsumer(consumer);
        }

        if (needStart) {
            decoder->start();
        }
        return decoder;
    }

    void detach(const std::string &path, int decodeMode,
                const std::shared_ptr<SharedDecoder> &decoder,
                const std::shared_ptr<DecoderConsumer> &consumer)
    {
        if (!decoder || !consumer) {
            return;
        }

        std::shared_ptr<SharedDecoder> toStop;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (decoder->removeConsumer(consumer)) {
                const DecoderKey key{path, decodeMode};
                auto it = m_decoders.find(key);
                if (it != m_decoders.end() && it->second == decoder) {
                    m_decoders.erase(it);
                }
                toStop = decoder;
            }
        }

        if (toStop) {
            toStop->stopAndJoin();
            std::lock_guard<std::mutex> lock(m_mutex);
            m_lastPts[path] = toStop->lastPtsUs();
        }
    }

    void resetPts(const std::string &path)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_lastPts.erase(path);
    }

private:
    std::mutex m_mutex;
    std::map<DecoderKey, std::shared_ptr<SharedDecoder>> m_decoders;
    std::unordered_map<std::string, int64_t> m_lastPts;
};

} // namespace

LiteVideoItem::LiteVideoItem(QQuickItem *parent)
    : QQuickItem(parent)
{
    setFlag(ItemHasContents, true);
    setClip(true);

    if (auto *app = QCoreApplication::instance()) {
        connect(app, &QCoreApplication::aboutToQuit, this, [this]() {
            detachDecoder(true);
        });
    }
}

LiteVideoItem::~LiteVideoItem()
{
    detachDecoder(true);
}

void LiteVideoItem::setSource(const QUrl &url)
{
    if (m_source == url) {
        return;
    }
    const std::string oldPath = toLocalPath(m_source);
    m_source = url;
    if (!oldPath.empty()) {
        DecoderRegistry::instance().resetPts(oldPath);
    }
    Q_EMIT sourceChanged();

    detachDecoder(true);
    reconcilePlayback();
}

void LiteVideoItem::setPlaying(bool playing)
{
    if (m_playing == playing) {
        return;
    }
    m_playing = playing;
    Q_EMIT playingChanged();
    reconcilePlayback();
}

void LiteVideoItem::setUnloadWhenPaused(bool unload)
{
    if (m_unloadWhenPaused == unload) {
        return;
    }
    m_unloadWhenPaused = unload;
    Q_EMIT unloadWhenPausedChanged();
    reconcilePlayback();
}

void LiteVideoItem::setFillMode(int mode)
{
    if (m_fillMode == mode) {
        return;
    }
    m_fillMode = mode;
    Q_EMIT fillModeChanged();
    update();
}

void LiteVideoItem::setMaxFps(int fps)
{
    const int clamped = std::max(0, fps);
    if (m_maxFps == clamped) {
        return;
    }
    m_maxFps = clamped;
    if (m_consumer) {
        std::lock_guard<std::mutex> lock(m_consumer->mutex);
        m_consumer->maxFps = clamped;
    }
    Q_EMIT maxFpsChanged();
}

void LiteVideoItem::setDecodeMode(int mode)
{
    const int clamped = std::clamp(mode, static_cast<int>(DecodeAuto), static_cast<int>(DecodeVaapi));
    if (m_decodeMode == clamped) {
        return;
    }
    m_decodeMode = clamped;
    Q_EMIT decodeModeChanged();

    detachDecoder(true);
    reconcilePlayback();
}

void LiteVideoItem::geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry)
{
    QQuickItem::geometryChange(newGeometry, oldGeometry);
    update();
}

void LiteVideoItem::releaseResources()
{
    detachDecoder(true);
}

void LiteVideoItem::deliverFrame(std::shared_ptr<const YuvFrame> frame,
                                 std::weak_ptr<SharedDecoder> decoder)
{
    {
        std::lock_guard<std::mutex> lock(m_frameMutex);
        m_pendingFrame = std::move(frame);
        m_pendingDecoder = std::move(decoder);
        m_frameDirty = true;
        m_clearTexture = false;
    }
    QMetaObject::invokeMethod(this, &QQuickItem::update, Qt::QueuedConnection);
}

void LiteVideoItem::deliverStatus(QString backend, QString reason, bool isWarning)
{
    QMetaObject::invokeMethod(this, [this, backend = std::move(backend), reason = std::move(reason), isWarning]() {
        if (m_activeBackend == backend && m_fallbackReason == reason && m_fallbackIsWarning == isWarning) {
            return;
        }
        m_activeBackend = backend;
        m_fallbackReason = reason;
        m_fallbackIsWarning = isWarning;
        Q_EMIT decoderStatusChanged();
    }, Qt::QueuedConnection);
}

void LiteVideoItem::reconcilePlayback()
{
    const std::string path = toLocalPath(m_source);
    if (path.empty() || !QFileInfo::exists(QString::fromStdString(path))) {
        detachDecoder(true);
        return;
    }

    if (!m_playing) {
        if (m_unloadWhenPaused) {
            detachDecoder(true);
        } else if (m_consumer && m_decoder) {
            {
                std::lock_guard<std::mutex> lock(m_consumer->mutex);
                m_consumer->playing = false;
            }
            m_decoder->refreshPlaybackState();
        }
        return;
    }

    if (m_decoder && m_consumer && m_attachedPath == path && m_attachedDecodeMode == m_decodeMode) {
        {
            std::lock_guard<std::mutex> lock(m_consumer->mutex);
            m_consumer->playing = true;
        }
        m_decoder->refreshPlaybackState();
        return;
    }

    detachDecoder(false);

    auto consumer = std::make_shared<DecoderConsumer>();
    consumer->item = this;
    consumer->playing = true;
    consumer->maxFps = m_maxFps;

    m_consumer = consumer;
    m_attachedPath = path;
    m_attachedDecodeMode = m_decodeMode;
    m_decoder = DecoderRegistry::instance().attach(path, m_decodeMode, consumer);
}

void LiteVideoItem::detachDecoder(bool clearFrame)
{
    if (m_consumer) {
        std::lock_guard<std::mutex> lock(m_consumer->mutex);
        m_consumer->item = nullptr;
        m_consumer->playing = false;
    }

    auto decoder = std::move(m_decoder);
    auto consumer = std::move(m_consumer);
    std::string path = std::move(m_attachedPath);
    const int mode = m_attachedDecodeMode;
    m_attachedDecodeMode = -1;

    if (decoder && consumer) {
        DecoderRegistry::instance().detach(path, mode, decoder, consumer);
    }

    if (clearFrame) {
        {
            std::lock_guard<std::mutex> lock(m_frameMutex);
            m_pendingFrame.reset();
            m_frameDirty = false;
            m_clearTexture = true;
        }
        if (!m_activeBackend.isEmpty() || !m_fallbackReason.isEmpty() || m_fallbackIsWarning) {
            m_activeBackend.clear();
            m_fallbackReason.clear();
            m_fallbackIsWarning = false;
            Q_EMIT decoderStatusChanged();
        }
        if (window()) {
            QMetaObject::invokeMethod(this, &QQuickItem::update, Qt::QueuedConnection);
        }
    }
}

QSGNode *LiteVideoItem::updatePaintNode(QSGNode *oldNode, UpdatePaintNodeData *)
{
    std::shared_ptr<const YuvFrame> frameToUpload;
    std::weak_ptr<SharedDecoder> frameDecoder;
    bool clearTex = false;

    {
        std::lock_guard<std::mutex> lock(m_frameMutex);
        clearTex = m_clearTexture;
        m_clearTexture = false;
        if (m_frameDirty && m_pendingFrame) {
            frameToUpload = std::move(m_pendingFrame);
            frameDecoder = m_pendingDecoder;
            m_frameDirty = false;
        }
    }

    if (clearTex) {
        delete oldNode;
        return nullptr;
    }

    auto *node = static_cast<YuvVideoNode *>(oldNode);

    if (frameToUpload && frameToUpload->isValid()) {
        if (!window()) {
            return node;
        }
        if (!node) {
            node = new YuvVideoNode();
        }
        const auto res = node->setFrame(window(), *frameToUpload);
        if (auto dec = frameDecoder.lock()) {
            if (res == YuvVideoNode::UploadResult::UploadedDmaBuf) {
                dec->reportDmaBufResult(true);
            } else if (res == YuvVideoNode::UploadResult::DmaBufFailedUsedCpuFallback
                       || (res == YuvVideoNode::UploadResult::Failed && frameToUpload->hasDmaBuf())) {
                dec->reportDmaBufResult(false);
            }
        }
        if (res == YuvVideoNode::UploadResult::Failed) {
            return node;
        }
    }

    if (node && !node->frameSize().isEmpty()) {
        node->setRect(computeDestRect(boundingRect(), node->frameSize(), m_fillMode));
    }

    return node;
}
