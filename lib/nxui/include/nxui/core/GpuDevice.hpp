#pragma once

#include <cstdint>
#include <cstring>
#include <vector>
#include <memory>

#ifdef NXUI_BACKEND_DEKO3D
#include <deko3d.hpp>
#include <switch.h>
#else
// SDL2 backend — forward declare what we need
struct SDL_Window;
struct SDL_Renderer;
struct SDL_Texture;
#include <switch.h>
#endif

namespace nxui {

#ifdef NXUI_BACKEND_DEKO3D
inline constexpr uint32_t kGpuAlign = DK_MEMBLOCK_ALIGNMENT;   // 0x1000

struct GpuPool {
    dk::UniqueMemBlock block;
    uint32_t size  = 0;
    uint32_t used  = 0;
    void*    cpuBase = nullptr;
    DkGpuAddr gpuBase = 0;

    bool create(dk::Device dev, uint32_t sz, uint32_t flags) {
        size = (sz + kGpuAlign - 1) & ~(kGpuAlign - 1);
        block = dk::MemBlockMaker{dev, size}.setFlags(flags).create();
        if (!block) {
            size = used = 0;
            cpuBase = nullptr;
            gpuBase = 0;
            return false;
        }
        // Only CPU-accessible pools have a CPU address. Cached and uncached
        // mappings both need the base pointer; image-only pools do not.
        if (flags & DkMemBlockFlags_CpuAccessMask)
            cpuBase = block.getCpuAddr();
        gpuBase = block.getGpuAddr();
        used = 0;
        return true;
    }

    uint32_t alloc(uint32_t bytes, uint32_t align = 256) {
        uint32_t off = (used + align - 1) & ~(align - 1);
        if (off + bytes > size) return UINT32_MAX;
        used = off + bytes;
        return off;
    }

    DkGpuAddr gpuAddr(uint32_t off = 0) const { return gpuBase + off; }
    void*     cpuAddr(uint32_t off = 0) const { return (uint8_t*)cpuBase + off; }

    void release() {
        block = nullptr;
        size = used = 0;
        cpuBase = nullptr;
        gpuBase = 0;
    }
};
#endif // NXUI_BACKEND_DEKO3D

class GpuDevice {
public:
    // Both handheld and docked present at the same native 1280x720 UI size.
    static constexpr int FB_WIDTH  = 1280;
    static constexpr int FB_HEIGHT = 720;
    // Blur/backdrop targets stay at half the UI resolution.
    static constexpr int OFFSCREEN_WIDTH  = FB_WIDTH / 2;
    static constexpr int OFFSCREEN_HEIGHT = FB_HEIGHT / 2;
    // Three swapchain images. With two, a frame that misses the deadline has
    // to wait for the next present and the whole UI drops 60 -> 30; a third
    // buffer absorbs a single late frame instead.
    static constexpr int NUM_FB    = 3;

    static constexpr int MAX_TEXTURES   = 2048;
    static constexpr int MAX_SAMPLERS   = 16;
    static constexpr int MAX_VERTICES   = 32768;
    static constexpr int VTX_BUF_SIZE   = MAX_VERTICES * 56;
    static constexpr int IDX_BUF_SIZE   = 256;
    static constexpr int VS_UBO_SIZE    = 256;
    static constexpr int FS_UBO_SIZE    = 256;
    static constexpr int FS_UBO_RING    = 512;
    static constexpr int CMD_BUF_SIZE   = 256 * 1024;
    static constexpr int CODE_POOL_SIZE = 256 * 1024;

    bool initialize();
    void shutdown();

    int  beginFrame();
    void endFrame();
    void waitIdle();

    /// Present every `interval` vblanks (1 = 60 Hz, 2 = a steady 30 Hz for an
    /// idle UI). Free when unchanged; kept across swapchain rebuilds.
    void setSwapInterval(uint32_t interval);

    /// Rebuild the deko3d swapchain after a console sleep. The vi layer's
    /// buffer queue goes stale across sleep and PresentQueue::acquireImage()
    /// blocks forever; dropping and re-creating the swapchain re-establishes it
    /// so the first frame after wake can be presented again.
    void recreateSwapchain();

    /// Close and re-open the default NWindow (same managed layer id), then
    /// rebuild the swapchain. Used once when a Frame Tap viewer connects so
    /// setPreallocatedBuffer / queueBuffer go through FT's vi mitm (registered
    /// ~30s after boot, after SwitchU's first window was already open).
    void remountDisplayForCaptureMitm();

    /// Copy the most recently presented framebuffer into tightly-packed RGBA8.
    /// When halfRes is true, downsamples to FB_WIDTH/2 x FB_HEIGHT/2 via the
    /// existing offscreen target. Must be called outside beginFrame/endFrame
    /// (e.g. from Activity::onAfterPresent).
    bool downloadFramebufferRgba(std::vector<uint8_t>& outRgba,
                                 int& outW, int& outH,
                                 bool halfRes = true);

    // Logical UI space. Every widget is laid out against 1280x720; the
    // renderer stretches that space to the framebuffer's presentation size.
    int  width()  const { return FB_WIDTH; }
    int  height() const { return FB_HEIGHT; }
    int  framebufferWidth()  const { return m_fbWidth; }
    int  framebufferHeight() const { return m_fbHeight; }
    // Physical pixels per logical UI pixel. Both modes present at 1.0.
    float displayScale() const {
        return static_cast<float>(m_fbWidth) / static_cast<float>(FB_WIDTH);
    }

#ifdef NXUI_BACKEND_DEKO3D
    // deko3d-specific accessors
    dk::Device   device()  const { return m_dev; }
    dk::Queue    queue()   const { return m_queue; }
    dk::CmdBuf  cmdBuf()  const { return m_cmdbuf[m_slot]; }
    int          slot()    const { return m_slot; }

    GpuPool& codePool()  { return m_codePool; }
    GpuPool& dataPool()  { return m_dataPool; }
    GpuPool& imagePool() { return m_imagePool; }

    DkGpuAddr imgDescGpuAddr()  const { return m_dataPool.gpuAddr(m_imgDescOff); }
    DkGpuAddr samDescGpuAddr()  const { return m_dataPool.gpuAddr(m_samDescOff); }
    void*     imgDescCpuAddr()  const { return m_dataPool.cpuAddr(m_imgDescOff); }
    void*     samDescCpuAddr()  const { return m_dataPool.cpuAddr(m_samDescOff); }

    DkGpuAddr vtxGpuAddr(int frame)   const { return m_dataPool.gpuAddr(m_vtxOff[frame]); }
    void*     vtxCpuAddr(int frame)   const { return m_dataPool.cpuAddr(m_vtxOff[frame]); }
    DkGpuAddr idxGpuAddr(int frame)   const { return m_dataPool.gpuAddr(m_idxOff[frame]); }
    void*     idxCpuAddr(int frame)   const { return m_dataPool.cpuAddr(m_idxOff[frame]); }
    DkGpuAddr vsUboGpuAddr(int frame) const { return m_dataPool.gpuAddr(m_vsUboOff[frame]); }
    void*     vsUboCpuAddr(int frame) const { return m_dataPool.cpuAddr(m_vsUboOff[frame]); }
    DkGpuAddr fsUboGpuAddr(int frame) const { return m_dataPool.gpuAddr(m_fsUboOff[frame]); }
    void*     fsUboCpuAddr(int frame) const { return m_dataPool.cpuAddr(m_fsUboOff[frame]); }
    DkGpuAddr nextFsUboGpuAddr(int frame) {
        const uint32_t index = m_fsUboRingPos[frame];
        m_fsUboRingPos[frame] = (index + 1u) % FS_UBO_RING;
        return m_dataPool.gpuAddr(m_fsUboOff[frame] + index * FS_UBO_SIZE);
    }
    void resetFsUboRing(int frame) { m_fsUboRingPos[frame] = 0; }

    struct ImageAlloc {
        dk::MemBlock block;
        uint32_t     offset = 0;
        bool valid() const { return (bool)block; }
    };

    ImageAlloc allocImageFromPool(uint32_t size, uint32_t alignment = 0);
    void resetImagePool();
    dk::UniqueMemBlock allocImageMemory(uint32_t size);
    void freeImageMemory(uint32_t size);
    // Hand image memory back without waiting for the GPU. It is released a few
    // frames later, once every frame that could still sample it has been
    // presented. Destroying a texture must never stall the queue.
    void retireImageMemory(dk::UniqueMemBlock block, uint32_t size);

    // The menu applet runs on a lean heap (272 MiB or less) so the Applet pool
    // keeps room for games and other applets. Keep the dynamic image cache well
    // below that process ceiling so CPU-side decodes, audio and Deko's fixed
    // framebuffer/offscreen pools retain comfortable headroom.
    static constexpr uint64_t kDefaultImageBudget = 48u * 1024u * 1024u;
    // Process free-memory cushion before accepting a new image alloc.
    // Default 2 MiB keeps SwitchU lush; the Frame Tap headroom handshake
    // raises it temporarily so concurrent sysmodules keep remount headroom.
    // The raised target must stay below typical free-after-reclaim or every
    // icon/menu/font alloc is refused and the shell goes empty (soak 2026-10-27).
    static constexpr uint64_t kDefaultAllocationHeadroom = 2ull * 1024ull * 1024ull;
    // After a Frame Tap headroom reclaim; clamped to free − UI reserve.
    static constexpr uint64_t kFrameTapReclaimAllocationHeadroom =
        16ull * 1024ull * 1024ull;
    uint64_t imageMemoryUsed() const { return m_imageMemUsed; }
    uint64_t imageMemoryBudget() const { return kDefaultImageBudget; }
    uint64_t imageMemoryAvailable() const {
        return m_imageMemUsed < kDefaultImageBudget
            ? kDefaultImageBudget - m_imageMemUsed : 0;
    }
    uint64_t allocationHeadroom() const { return m_allocationHeadroom; }
    void setAllocationHeadroom(uint64_t bytes) { m_allocationHeadroom = bytes; }


    using LogSink = void (*)(const char* message);
    static void setLogSink(LogSink sink) { s_logSink = sink; }
    static void logGpu(const char* fmt, ...);

    bool uploadTexture(dk::Image& dst, const void* pixels, uint32_t size, uint32_t width, uint32_t height);
    void beginTextureUploadBatch();
    void endTextureUploadBatch();
    void waitForTextureUploads();

    // Three targets share scene capture and blur ping-pong. Three more are
    // reserved for the soft background pattern and cycle with the swapchain,
    // so a previous frame's composite read can never race the next clear.
    static constexpr int NUM_OFFSCREEN = 6;
    dk::Image&       offscreenImage(int i)       { return m_offImages[i]; }
    const dk::Image& offscreenImage(int i) const { return m_offImages[i]; }
    bool offscreenReady() const { return m_offscreenReady; }

    dk::Image&       fbImage(int i)       { return m_fbImages[i]; }
    const dk::Image& fbImage(int i) const { return m_fbImages[i]; }
#else
    // SDL2-specific accessors
    SDL_Renderer* sdlRenderer() const { return m_sdlRenderer; }
    SDL_Window*   sdlWindow()   const { return m_sdlWindow; }
    int           slot()        const { return m_slot; }

    // Stubs for pool-based allocation (SDL2 uses SDL_CreateTexture directly)
    void resetImagePool() {}
    static constexpr int NUM_OFFSCREEN = 6;
    bool offscreenReady() const { return false; }
    uint64_t imageMemoryUsed() const { return 0; }
    uint64_t imageMemoryBudget() const { return UINT64_MAX; }
    uint64_t imageMemoryAvailable() const { return UINT64_MAX; }
    static constexpr uint64_t kDefaultAllocationHeadroom = 2ull * 1024ull * 1024ull;
    static constexpr uint64_t kFrameTapReclaimAllocationHeadroom =
        16ull * 1024ull * 1024ull;
    uint64_t allocationHeadroom() const { return kDefaultAllocationHeadroom; }
    void setAllocationHeadroom(uint64_t) {}
#endif

private:
    int  m_fbWidth = FB_WIDTH;
    int  m_fbHeight = FB_HEIGHT;
#ifdef NXUI_BACKEND_DEKO3D
    bool createFramebuffers();
    void createOffscreenTargets();
    bool rebuildSwapchain();
    void releaseImageMemoryBudget(uint32_t size);

    dk::UniqueDevice    m_dev;
    dk::UniqueQueue     m_queue;
    dk::UniqueCmdBuf    m_cmdbuf[NUM_FB];
    // One upload lane: a single 4 MiB staging block covers the largest upload
    // (1280x720 image). A second lane saved a microsecond-scale wait but cost
    // another 4 MiB of process memory for the whole session.
    static constexpr int NUM_UPLOAD_LANES = 1;
    dk::UniqueCmdBuf    m_uploadCmdbuf[NUM_UPLOAD_LANES];
    dk::UniqueSwapchain m_swapchain;
    // Present interval: 1 = every vsync, 2 = 30 Hz idle presents.
    uint32_t m_swapInterval = 1;

    GpuPool m_fbPool;
    GpuPool m_cmdPool[NUM_FB];
    GpuPool m_uploadCmdPool[NUM_UPLOAD_LANES];
    GpuPool m_codePool;
    GpuPool m_dataPool;
    GpuPool m_imagePool;
    GpuPool m_stagingPools[NUM_UPLOAD_LANES];

    dk::Image  m_fbImages[NUM_FB];
    dk::Image  m_offImages[NUM_OFFSCREEN];
    GpuPool    m_offPool;
    bool       m_offscreenReady = false;

    // Per-slot fences: signalled in endFrame, waited in beginFrame, so that
    // the CPU never overwrites command/vertex memory the GPU is still reading.
    dk::Fence  m_frameFences[NUM_FB];
    dk::Fence  m_uploadFences[NUM_UPLOAD_LANES];
    bool       m_uploadInFlight[NUM_UPLOAD_LANES] {};
    int        m_uploadCursor = 0;
    int        m_uploadBatchLane = 0;
    bool       m_uploadBatchActive = false;
    unsigned   m_uploadBatchCount = 0;
    void waitForTextureUploadLane(int lane);

    uint32_t m_vtxOff[NUM_FB] {};
    uint32_t m_idxOff[NUM_FB] {};
    uint32_t m_vsUboOff[NUM_FB] {};
    uint32_t m_fsUboOff[NUM_FB] {};
    uint32_t m_fsUboRingPos[NUM_FB] {};
    uint32_t m_imgDescOff = 0;
    uint32_t m_samDescOff = 0;

    uint64_t m_imageMemUsed = 0;
    uint64_t m_poolMemUsed  = 0;

    // Image memory handed back while a frame may still be sampling it.
    struct RetiredImage {
        dk::UniqueMemBlock block;
        uint32_t size = 0;
        int framesLeft = 0;
    };
    std::vector<RetiredImage> m_retiredImages;
    uint64_t m_allocationHeadroom = kDefaultAllocationHeadroom;
    static inline LogSink s_logSink = nullptr;

    static constexpr uint32_t kImageChunkSize = 2u * 1024u * 1024u;
    struct ImagePoolChunk {
        dk::UniqueMemBlock block;
        uint32_t size = 0;
        uint32_t used = 0;
    };
    std::vector<ImagePoolChunk> m_imageChunks;
#else
    SDL_Window*   m_sdlWindow   = nullptr;
    SDL_Renderer* m_sdlRenderer = nullptr;
#endif
    int m_slot = -1;
};

} // namespace nxui
