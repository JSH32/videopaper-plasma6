#include "videowallpaperitem.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QMetaObject>
#include <QQuickWindow>
#include <QSGSimpleTextureNode>
#include <QSGTexture>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <limits>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/imgutils.h>
#include <libswscale/swscale.h>
}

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
        } else {
            const qreal w = bounds.height() * frameAspect;
            return QRectF(bounds.x() + (bounds.width() - w) * 0.5, bounds.y(), w, bounds.height());
        }
    }

    if (frameAspect > viewAspect) {
        const qreal w = bounds.height() * frameAspect;
        return QRectF(bounds.x() + (bounds.width() - w) * 0.5, bounds.y(), w, bounds.height());
    } else {
        const qreal h = bounds.width() / frameAspect;
        return QRectF(bounds.x(), bounds.y() + (bounds.height() - h) * 0.5, bounds.width(), h);
    }
}

} // namespace

LiteVideoItem::LiteVideoItem(QQuickItem *parent)
    : QQuickItem(parent)
{
    setFlag(ItemHasContents, true);
    setClip(true);

    if (auto *app = QCoreApplication::instance()) {
        connect(app, &QCoreApplication::aboutToQuit, this, [this]() {
            stopWorker(true);
        });
    }
}

LiteVideoItem::~LiteVideoItem()
{
    stopWorker(true);
}

void LiteVideoItem::setSource(const QUrl &url)
{
    if (m_source == url) {
        return;
    }
    m_source = url;
    m_lastPtsUs.store(0, std::memory_order_relaxed);
    Q_EMIT sourceChanged();

    stopWorker(true);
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
    m_maxFpsAtomic.store(clamped, std::memory_order_relaxed);
    Q_EMIT maxFpsChanged();
}

void LiteVideoItem::geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry)
{
    QQuickItem::geometryChange(newGeometry, oldGeometry);
    const qreal dpr = window() ? window()->effectiveDevicePixelRatio() : 1.0;
    const int w = std::clamp(static_cast<int>(std::lround(newGeometry.width() * dpr)), 64, 3840);
    const int h = std::clamp(static_cast<int>(std::lround(newGeometry.height() * dpr)), 64, 2160);
    m_targetWidth.store(w, std::memory_order_relaxed);
    m_targetHeight.store(h, std::memory_order_relaxed);
    update();
}

void LiteVideoItem::releaseResources()
{
    stopWorker(true);
}

void LiteVideoItem::reconcilePlayback()
{
    const std::string path = toLocalPath(m_source);
    if (path.empty() || !QFileInfo::exists(QString::fromStdString(path))) {
        stopWorker(true);
        return;
    }

    if (!m_playing) {
        if (m_unloadWhenPaused) {
            stopWorker(true);
        } else {
            m_paused.store(true, std::memory_order_release);
            m_ctrlCv.notify_all();
        }
        return;
    }

    m_paused.store(false, std::memory_order_release);
    if (!m_worker.joinable() || !m_running.load(std::memory_order_acquire)) {
        startWorker();
    } else {
        m_ctrlCv.notify_all();
    }
}

void LiteVideoItem::startWorker()
{
    stopWorker(false);

    const std::string path = toLocalPath(m_source);
    if (path.empty()) {
        return;
    }

    m_stop.store(false, std::memory_order_release);
    m_paused.store(!m_playing, std::memory_order_release);
    m_running.store(true, std::memory_order_release);
    const int64_t resumePts = m_lastPtsUs.load(std::memory_order_relaxed);

    m_worker = std::thread(&LiteVideoItem::decodeLoop, this, path, resumePts);
}

void LiteVideoItem::stopWorker(bool clearFrame)
{
    m_stop.store(true, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lock(m_ctrlMutex);
    }
    m_ctrlCv.notify_all();

    if (m_worker.joinable()) {
        m_worker.join();
    }

    if (clearFrame) {
        {
            std::lock_guard<std::mutex> lock(m_frameMutex);
            m_pendingFrame = QImage();
            m_frameDirty = false;
            m_clearTexture = true;
        }
        if (window()) {
            QMetaObject::invokeMethod(this, &QQuickItem::update, Qt::QueuedConnection);
        }
    }
}

void LiteVideoItem::decodeLoop(std::string path, int64_t resumePtsUs)
{
    AVFormatContext *fmtCtx = nullptr;
    AVCodecContext *codecCtx = nullptr;
    AVFrame *frame = nullptr;
    AVPacket *pkt = nullptr;
    SwsContext *swsCtx = nullptr;
    uint8_t *swsBuf[4] = { nullptr, nullptr, nullptr, nullptr };
    int swsLinesize[4] = { 0, 0, 0, 0 };

    auto cleanup = [&]() {
        if (swsBuf[0]) av_freep(&swsBuf[0]);
        if (swsCtx) sws_freeContext(swsCtx);
        if (pkt) av_packet_free(&pkt);
        if (frame) av_frame_free(&frame);
        if (codecCtx) avcodec_free_context(&codecCtx);
        if (fmtCtx) avformat_close_input(&fmtCtx);
        m_running.store(false, std::memory_order_release);
    };

    if (avformat_open_input(&fmtCtx, path.c_str(), nullptr, nullptr) < 0) {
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
    codecCtx = avcodec_alloc_context3(decoder);
    if (!codecCtx || avcodec_parameters_to_context(codecCtx, stream->codecpar) < 0) {
        cleanup();
        return;
    }

    codecCtx->thread_count = 2;
    codecCtx->thread_type = FF_THREAD_FRAME | FF_THREAD_SLICE;

    if (avcodec_open2(codecCtx, decoder, nullptr) < 0) {
        cleanup();
        return;
    }

    frame = av_frame_alloc();
    pkt = av_packet_alloc();
    if (!frame || !pkt) {
        cleanup();
        return;
    }

    if (resumePtsUs > 0) {
        const int64_t seekTarget = av_rescale_q(resumePtsUs, AVRational{1, 1000000}, stream->time_base);
        av_seek_frame(fmtCtx, videoStream, seekTarget, AVSEEK_FLAG_BACKWARD);
        avcodec_flush_buffers(codecCtx);
    }

    double nativeFps = av_q2d(av_guess_frame_rate(fmtCtx, stream, nullptr));
    if (!std::isfinite(nativeFps) || nativeFps <= 1.0 || nativeFps > 240.0) {
        nativeFps = 30.0;
    }

    int cachedSrcW = 0, cachedSrcH = 0, cachedSrcFmt = -1;
    int cachedDstW = 0, cachedDstH = 0;

    auto nextFrameTime = std::chrono::steady_clock::now();
    auto lastUploadTime = std::chrono::steady_clock::time_point::min();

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
            avformat_seek_file(fmtCtx, videoStream, std::numeric_limits<int64_t>::min(), 0, std::numeric_limits<int64_t>::max(), 0);
            avcodec_flush_buffers(codecCtx);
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
            continue;
        }

        while (!m_stop.load(std::memory_order_acquire)) {
            const int recvRet = avcodec_receive_frame(codecCtx, frame);
            if (recvRet == AVERROR(EAGAIN) || recvRet == AVERROR_EOF) {
                break;
            }
            if (recvRet < 0) {
                break;
            }

            if (frame->best_effort_timestamp != AV_NOPTS_VALUE) {
                const int64_t ptsUs = av_rescale_q(frame->best_effort_timestamp, stream->time_base, AVRational{1, 1000000});
                m_lastPtsUs.store(ptsUs, std::memory_order_relaxed);
            }

            const int cap = m_maxFpsAtomic.load(std::memory_order_relaxed);
            const auto nowBeforeScale = std::chrono::steady_clock::now();
            bool shouldUpload = true;
            if (cap > 0 && lastUploadTime != std::chrono::steady_clock::time_point::min()) {
                const auto minInterval = std::chrono::microseconds(static_cast<int64_t>(1000000.0 / cap));
                if (nowBeforeScale - lastUploadTime < minInterval) {
                    shouldUpload = false;
                }
            }

            if (shouldUpload) {
                const int srcW = frame->width;
                const int srcH = frame->height;
                const int maxW = m_targetWidth.load(std::memory_order_relaxed);
                const int maxH = m_targetHeight.load(std::memory_order_relaxed);

                int dstW = srcW;
                int dstH = srcH;
                if (srcW > maxW || srcH > maxH) {
                    const double scale = std::min(static_cast<double>(maxW) / srcW, static_cast<double>(maxH) / srcH);
                    dstW = std::max(2, static_cast<int>(std::lround(srcW * scale)) & ~1);
                    dstH = std::max(2, static_cast<int>(std::lround(srcH * scale)) & ~1);
                }

                if (!swsCtx || srcW != cachedSrcW || srcH != cachedSrcH || frame->format != cachedSrcFmt
                    || dstW != cachedDstW || dstH != cachedDstH) {
                    if (swsCtx) sws_freeContext(swsCtx);
                    if (swsBuf[0]) {
                        av_freep(&swsBuf[0]);
                        swsBuf[1] = swsBuf[2] = swsBuf[3] = nullptr;
                        swsLinesize[0] = swsLinesize[1] = swsLinesize[2] = swsLinesize[3] = 0;
                    }
                    swsCtx = sws_getContext(
                        srcW, srcH, static_cast<AVPixelFormat>(frame->format),
                        dstW, dstH, AV_PIX_FMT_RGBA,
                        SWS_BILINEAR, nullptr, nullptr, nullptr);
                    if (av_image_alloc(swsBuf, swsLinesize, dstW, dstH, AV_PIX_FMT_RGBA, 32) < 0) {
                        swsBuf[0] = nullptr;
                    }
                    cachedSrcW = srcW;
                    cachedSrcH = srcH;
                    cachedSrcFmt = frame->format;
                    cachedDstW = dstW;
                    cachedDstH = dstH;
                }

                if (swsCtx && swsBuf[0]) {
                    sws_scale(swsCtx, frame->data, frame->linesize, 0, srcH, swsBuf, swsLinesize);

                    QImage img(dstW, dstH, QImage::Format_RGBA8888);
                    const int rowBytes = dstW * 4;
                    for (int y = 0; y < dstH; ++y) {
                        std::memcpy(img.scanLine(y), swsBuf[0] + y * swsLinesize[0], rowBytes);
                    }

                    {
                        std::lock_guard<std::mutex> lock(m_frameMutex);
                        m_pendingFrame = std::move(img);
                        m_frameDirty = true;
                        m_clearTexture = false;
                    }
                    lastUploadTime = nowBeforeScale;

                    if (!m_stop.load(std::memory_order_acquire)) {
                        QMetaObject::invokeMethod(this, &QQuickItem::update, Qt::QueuedConnection);
                    }
                }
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

QSGNode *LiteVideoItem::updatePaintNode(QSGNode *oldNode, UpdatePaintNodeData *)
{
    QImage frameToUpload;
    bool clearTex = false;

    {
        std::lock_guard<std::mutex> lock(m_frameMutex);
        clearTex = m_clearTexture;
        m_clearTexture = false;
        if (m_frameDirty && !m_pendingFrame.isNull()) {
            frameToUpload = std::move(m_pendingFrame);
            m_frameDirty = false;
        }
    }

    if (clearTex) {
        delete oldNode;
        return nullptr;
    }

    auto *node = static_cast<QSGSimpleTextureNode *>(oldNode);

    if (!frameToUpload.isNull()) {
        if (!window()) {
            return node;
        }
        QSGTexture *tex = window()->createTextureFromImage(frameToUpload, QQuickWindow::TextureIsOpaque);
        if (!tex) {
            return node;
        }
        if (!node) {
            node = new QSGSimpleTextureNode();
            node->setOwnsTexture(true);
            node->setFiltering(QSGTexture::Linear);
        }
        node->setTexture(tex);
    }

    if (node && node->texture()) {
        node->setRect(computeDestRect(boundingRect(), node->texture()->textureSize(), m_fillMode));
    }

    return node;
}
