#pragma once

#include <QColor>
#include <QImage>
#include <QQuickItem>
#include <QUrl>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>

class LiteVideoItem : public QQuickItem
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(QUrl source READ source WRITE setSource NOTIFY sourceChanged)
    Q_PROPERTY(bool playing READ playing WRITE setPlaying NOTIFY playingChanged)
    Q_PROPERTY(bool unloadWhenPaused READ unloadWhenPaused WRITE setUnloadWhenPaused NOTIFY unloadWhenPausedChanged)
    Q_PROPERTY(int fillMode READ fillMode WRITE setFillMode NOTIFY fillModeChanged)
    Q_PROPERTY(int maxFps READ maxFps WRITE setMaxFps NOTIFY maxFpsChanged)

public:
    enum FillMode {
        PreserveAspectCrop = 0,
        PreserveAspectFit = 1,
        Stretch = 2,
    };
    Q_ENUM(FillMode)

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

Q_SIGNALS:
    void sourceChanged();
    void playingChanged();
    void unloadWhenPausedChanged();
    void fillModeChanged();
    void maxFpsChanged();

protected:
    QSGNode *updatePaintNode(QSGNode *oldNode, UpdatePaintNodeData *data) override;
    void geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry) override;
    void releaseResources() override;

private:
    void reconcilePlayback();
    void startWorker();
    void stopWorker(bool clearFrame);
    void decodeLoop(std::string path, int64_t resumePtsUs);

    QUrl m_source;
    bool m_playing = true;
    bool m_unloadWhenPaused = true;
    int m_fillMode = PreserveAspectCrop;
    int m_maxFps = 0;

    std::thread m_worker;
    std::atomic<bool> m_stop{false};
    std::atomic<bool> m_paused{false};
    std::atomic<bool> m_running{false};
    std::atomic<int> m_targetWidth{2560};
    std::atomic<int> m_targetHeight{1440};
    std::atomic<int> m_maxFpsAtomic{0};
    std::atomic<int64_t> m_lastPtsUs{0};

    std::mutex m_ctrlMutex;
    std::condition_variable m_ctrlCv;

    std::mutex m_frameMutex;
    QImage m_pendingFrame;
    bool m_frameDirty = false;
    bool m_clearTexture = false;
};
