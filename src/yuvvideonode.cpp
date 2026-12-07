#include "yuvvideonode.h"

#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QSGTexture>
#include <qsgtexture_platform.h>

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <dlfcn.h>

#include <cstring>

namespace {

constexpr uint64_t kDrmFormatModInvalid = 0x00ffffffffffffffULL;

struct EglDmaBufApi {
    using GetCurrentDisplayFn = EGLDisplay (*)();
    using QueryStringFn = const char *(*)(EGLDisplay, EGLint);
    using GetProcAddressFn = void (*(*)(const char *))();

    GetCurrentDisplayFn getCurrentDisplay = nullptr;
    QueryStringFn queryString = nullptr;
    PFNEGLCREATEIMAGEKHRPROC createImageKHR = nullptr;
    PFNEGLDESTROYIMAGEKHRPROC destroyImageKHR = nullptr;
    PFNGLEGLIMAGETARGETTEXTURE2DOESPROC glEGLImageTargetTexture2DOES = nullptr;
    bool initialized = false;
    bool available = false;

    static EglDmaBufApi &instance()
    {
        static EglDmaBufApi api;
        if (!api.initialized) {
            api.init();
        }
        return api;
    }

    void init()
    {
        initialized = true;
        void *eglLib = dlopen("libEGL.so.1", RTLD_LAZY | RTLD_NOLOAD);
        if (!eglLib) {
            eglLib = dlopen("libEGL.so.1", RTLD_LAZY | RTLD_LOCAL);
        }
        if (!eglLib) {
            return;
        }

        getCurrentDisplay = reinterpret_cast<GetCurrentDisplayFn>(dlsym(eglLib, "eglGetCurrentDisplay"));
        queryString = reinterpret_cast<QueryStringFn>(dlsym(eglLib, "eglQueryString"));
        auto getProc = reinterpret_cast<GetProcAddressFn>(dlsym(eglLib, "eglGetProcAddress"));
        if (!getCurrentDisplay || !queryString || !getProc) {
            return;
        }

        createImageKHR = reinterpret_cast<PFNEGLCREATEIMAGEKHRPROC>(getProc("eglCreateImageKHR"));
        destroyImageKHR = reinterpret_cast<PFNEGLDESTROYIMAGEKHRPROC>(getProc("eglDestroyImageKHR"));
        glEGLImageTargetTexture2DOES = reinterpret_cast<PFNGLEGLIMAGETARGETTEXTURE2DOESPROC>(
            getProc("glEGLImageTargetTexture2DOES"));

        available = (createImageKHR && destroyImageKHR && glEGLImageTargetTexture2DOES);
    }
};

EGLImageKHR createPlaneEglImage(const EglDmaBufApi &api, EGLDisplay dpy,
                                const DmaBufPlane &plane, bool hasModifiers)
{
    EGLint attrs[20];
    int i = 0;
    attrs[i++] = EGL_WIDTH;
    attrs[i++] = plane.width;
    attrs[i++] = EGL_HEIGHT;
    attrs[i++] = plane.height;
    attrs[i++] = EGL_LINUX_DRM_FOURCC_EXT;
    attrs[i++] = static_cast<EGLint>(plane.fourcc);
    attrs[i++] = EGL_DMA_BUF_PLANE0_FD_EXT;
    attrs[i++] = plane.fd;
    attrs[i++] = EGL_DMA_BUF_PLANE0_OFFSET_EXT;
    attrs[i++] = static_cast<EGLint>(plane.offset);
    attrs[i++] = EGL_DMA_BUF_PLANE0_PITCH_EXT;
    attrs[i++] = static_cast<EGLint>(plane.pitch);
    if (hasModifiers && plane.modifier != kDrmFormatModInvalid) {
        attrs[i++] = EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT;
        attrs[i++] = static_cast<EGLint>(plane.modifier & 0xffffffffu);
        attrs[i++] = EGL_DMA_BUF_PLANE0_MODIFIER_HI_EXT;
        attrs[i++] = static_cast<EGLint>(plane.modifier >> 32);
    }
    attrs[i++] = EGL_NONE;

    return api.createImageKHR(dpy, EGL_NO_CONTEXT, EGL_LINUX_DMA_BUF_EXT, nullptr, attrs);
}

struct YuvUniforms {
    float matrix[16];
    float rowR[4];
    float rowG[4];
    float rowB[4];
    float yMetrics[4];
    float cMetrics[4];
};
static_assert(sizeof(YuvUniforms) == 144, "YuvUniforms must match std140 shader block size");

void computeYuvMatrix(YuvFrame::ColorSpace cs, bool fullRange,
                      float rowR[4], float rowG[4], float rowB[4])
{
    double kr = 0.2126;
    double kb = 0.0722;
    if (cs == YuvFrame::ColorSpace::BT601) {
        kr = 0.299;
        kb = 0.114;
    } else if (cs == YuvFrame::ColorSpace::BT2020) {
        kr = 0.2627;
        kb = 0.0593;
    }
    const double kg = 1.0 - kr - kb;

    const double yScale = fullRange ? 1.0 : (255.0 / 219.0);
    const double yOffset = fullRange ? 0.0 : (16.0 / 255.0);
    const double cScale = fullRange ? 1.0 : (255.0 / 224.0);
    const double cOffset = 128.0 / 255.0;

    const double rV = 2.0 * (1.0 - kr);
    const double gU = -2.0 * kb * (1.0 - kb) / kg;
    const double gV = -2.0 * kr * (1.0 - kr) / kg;
    const double bU = 2.0 * (1.0 - kb);

    rowR[0] = static_cast<float>(yScale);
    rowR[1] = 0.0f;
    rowR[2] = static_cast<float>(rV * cScale);
    rowR[3] = static_cast<float>(-yScale * yOffset - rV * cScale * cOffset);

    rowG[0] = static_cast<float>(yScale);
    rowG[1] = static_cast<float>(gU * cScale);
    rowG[2] = static_cast<float>(gV * cScale);
    rowG[3] = static_cast<float>(-yScale * yOffset - (gU + gV) * cScale * cOffset);

    rowB[0] = static_cast<float>(yScale);
    rowB[1] = static_cast<float>(bU * cScale);
    rowB[2] = 0.0f;
    rowB[3] = static_cast<float>(-yScale * yOffset - bU * cScale * cOffset);
}

std::unique_ptr<QSGTexture> createPlaneTexture(QQuickWindow *window, const QImage &plane)
{
    std::unique_ptr<QSGTexture> tex(
        window->createTextureFromImage(plane, QQuickWindow::TextureHasAlphaChannel));
    if (tex) {
        tex->setFiltering(QSGTexture::Nearest);
        tex->setMipmapFiltering(QSGTexture::None);
        tex->setHorizontalWrapMode(QSGTexture::ClampToEdge);
        tex->setVerticalWrapMode(QSGTexture::ClampToEdge);
    }
    return tex;
}

class YuvMaterialShader : public QSGMaterialShader
{
public:
    YuvMaterialShader()
    {
        setShaderFileName(VertexStage, QStringLiteral(":/org/videopaper/plasma6/shaders/yuv.vert.qsb"));
        setShaderFileName(FragmentStage, QStringLiteral(":/org/videopaper/plasma6/shaders/yuv.frag.qsb"));
    }

    bool updateUniformData(RenderState &state, QSGMaterial *newMaterial, QSGMaterial *oldMaterial) override
    {
        QByteArray *buf = state.uniformData();
        if (!buf || buf->size() < static_cast<qsizetype>(sizeof(YuvUniforms))) {
            return false;
        }

        auto *u = reinterpret_cast<YuvUniforms *>(buf->data());
        bool changed = false;

        if (state.isMatrixDirty()) {
            const QMatrix4x4 m = state.combinedMatrix();
            std::memcpy(u->matrix, m.constData(), sizeof(u->matrix));
            changed = true;
        }

        const auto *mat = static_cast<const YuvMaterial *>(newMaterial);
        YuvUniforms next{};
        computeYuvMatrix(mat->colorSpace, mat->fullRange, next.rowR, next.rowG, next.rowB);
        next.yMetrics[0] = static_cast<float>(mat->width);
        next.yMetrics[1] = static_cast<float>(mat->height);
        next.yMetrics[2] = static_cast<float>(mat->yTexWidth);
        next.yMetrics[3] = static_cast<float>(static_cast<int>(mat->format));

        next.cMetrics[0] = static_cast<float>(mat->chromaWidth);
        next.cMetrics[1] = static_cast<float>(mat->chromaHeight);
        next.cMetrics[2] = static_cast<float>(mat->cTexWidth);
        next.cMetrics[3] = state.opacity();

        const size_t tailSize = sizeof(YuvUniforms) - sizeof(next.matrix);
        if (!oldMaterial || std::memcmp(u->rowR, next.rowR, tailSize) != 0) {
            std::memcpy(u->rowR, next.rowR, tailSize);
            changed = true;
        }

        return changed;
    }

    void updateSampledImage(RenderState &state, int binding, QSGTexture **texture,
                            QSGMaterial *newMaterial, QSGMaterial *) override
    {
        auto *mat = static_cast<YuvMaterial *>(newMaterial);
        QSGTexture *tex = nullptr;
        if (binding == 1) {
            tex = mat->texY.get();
        } else if (binding == 2) {
            tex = mat->texU.get();
        } else if (binding == 3) {
            tex = mat->texV ? mat->texV.get() : mat->texU.get();
        }

        if (tex) {
            tex->commitTextureOperations(state.rhi(), state.resourceUpdateBatch());
        }
        *texture = tex;
    }
};

} // namespace

YuvMaterial::YuvMaterial()
{
    setFlag(Blending, false);
    setFlag(NoBatching, true);
}

YuvMaterial::~YuvMaterial()
{
    texY.reset();
    texU.reset();
    texV.reset();
    releaseDmaBufResources();
}

void YuvMaterial::releaseDmaBufResources()
{
    auto &api = EglDmaBufApi::instance();
    if (eglDisplay && api.destroyImageKHR) {
        if (eglImageY) {
            api.destroyImageKHR(static_cast<EGLDisplay>(eglDisplay), static_cast<EGLImageKHR>(eglImageY));
            eglImageY = nullptr;
        }
        if (eglImageUV) {
            api.destroyImageKHR(static_cast<EGLDisplay>(eglDisplay), static_cast<EGLImageKHR>(eglImageUV));
            eglImageUV = nullptr;
        }
    }

    if (glTexY || glTexUV) {
        if (auto *ctx = QOpenGLContext::currentContext()) {
            auto *gl = ctx->functions();
            if (glTexY) {
                GLuint id = glTexY;
                gl->glDeleteTextures(1, &id);
                glTexY = 0;
            }
            if (glTexUV) {
                GLuint id = glTexUV;
                gl->glDeleteTextures(1, &id);
                glTexUV = 0;
            }
        }
    }

    activeDmaBuf.reset();
    eglDisplay = nullptr;
}

QSGMaterialType *YuvMaterial::type() const
{
    static QSGMaterialType materialType;
    return &materialType;
}

QSGMaterialShader *YuvMaterial::createShader(QSGRendererInterface::RenderMode) const
{
    return new YuvMaterialShader();
}

int YuvMaterial::compare(const QSGMaterial *other) const
{
    const auto *o = static_cast<const YuvMaterial *>(other);
    if (texY.get() != o->texY.get()) return texY.get() < o->texY.get() ? -1 : 1;
    if (texU.get() != o->texU.get()) return texU.get() < o->texU.get() ? -1 : 1;
    if (texV.get() != o->texV.get()) return texV.get() < o->texV.get() ? -1 : 1;
    if (format != o->format) return static_cast<int>(format) - static_cast<int>(o->format);
    if (colorSpace != o->colorSpace) return static_cast<int>(colorSpace) - static_cast<int>(o->colorSpace);
    if (fullRange != o->fullRange) return fullRange ? 1 : -1;
    if (width != o->width) return width - o->width;
    if (height != o->height) return height - o->height;
    return 0;
}

YuvVideoNode::YuvVideoNode()
    : m_geometry(QSGGeometry::defaultAttributes_TexturedPoint2D(), 4)
{
    m_geometry.setDrawingMode(QSGGeometry::DrawTriangleStrip);
    setGeometry(&m_geometry);
    setMaterial(&m_material);
}

bool YuvVideoNode::tryUploadDmaBuf(QQuickWindow *window, const YuvFrame &frame)
{
    if (!window || !frame.hasDmaBuf()) {
        return false;
    }
    if (window->rendererInterface()->graphicsApi() != QSGRendererInterface::OpenGL) {
        return false;
    }
    auto *glCtx = QOpenGLContext::currentContext();
    if (!glCtx) {
        return false;
    }

    auto &api = EglDmaBufApi::instance();
    if (!api.available) {
        return false;
    }

    EGLDisplay dpy = api.getCurrentDisplay();
    if (dpy == EGL_NO_DISPLAY) {
        return false;
    }

    const char *exts = api.queryString(dpy, EGL_EXTENSIONS);
    if (!exts || !std::strstr(exts, "EGL_EXT_image_dma_buf_import")) {
        return false;
    }
    const bool hasModifiers = (std::strstr(exts, "EGL_EXT_image_dma_buf_import_modifiers") != nullptr);

    EGLImageKHR imgY = createPlaneEglImage(api, dpy, frame.dmabuf->planeY, hasModifiers);
    if (imgY == EGL_NO_IMAGE_KHR) {
        return false;
    }
    EGLImageKHR imgUV = createPlaneEglImage(api, dpy, frame.dmabuf->planeUV, hasModifiers);
    if (imgUV == EGL_NO_IMAGE_KHR) {
        api.destroyImageKHR(dpy, imgY);
        return false;
    }

    auto *gl = glCtx->functions();
    GLint prevBinding = 0;
    gl->glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevBinding);

    if (!m_material.glTexY) {
        GLuint ids[2] = {0, 0};
        gl->glGenTextures(2, ids);
        m_material.glTexY = ids[0];
        m_material.glTexUV = ids[1];
    }

    gl->glBindTexture(GL_TEXTURE_2D, m_material.glTexY);
    gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    api.glEGLImageTargetTexture2DOES(GL_TEXTURE_2D, static_cast<GLeglImageOES>(imgY));

    gl->glBindTexture(GL_TEXTURE_2D, m_material.glTexUV);
    gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    api.glEGLImageTargetTexture2DOES(GL_TEXTURE_2D, static_cast<GLeglImageOES>(imgUV));

    gl->glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(prevBinding));

    std::unique_ptr<QSGTexture> wrapY(QNativeInterface::QSGOpenGLTexture::fromNative(
        m_material.glTexY, window, QSize(frame.width, frame.height), QQuickWindow::TextureIsOpaque));
    std::unique_ptr<QSGTexture> wrapUV(QNativeInterface::QSGOpenGLTexture::fromNative(
        m_material.glTexUV, window, QSize(frame.chromaWidth, frame.chromaHeight), QQuickWindow::TextureIsOpaque));

    if (!wrapY || !wrapUV) {
        api.destroyImageKHR(dpy, imgY);
        api.destroyImageKHR(dpy, imgUV);
        return false;
    }

    wrapY->setFiltering(QSGTexture::Linear);
    wrapY->setMipmapFiltering(QSGTexture::None);
    wrapY->setHorizontalWrapMode(QSGTexture::ClampToEdge);
    wrapY->setVerticalWrapMode(QSGTexture::ClampToEdge);

    wrapUV->setFiltering(QSGTexture::Linear);
    wrapUV->setMipmapFiltering(QSGTexture::None);
    wrapUV->setHorizontalWrapMode(QSGTexture::ClampToEdge);
    wrapUV->setVerticalWrapMode(QSGTexture::ClampToEdge);

    if (m_material.eglDisplay && api.destroyImageKHR) {
        if (m_material.eglImageY) {
            api.destroyImageKHR(static_cast<EGLDisplay>(m_material.eglDisplay),
                                static_cast<EGLImageKHR>(m_material.eglImageY));
        }
        if (m_material.eglImageUV) {
            api.destroyImageKHR(static_cast<EGLDisplay>(m_material.eglDisplay),
                                static_cast<EGLImageKHR>(m_material.eglImageUV));
        }
    }

    m_material.eglDisplay = dpy;
    m_material.eglImageY = imgY;
    m_material.eglImageUV = imgUV;
    m_material.activeDmaBuf = frame.dmabuf;

    m_material.texY = std::move(wrapY);
    m_material.texU = std::move(wrapUV);
    m_material.texV.reset();

    m_material.format = YuvFrame::Format::DmaBufNV12;
    m_material.colorSpace = frame.colorSpace;
    m_material.fullRange = frame.fullRange;
    m_material.width = frame.width;
    m_material.height = frame.height;
    m_material.chromaWidth = frame.chromaWidth;
    m_material.chromaHeight = frame.chromaHeight;
    m_material.yTexWidth = frame.width;
    m_material.cTexWidth = frame.chromaWidth;
    m_frameSize = QSize(frame.width, frame.height);

    markDirty(QSGNode::DirtyMaterial);
    return true;
}

bool YuvVideoNode::uploadCpuPlanes(QQuickWindow *window, const YuvFrame &frame)
{
    if (!window || !frame.hasCpuPlanes()) {
        return false;
    }

    auto newY = createPlaneTexture(window, frame.planeY);
    auto newU = createPlaneTexture(window, frame.planeU);
    std::unique_ptr<QSGTexture> newV;
    const YuvFrame::Format cpuFormat = (frame.format == YuvFrame::Format::YUV420P)
        ? YuvFrame::Format::YUV420P
        : YuvFrame::Format::NV12;

    if (cpuFormat == YuvFrame::Format::YUV420P) {
        newV = createPlaneTexture(window, frame.planeV);
        if (!newV) {
            return false;
        }
    }

    if (!newY || !newU) {
        return false;
    }

    m_material.texY = std::move(newY);
    m_material.texU = std::move(newU);
    m_material.texV = std::move(newV);
    m_material.releaseDmaBufResources();

    m_material.format = cpuFormat;
    m_material.colorSpace = frame.colorSpace;
    m_material.fullRange = frame.fullRange;
    m_material.width = frame.width;
    m_material.height = frame.height;
    m_material.chromaWidth = frame.chromaWidth;
    m_material.chromaHeight = frame.chromaHeight;
    m_material.yTexWidth = frame.planeY.width();
    m_material.cTexWidth = frame.planeU.width();
    m_frameSize = QSize(frame.width, frame.height);

    markDirty(QSGNode::DirtyMaterial);
    return true;
}

YuvVideoNode::UploadResult YuvVideoNode::setFrame(QQuickWindow *window, const YuvFrame &frame)
{
    if (!window || !frame.isValid()) {
        return UploadResult::Failed;
    }

    if (frame.hasDmaBuf()) {
        if (tryUploadDmaBuf(window, frame)) {
            return UploadResult::UploadedDmaBuf;
        }
        if (frame.hasCpuPlanes() && uploadCpuPlanes(window, frame)) {
            return UploadResult::DmaBufFailedUsedCpuFallback;
        }
        return UploadResult::Failed;
    }

    if (uploadCpuPlanes(window, frame)) {
        return UploadResult::UploadedCpu;
    }
    return UploadResult::Failed;
}

void YuvVideoNode::setRect(const QRectF &rect)
{
    if (m_rect == rect) {
        return;
    }
    m_rect = rect;
    QSGGeometry::updateTexturedRectGeometry(&m_geometry, rect, QRectF(0.0, 0.0, 1.0, 1.0));
    markDirty(QSGNode::DirtyGeometry);
}
