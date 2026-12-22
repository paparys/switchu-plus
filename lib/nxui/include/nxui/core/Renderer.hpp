#pragma once
#include <nxui/core/Types.hpp>
#include <nxui/core/DisplayOrientation.hpp>
#include <nxui/core/GpuDevice.hpp>
#ifdef NXUI_BACKEND_DEKO3D
#include <deko3d.hpp>
#endif
#include <cstdint>
#include <vector>
#include <string>

namespace nxui {

class Texture;
class Font;

struct Vertex2D {
    float x, y;         // Position
    float u, v;         // Texture coordinate
    float r, g, b, a;   // Color (premultiplied alpha)
    float sx, sy;       // Position relative to rounded-shape centre
    float hx, hy;       // Rounded-shape half extent
    float rad;          // Corner radius; zero disables the mask
    float thick;        // Stroke width; zero fills the shape
};
static_assert(sizeof(Vertex2D) == 56);

struct VsUniforms {
    float projection[16];   // Ortho matrix (top-left origin)
};

struct FsUniforms {
    int32_t useTexture;
    float   param1;
    float   param2;
    float   param3;
    float   extra[4 * 4 * 3];
};

// Shader program IDs
enum class ShaderProgram {
    Basic,
    Backdrop,
    BlurH,
    BlurV,
    Wave,
    Gradient,
    Crossfade,
    Count
};

// Renderer
class Renderer {
public:
    explicit Renderer(GpuDevice& gpu);
    ~Renderer();

    /// Set the base directory for compiled shader (.dksh) files.
    /// Must be called BEFORE initialize(). Default: "romfs:/shaders/"
    static void setShaderBasePath(const std::string& path) { s_shaderBasePath = path; }
    static const std::string& shaderBasePath() { return s_shaderBasePath; }

    bool initialize();

    // Frame scope
    void beginFrame();
    void endFrame();

    // 2D drawing
    void drawRect(const Rect& r, const Color& c);
    void drawRectOutline(const Rect& r, const Color& c, float thickness = 1.f);
    void drawRoundedRect(const Rect& r, const Color& c, float radius);
    void drawRoundedRectOutline(const Rect& r, const Color& c, float radius, float thickness = 1.f);
    void drawFrostedInset(const Rect& r, const Color& tint, const Color& border,
                          const Color& highlight, float radius, float opacity = 1.f);
    void drawCircle(const Vec2& center, float radius, const Color& c, int segments = 32);
    void drawTriangle(const Vec2& p1, const Vec2& p2, const Vec2& p3, const Color& c);
    void drawGradientTriangle(const Vec2& p1, const Vec2& p2, const Vec2& p3,
                              const Color& c1, const Color& c2, const Color& c3);
    void drawLine(const Vec2& from, const Vec2& to, const Color& c, float thickness = 1.f);
    void drawGradientRect(const Rect& r, const Color& top, const Color& bottom);
    // Horizontal counterpart: left colour at r.x, right colour at r.right().
    void drawGradientRectH(const Rect& r, const Color& left, const Color& right);
    void drawTexture(const Texture* tex, const Rect& dest, const Color& tint = Color::white());
    /// Single-pass dissolve between two full-screen textures sharing one dest
    /// rect. Used for the hero background crossfade.
    void drawTextureCrossfade(const Texture* from, const Texture* to,
                              const Rect& dest, float t,
                              const Color& tint = Color::white());
    /// Four-point quad, corners in TL, TR, BR, BL order. Used by the Flow
    /// carousel to foreshorten a turned cover's outer edge.
    void drawQuad(const Vec2* corners, const Color& c);
    void drawTextureQuad(const Texture* tex, const Vec2* corners,
                         const Color& tint = Color::white());
    /// Convex polygon fan. Used by the Flow row to keep the turned card's
    /// rounded corners instead of drawing a sharp trapezoid.
    void drawPolygon(const Vec2* points, int count, const Color& c);
    void drawTexturePolygon(const Texture* tex, const Vec2* points,
                            const Vec2* uvs, int count,
                            const Color& tint = Color::white());
    /// Batched textured triangles. `points`/`uvs` hold three vertices per
    /// triangle; used for the densely tessellated Flow perspective mesh.
    void drawTextureTriangles(const Texture* tex, const Vec2* points,
                              const Vec2* uvs, int count,
                              const Color& tint = Color::white());
    void drawTextureSub(const Texture* tex, const Rect& src, const Rect& dest, const Color& tint = Color::white());
    /// Textured source rectangle mapped onto four arbitrary screen-space
    /// corners (TL, TR, BR, BL). Used for rotated atlas sprites.
    void drawTextureSubQuad(const Texture* tex, const Rect& src,
                            const Vec2* corners, const Color& tint = Color::white());
    /// Draw an already framebuffer-shaped capture so it covers the panel under
    /// the current layout projection (wallpaper / leave splash in portrait).
    void drawTextureFramebufferCover(const Texture* tex, const Color& tint = Color::white(),
                                     float scale = 1.f);
    void drawTextureRounded(const Texture* tex, const Rect& dest, float radius, const Color& tint = Color::white());
    void drawTextureSubRounded(const Texture* tex, const Rect& src, const Rect& dest,
                               float radius, const Color& tint = Color::white());
    void drawText(const std::string& text, const Vec2& pos, Font* font, const Color& color, float scale = 1.f);

    /// GPU→CPU readback of the last presented framebuffer. See GpuDevice.
    bool downloadFramebufferRgba(std::vector<uint8_t>& outRgba,
                                 int& outW, int& outH,
                                 bool halfRes = true);

    // Post-processing
    void captureToOffscreen(bool reuseIfValid = false);

    // Frosted backdrop for a glass panel. Only `region` (screen space) plus
    // the blur kernel's spread is captured and blurred; the same region and
    // settings reuse the result within a frame.
    void captureSharedBackdrop(const Rect& region, float radius, int passes);
    // Drops the cached frosted strip; the next captureSharedBackdrop recaptures.
    void invalidateSharedBackdrop();

    // Per-frame submission stats, reset in beginFrame(). The frame-time readout
    // uses them to tell draw-call pressure apart from fill-rate cost.
    std::uint32_t drawCallCount() const { return m_drawCalls; }
    void copyOffscreen(int srcTarget, int dstTarget);
    void drawOffscreen(int target, const Rect& dest, const Color& tint = Color::white());
    void drawOffscreenFramebufferCover(int target, const Color& tint = Color::white(),
                                       float scale = 1.f);
    void drawOffscreenRounded(int target, const Rect& dest, float radius,
                              const Color& tint = Color::white());
    /// Soft procedural background: render into a sub-viewport of one of the
    /// pattern targets (caller chooses the linear resolution) and composite only
    /// that content rectangle with drawPatternTargetCover. The current layout
    /// projection is kept, so the pattern is framebuffer-shaped in landscape and
    /// Flip-Grip portrait. The targets cycle with the frame so a previous
    /// composite read is never overwritten while still in flight. Capture/blur
    /// never touch them.
    static constexpr int patternTargetCount() { return GpuDevice::NUM_FB; }
    static constexpr int patternTargetBase() {
        return GpuDevice::NUM_OFFSCREEN - patternTargetCount();
    }
    static_assert(GpuDevice::NUM_OFFSCREEN == 3 + GpuDevice::NUM_FB,
                  "offscreen layout: 3 shared targets + one pattern target per swapchain image");
    /// Returns the target index to composite, or -1 when offscreen is absent.
    int beginPatternTarget(float renderScale = 1.f);
    void endPatternTarget();
    /// Composite the used sub-rectangle of a completed pattern target. The UV
    /// extent stays inside Renderer, so callers do not duplicate viewport math.
    void drawPatternTargetCover(int target, const Color& tint = Color::white());
    /// Monotonic tag for the shared pattern target pool. A caller may keep
    /// sampling a completed pattern only while this value is unchanged; any
    /// other pattern pass (or renderer reset) invalidates that cache.
    std::uint64_t patternEpoch() const { return m_patternEpoch; }
    // Changes whenever the descriptor table / GPU resources are rebuilt. A
    // cached texture must rebuild rather than sampling a stale descriptor.
    std::uint64_t resourceEpoch() const { return m_resourceEpoch; }
    void applyBlur(float radius = 1.0f, int passes = 2);
    void applyWave(float time, float amplitude, float frequency);

    // Switch shader program (flushes current batch)
    void useShader(ShaderProgram prog);

    // Push custom FS uniforms (flushes current batch)
    void pushFsUniforms(const FsUniforms& fs);

    // Scissor/clip stack
    void pushClipRect(const Rect& r);
    void popClipRect();

    // Scoped 2D rotation for procedural content that is normally drawn
    // axis-aligned (folder chrome, widget faces, text). Every emitted vertex is
    // rotated around the given logical-space centre until popRotation().
    // Rounded rectangle/texture helpers fall back to polygon geometry while a
    // rotation is active because the fragment rounded-box mask is axis-aligned.
    void pushRotation(float radians, const Vec2& centre);
    void popRotation();
    bool rotationActive() const { return m_rotationDepth > 0; }

    // Screen dimensions (framebuffer)
    int width()  const { return m_gpu.width(); }
    int height() const { return m_gpu.height(); }

    // Flip-Grip portrait: widgets draw in a logical canvas that the projection
    // rotates into the framebuffer. Landscape is identity.
    void setLayoutOrientation(DisplayOrientation orientation,
                              float logicalW = 0.f, float logicalH = 0.f);
    DisplayOrientation layoutOrientation() const { return m_layoutOrientation; }
    float layoutWidth() const {
        return m_layoutW > 0.f ? m_layoutW : static_cast<float>(m_gpu.width());
    }
    float layoutHeight() const {
        return m_layoutH > 0.f ? m_layoutH : static_cast<float>(m_gpu.height());
    }

    // Flush current batch
    void flush();

    // User-facing opacity style shared by every panel's flat layer.
    // tintEnabled replaces each panel's own layer colour; solid makes that
    // layer fully opaque instead of see-through.
    void setOpacityStyle(bool tintEnabled, const Color& tint, bool solid) {
        m_opacityTintEnabled = tintEnabled;
        m_opacityTint = tint;
        m_opacitySolid = solid;
    }
    bool opacityTintEnabled() const { return m_opacityTintEnabled; }
    const Color& opacityTint() const { return m_opacityTint; }
    bool opacitySolid() const { return m_opacitySolid; }

    // Shared chrome treatment. Tint mix blends a panel's own colour toward the
    // opacity tint; border scales every rim; grain adds the panel material;
    // shadow adds a soft falloff behind large panels.
    void setPanelStyle(int tintMixPct, int borderPct, int grainPct, int shadowPct) {
        m_panelTintMixPct = tintMixPct;
        m_panelBorderPct = borderPct;
        m_panelGrainPct = grainPct;
        m_panelShadowPct = shadowPct;
    }
    int panelTintMixPct() const { return m_panelTintMixPct; }
    int panelBorderPct() const { return m_panelBorderPct; }
    int panelGrainPct() const { return m_panelGrainPct; }
    int panelShadowPct() const { return m_panelShadowPct; }

    // Debug
    uint32_t vertexCount() const { return m_vtxCount; }
    void setBoxWireframeEnabled(bool enabled) { m_boxWireframeEnabled = enabled; }
    bool boxWireframeEnabled() const { return m_boxWireframeEnabled; }

    // Texture descriptor management
#ifdef NXUI_BACKEND_DEKO3D
    int registerTexture(const dk::ImageView& view);
    void updateTexture(int slot, const dk::ImageView& view);
    void releaseTextureSlot(int slot);
    void reclaimReleasedTextureSlotsAfterIdle();
#endif
    void bindTexture(int slot);
    void resetTextureSlots();

    GpuDevice& gpu() { return m_gpu; }

    // Offscreen descriptor slots
    int offscreenDescSlot(int target) const { return m_offDescSlot[target]; }

private:
    // Emit geometry helpers
    Vec2  m_shapeCentre {0.f, 0.f};
    Vec2  m_shapeHalf {0.f, 0.f};
    float m_shapeRadius = 0.f;
    float m_shapeThickness = 0.f;

    void beginShape(const Rect& dest, float radius, float thickness = 0.f);
    void endShape();
    void drawRoundedMasked(const Rect& dest, float radius, const Color& color,
                           const Rect& uv, float thickness = 0.f);
    void addVertex(float x, float y, float u, float v, const Color& c);
    void addQuad(float x0, float y0, float x1, float y1,
                 float u0, float v0, float u1, float v1, const Color& c);
    void addQuadGrad(float x0, float y0, float x1, float y1,
                     float u0, float v0, float u1, float v1,
                     const Color& cTop, const Color& cBot);
    void addQuadGradH(float x0, float y0, float x1, float y1,
                      float u0, float v0, float u1, float v1,
                      const Color& cLeft, const Color& cRight);

    // True when a screen-space rect lies entirely outside the active clip: the
    // scissor would discard every pixel, so the geometry can be skipped.
    bool fullyClipped(const Rect& r) const;

#ifdef NXUI_BACKEND_DEKO3D
    bool loadShaders();
    bool m_crossfadeShaderReady = false;
    void setupSampler();
    void updateProjection();
    void bindBlendFactors(DkBlendFactor srcColor, DkBlendFactor dstColor,
                          DkBlendFactor srcAlpha, DkBlendFactor dstAlpha);
    void bindRenderTarget(int offscreenIdx);
    void restoreRenderTarget();
    void applyBlurRegion(float radius, int passes, const DkScissor* scissor);
#endif

    GpuDevice& m_gpu;

#ifdef NXUI_BACKEND_DEKO3D
    static constexpr int SHADER_COUNT = (int)ShaderProgram::Count;
    dk::Shader m_vertShaders[SHADER_COUNT];
    dk::Shader m_fragShaders[SHADER_COUNT];
    ShaderProgram m_curShader = ShaderProgram::Basic;
#endif

    // Batching state
    Vertex2D*  m_vtxBase   = nullptr;
    uint32_t   m_vtxCount  = 0;
    uint32_t   m_vtxBatchStart = 0;
    int        m_curTexSlot = -1;
    int        m_curTexSlotB = -1;
    bool       m_texturing  = false;

    // Clip stack
    std::vector<Rect> m_clipStack;
    // One flag per push/pop call: 1 means the push matched the active clip and
    // changed no state, so the matching pop must not pop m_clipStack.
    std::vector<std::uint8_t> m_clipNoop;
    struct Rotation2D {
        float cos = 1.f;
        float sin = 0.f;
        Vec2 centre{};
    };
    static constexpr int kMaxRotationDepth = 4;
    Rotation2D m_rotationStack[kMaxRotationDepth]{};
    int m_rotationDepth = 0;

    // Texture descriptor tracking
    int m_nextDescSlot = 0;
    std::vector<int> m_freeDescSlots;
    struct DeferredDescSlot {
        int slot = -1;
        std::uint64_t reusableFrame = 0;
    };
    std::vector<DeferredDescSlot> m_deferredDescSlots;
    std::uint64_t m_frameSerial = 0;
    std::uint32_t m_drawCalls = 0;
    // Frame whose reusable backdrop capture is already in the offscreen target.
    std::uint64_t m_reuseCaptureFrame = 0;
    DisplayOrientation m_layoutOrientation = DisplayOrientation::Landscape0;
    float m_layoutW = 0.f;
    float m_layoutH = 0.f;
    // Logical clip rect → framebuffer AABB for the scissor under rotation.
    Rect layoutToFramebuffer(const Rect& logical) const;

    static constexpr int WHITE_TEX_SLOT = 0;

    // Offscreen target descriptor slots
    int m_offDescSlot[GpuDevice::NUM_OFFSCREEN] = {};

#ifdef NXUI_BACKEND_DEKO3D
    dk::Image          m_whiteImage;
    dk::UniqueMemBlock m_whiteMemBlock;

    // Track whether any image/sampler descriptor has been written
    // via CPU memcpy since the last GPU-side barrier.  When true,
    // flush() inserts barrier(DkBarrier_None, DkInvalidateFlags_Descriptors)
    // before the next draw call so the GPU re-reads from memory.
    bool m_descDirty = false;

    // Fragment-uniform dedupe: an identical block re-binds its existing ring
    // slot instead of forcing a draw, so steady-state effect passes merge.
    FsUniforms    m_lastFsUniforms {};
    ShaderProgram m_lastFsShader = ShaderProgram::Basic;
    DkGpuAddr     m_lastFsUboAddr = 0;
    bool          m_fsUniformsValid = false;
    // Basic program's per-draw fragment block (useTexture only). Reused while
    // the texturing state is unchanged instead of burning a ring slot.
    DkGpuAddr     m_basicFsUboAddr = 0;
    bool          m_basicFsUboValid = false;
    bool          m_basicFsTexturing = false;
    // Fragment uniform block currently bound in the command stream. Flushes
    // that reuse the same block skip the redundant bindUniformBuffer call.
    DkGpuAddr     m_boundFsUboAddr = 0;
    bool          m_boundFsUboValid = false;
    // Scissor and texture handle currently bound in the command stream.
    // Skipping unchanged values removes redundant state writes per flush.
    DkScissor     m_scissor{};
    bool          m_scissorValid = false;
    int           m_boundTexSlot = -1;
    int           m_boundTexSlotB = -1;
    bool          m_boundTexValid = false;
    bool          m_boundTexValidB = false;
    void setScissorTracked(const DkScissor& scissor);
#endif

#ifdef NXUI_BACKEND_SDL2
    // SDL2 backend: textures tracked by slot for binding
    std::vector<SDL_Texture*> m_texSlots;
    SDL_Texture* m_boundTex = nullptr;

    // Vertex buffer (CPU-side for SDL2)
    std::vector<Vertex2D> m_vtxBuf;
#endif

    bool m_boxWireframeEnabled = false;
    bool m_reusableOffscreenCaptureValid = false;
    // Frame-scoped frosted backdrop shared by GlassPanel. Any other write to
    // offscreen 0 (fresh capture, blur, target bind) invalidates it.
    bool          m_sharedBackdropValid = false;
    bool          m_patternTargetActive = false;
    float         m_patternContentUvExtent = 1.f;
    void drawOffscreenFramebufferCoverUv(int target, const Color& tint,
                                         float scale, float uvExtent);
    std::uint64_t m_patternEpoch = 0;
    std::uint64_t m_resourceEpoch = 0;
    float         m_sharedBackdropRadius = 0.f;
    int           m_sharedBackdropPasses = 0;
    // Offscreen-texel bounds of the cached frosted region.
    int           m_sharedBackdropX0 = 0;
    int           m_sharedBackdropY0 = 0;
    int           m_sharedBackdropX1 = 0;
    int           m_sharedBackdropY1 = 0;
    bool  m_opacityTintEnabled = false;
    Color m_opacityTint {1.f, 1.f, 1.f, 1.f};
    bool  m_opacitySolid = false;
    int   m_panelTintMixPct = 0;
    int   m_panelBorderPct = 100;
    int   m_panelGrainPct = 0;
    int   m_panelShadowPct = 0;

    // Portrait/rotated projection: layoutToFramebuffer() maps a logical rect
    // into the framebuffer; layoutClipToFramebuffer() is the axis-aligned
    // bounding box used for scissor rects.
    Rect layoutClipToFramebuffer(const Rect& logical) const;

    static inline std::string s_shaderBasePath = "romfs:/shaders/";
};

} // namespace nxui
