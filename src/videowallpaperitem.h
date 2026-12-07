#pragma once

#include "yuvvideonode.h"

#include <QQuickItem>
#include <QUrl>

#include <memory>
#include <mutex>
#include <string>

struct DecoderConsumer;
class SharedDecoder;

class LiteVideoItem : public QQuickItem
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(QUrl source READ source WRITE setSource NOTIFY sourceChanged)
    Q_PROPERTY(bool playing READ playing WRITE setPlaying NOTIFY playingChanged)
    Q_PROPERTY(bool unloadWhenPaused READ unloadWhenPaused WRITE setUnloadWhenPaused NOTIFY unloadWhenPausedChanged)
    Q_PROPERTY(int fillMode READ fillMode WRITE setFillMode NOTIFY fillModeChanged)
    Q_PROPERTY(int maxFps READ maxFps WRITE setMaxFps NOTIFY maxFpsChanged)
    Q_PROPERTY(int decodeMode READ decodeMode WRITE setDecodeMode NOTIFY decodeModeChanged)
    Q_PROPERTY(QString activeBackend READ activeBackend NOTIFY decoderStatusChanged)
    Q_PROPERTY(QString fallbackReason READ fallbackReason NOTIFY decoderStatusChanged)
    Q_PROPERTY(bool fallbackIsWarning READ fallbackIsWarning NOTIFY decoderStatusChanged)

public:
    enum FillMode {
        PreserveAspectCrop = 0,
        PreserveAspectFit = 1,
        Stretch = 2,
    };
    Q_ENUM(FillMode)

    enum DecodeMode {
        DecodeAuto = 0,
        DecodeCpu = 1,
        DecodeVaapi = 2,
    };
    Q_ENUM(DecodeMode)

    explicit LiteVideoItem(QQuickItem *parent = nullptr);
    ~LiteVideoItem() override;

    QUrl source() const { return m_source; }
    void setSource(const QUrl &url);

    bool playing() const { return m_playing; }
    void setPlaying(bool playing);

    bool unloadWhenPaused() const { return m_unloadWhenPaused; }
    void setUnloadWhenPaused(bool unload);

    int fillMode() const { return m_fillMode; }
    void setFillMode(int mode);

    int maxFps() const { return m_maxFps; }
    void setMaxFps(int fps);

    int decodeMode() const { return m_decodeMode; }
    void setDecodeMode(int mode);

    QString activeBackend() const { return m_activeBackend; }
    QString fallbackReason() const { return m_fallbackReason; }
    bool fallbackIsWarning() const { return m_fallbackIsWarning; }

    void deliverFrame(std::shared_ptr<const YuvFrame> frame, std::weak_ptr<SharedDecoder> decoder);
    void deliverStatus(QString backend, QString reason, bool isWarning);

Q_SIGNALS:
    void sourceChanged();
    void playingChanged();
    void unloadWhenPausedChanged();
    void fillModeChanged();
    void maxFpsChanged();
    void decodeModeChanged();
    void decoderStatusChanged();

protected:
    QSGNode *updatePaintNode(QSGNode *oldNode, UpdatePaintNodeData *data) override;
    void geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry) override;
    void releaseResources() override;

private:
    void reconcilePlayback();
    void detachDecoder(bool clearFrame);

    QUrl m_source;
    bool m_playing = true;
    bool m_unloadWhenPaused = true;
    int m_fillMode = PreserveAspectCrop;
    int m_maxFps = 0;
    int m_decodeMode = DecodeAuto;

    std::shared_ptr<DecoderConsumer> m_consumer;
    std::shared_ptr<SharedDecoder> m_decoder;
    std::string m_attachedPath;
    int m_attachedDecodeMode = -1;

    std::mutex m_frameMutex;
    std::shared_ptr<const YuvFrame> m_pendingFrame;
    std::weak_ptr<SharedDecoder> m_pendingDecoder;
    bool m_frameDirty = false;
    bool m_clearTexture = false;

    QString m_activeBackend;
    QString m_fallbackReason;
    bool m_fallbackIsWarning = false;
};
