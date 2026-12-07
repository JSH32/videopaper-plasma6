#pragma once

#include <QImage>
#include <QRectF>
#include <QSGGeometryNode>
#include <QSGMaterial>
#include <QSGMaterialShader>
#include <QSGTexture>
#include <QSize>

#include <cstdint>
#include <memory>

class QQuickWindow;
struct AVFrame;

struct DmaBufPlane {
    int fd = -1;
    uint32_t offset = 0;
    uint32_t pitch = 0;
    uint32_t fourcc = 0;
    uint64_t modifier = 0;
    int width = 0;
    int height = 0;
};

struct DmaBufFrame {
    std::shared_ptr<AVFrame> owner;
    DmaBufPlane planeY;
    DmaBufPlane planeUV;

    bool isValid() const
    {
        return owner && planeY.fd >= 0 && planeUV.fd >= 0
            && planeY.width > 0 && planeY.height > 0
            && planeUV.width > 0 && planeUV.height > 0;
    }
};

struct YuvFrame {
    enum class Format : int {
        NV12 = 0,
        YUV420P = 1,
        DmaBufNV12 = 2,
    };

    enum class ColorSpace : int {
        BT601 = 0,
        BT709 = 1,
        BT2020 = 2,
    };

    Format format = Format::NV12;
    ColorSpace colorSpace = ColorSpace::BT709;
    bool fullRange = false;

    int width = 0;
    int height = 0;
    int chromaWidth = 0;
    int chromaHeight = 0;

    QImage planeY;
    QImage planeU;
    QImage planeV;

    std::shared_ptr<DmaBufFrame> dmabuf;

    bool hasCpuPlanes() const
    {
        if (width <= 0 || height <= 0 || planeY.isNull() || planeU.isNull()) {
            return false;
        }
        return format != Format::YUV420P || !planeV.isNull();
    }

    bool hasDmaBuf() const
    {
        return dmabuf && dmabuf->isValid();
    }

    bool isValid() const
    {
        return width > 0 && height > 0 && (hasDmaBuf() || hasCpuPlanes());
    }
};

class YuvMaterial : public QSGMaterial
{
public:
    YuvMaterial();
    ~YuvMaterial() override;

    QSGMaterialType *type() const override;
    QSGMaterialShader *createShader(QSGRendererInterface::RenderMode renderMode) const override;
    int compare(const QSGMaterial *other) const override;

    void releaseDmaBufResources();

    std::unique_ptr<QSGTexture> texY;
    std::unique_ptr<QSGTexture> texU;
    std::unique_ptr<QSGTexture> texV;

    void *eglDisplay = nullptr;
    void *eglImageY = nullptr;
    void *eglImageUV = nullptr;
    unsigned int glTexY = 0;
    unsigned int glTexUV = 0;
    std::shared_ptr<DmaBufFrame> activeDmaBuf;

    YuvFrame::Format format = YuvFrame::Format::NV12;
    YuvFrame::ColorSpace colorSpace = YuvFrame::ColorSpace::BT709;
    bool fullRange = false;

    int width = 0;
    int height = 0;
    int chromaWidth = 0;
    int chromaHeight = 0;
    int yTexWidth = 0;
    int cTexWidth = 0;
};

class YuvVideoNode : public QSGGeometryNode
{
public:
    enum class UploadResult {
        Failed,
        UploadedCpu,
        UploadedDmaBuf,
        DmaBufFailedUsedCpuFallback,
    };

    YuvVideoNode();
    ~YuvVideoNode() override = default;

    UploadResult setFrame(QQuickWindow *window, const YuvFrame &frame);
    void setRect(const QRectF &rect);
    QSize frameSize() const { return m_frameSize; }

private:
    bool tryUploadDmaBuf(QQuickWindow *window, const YuvFrame &frame);
    bool uploadCpuPlanes(QQuickWindow *window, const YuvFrame &frame);

    QSGGeometry m_geometry;
    YuvMaterial m_material;
    QSize m_frameSize;
    QRectF m_rect;
};
