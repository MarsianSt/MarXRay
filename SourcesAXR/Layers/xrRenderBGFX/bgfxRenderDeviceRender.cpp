// BGFX Renderer - uses bgfx C API for C++17 compatibility
#include "stdafx.h"
#include "bgfxRenderDeviceRender.h"
#include "bgfxRenderInterface.h"
#include "bgfxImGuiRender.h"
#include "port\bgfxHDR.h"
#include "bgfx_capi.h"

#include <imgui.h>
#include <backends/imgui_impl_win32.h>

// ImGui initialization callback (called from bgfx thread)
static bool g_bImGuiInitialized = false;

// ---- bgfx C callback interface (screenshot support) ----
// Layout must match bgfx's generated bgfx_callback_vtbl_t / interface:
// vtbl pointer first, impl second; every function receives the interface
// pointer as its first argument.
namespace
{
    struct XrCallbackVtbl
    {
        void (*fatal)(void* impl, const char* filePath, uint16_t line, int code, const char* str);
        void (*traceVargs)(void* impl, const char* filePath, uint16_t line, const char* format, va_list argList);
        void (*profilerBegin)(void* impl, const char* name, uint32_t abgr, const char* filePath, uint16_t line);
        void (*profilerBeginLiteral)(void* impl, const char* name, uint32_t abgr, const char* filePath, uint16_t line);
        void (*profilerEnd)(void* impl);
        uint32_t (*cacheReadSize)(void* impl, uint64_t id);
        bool (*cacheRead)(void* impl, uint64_t id, void* data, uint32_t size);
        void (*cacheWrite)(void* impl, uint64_t id, const void* data, uint32_t size);
        void (*screenShot)(void* impl, const char* filePath, uint32_t width, uint32_t height, uint32_t pitch, int format, const void* data, uint32_t size, bool yflip);
        void (*captureBegin)(void* impl, uint32_t width, uint32_t height, uint32_t pitch, int format, bool yflip);
        void (*captureEnd)(void* impl);
        void (*captureFrame)(void* impl, const void* data, uint32_t size);
    };

    struct XrCallbackInterface
    {
        const XrCallbackVtbl* vtbl;
        void* impl;
    };

    void XrCbFatal(void*, const char*, uint16_t, int, const char* str)
    {
        LogError("[BGFX] bgfx fatal: %s", str ? str : "?");
    }
    void XrCbTraceVargs(void*, const char*, uint16_t, const char*, va_list) {}
    void XrCbProfilerBegin(void*, const char*, uint32_t, const char*, uint16_t) {}
    void XrCbProfilerBeginLiteral(void*, const char*, uint32_t, const char*, uint16_t) {}
    void XrCbProfilerEnd(void*) {}
    uint32_t XrCbCacheReadSize(void*, uint64_t) { return 0; }
    bool XrCbCacheRead(void*, uint64_t, void*, uint32_t) { return false; }
    void XrCbCacheWrite(void*, uint64_t, const void*, uint32_t) {}

    // PNG writer for the screenshot callback below. bgfx hands over a raw BGRA
    // frame, and this layer used to dump it as an uncompressed TGA; PNG is the
    // format the tooling reads. There is no zlib/libpng in the tree, so the
    // zlib stream is emitted as stored (uncompressed) deflate blocks - valid
    // input for any PNG reader, just larger than a real deflate would give.
    u32 XrCrc32(const u8* _data, u32 _size, u32 _crc)
    {
        static u32 s_table[256];
        static bool s_tableReady = false;
        if (!s_tableReady)
        {
            for (u32 n = 0; n < 256; ++n)
            {
                u32 c = n;
                for (u32 k = 0; k < 8; ++k)
                    c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
                s_table[n] = c;
            }
            s_tableReady = true;
        }
        for (u32 i = 0; i < _size; ++i)
            _crc = s_table[(_crc ^ _data[i]) & 0xFF] ^ (_crc >> 8);
        return _crc;
    }

    void XrPutBE32(xr_vector<u8>& _out, u32 _v)
    {
        _out.push_back((u8)(_v >> 24));
        _out.push_back((u8)(_v >> 16));
        _out.push_back((u8)(_v >> 8));
        _out.push_back((u8)_v);
    }

    void XrPutChunk(xr_vector<u8>& _out, const char* _type, const u8* _data, u32 _size)
    {
        XrPutBE32(_out, _size);
        const u32 crcStart = (u32)_out.size();
        for (u32 i = 0; i < 4; ++i)
            _out.push_back((u8)_type[i]);
        for (u32 i = 0; i < _size; ++i)
            _out.push_back(_data[i]);
        XrPutBE32(_out, XrCrc32(&_out[crcStart], _size + 4, 0xFFFFFFFFu) ^ 0xFFFFFFFFu);
    }

    void XrCbScreenShot(void*, const char* filePath, uint32_t width, uint32_t height, uint32_t pitch, int, const void* data, uint32_t size, bool yflip)
    {
        LogInfo("[BGFX] Screenshot cb '%s': %ux%u pitch=%u size=%u yflip=%d",
            filePath ? filePath : "?", width, height, pitch, size, yflip ? 1 : 0);
        if (!filePath || !data || width == 0 || height == 0)
            return;

        // The file name gets the extension here: the request passes a bare base
        // name (bgfxRenderInterface.h Screenshot), and everything lands in
        // $screenshots$.
        char name[128] = {};
        strncpy_s(name, filePath, _TRUNCATE);
        char* dot = strrchr(name, '.');
        if (dot)
            *dot = 0;
        xr_strcat(name, ".png");

        // Raw scanlines, PNG order: RGBA top-down. The callback frame is BGRA, and
        // yflip means row 0 is the BOTTOM of the image (that is why the old TGA
        // header set a bottom-left origin in exactly that case).
        xr_vector<u8> raw;
        raw.reserve((size_t)width * height * 4 + height);
        for (u32 y = 0; y < height; ++y)
        {
            const u32 srcRow = yflip ? (height - 1 - y) : y;
            const u8* src = (const u8*)data + (size_t)srcRow * pitch;
            raw.push_back(0);    // filter type 0 (None)
            for (u32 x = 0; x < width; ++x)
            {
                raw.push_back(src[x * 4 + 2]);
                raw.push_back(src[x * 4 + 1]);
                raw.push_back(src[x * 4 + 0]);
                raw.push_back(src[x * 4 + 3]);
            }
        }

        xr_vector<u8> idat;
        idat.push_back(0x78);
        idat.push_back(0x01);
        u32 offset = 0;
        while (offset < raw.size())
        {
            const u32 chunk = ((u32)raw.size() - offset) > 65535 ? 65535 : (u32)raw.size() - offset;
            const bool last = (offset + chunk) >= raw.size();
            idat.push_back(last ? 1 : 0);
            idat.push_back((u8)(chunk & 0xFF));
            idat.push_back((u8)(chunk >> 8));
            idat.push_back((u8)(~chunk & 0xFF));
            idat.push_back((u8)((~chunk >> 8) & 0xFF));
            for (u32 i = 0; i < chunk; ++i)
                idat.push_back(raw[offset + i]);
            offset += chunk;
        }
        u32 a = 1, b = 0;
        for (u32 i = 0; i < raw.size(); ++i)
        {
            a = (a + raw[i]) % 65521;
            b = (b + a) % 65521;
        }
        XrPutBE32(idat, (b << 16) | a);

        xr_vector<u8> png;
        static const u8 k_signature[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
        for (u32 i = 0; i < 8; ++i)
            png.push_back(k_signature[i]);
        u8 ihdr[13] = {};
        ihdr[0] = (u8)(width >> 24); ihdr[1] = (u8)(width >> 16);
        ihdr[2] = (u8)(width >> 8);  ihdr[3] = (u8)width;
        ihdr[4] = (u8)(height >> 24); ihdr[5] = (u8)(height >> 16);
        ihdr[6] = (u8)(height >> 8);  ihdr[7] = (u8)height;
        ihdr[8] = 8;    // bit depth
        ihdr[9] = 6;    // colour type RGBA
        XrPutChunk(png, "IHDR", ihdr, sizeof(ihdr));
        XrPutChunk(png, "IDAT", idat.data(), (u32)idat.size());
        XrPutChunk(png, "IEND", nullptr, 0);

        IWriter* fs = FS.w_open("$screenshots$", name);
        if (!fs)
        {
            LogError("[BGFX] Screenshot: cannot open $screenshots$/%s", name);
            return;
        }
        fs->w(png.data(), (u32)png.size());
        FS.w_close(fs);
        LogInfo("[BGFX] Screenshot saved: $screenshots$\\%s (%u bytes)", name, (u32)png.size());
    }
    void XrCbCaptureBegin(void*, uint32_t, uint32_t, uint32_t, int, bool) {}
    void XrCbCaptureEnd(void*) {}
    void XrCbCaptureFrame(void*, const void*, uint32_t) {}

    const XrCallbackVtbl s_xrCallbackVtbl = {
        &XrCbFatal,
        &XrCbTraceVargs,
        &XrCbProfilerBegin,
        &XrCbProfilerBeginLiteral,
        &XrCbProfilerEnd,
        &XrCbCacheReadSize,
        &XrCbCacheRead,
        &XrCbCacheWrite,
        &XrCbScreenShot,
        &XrCbCaptureBegin,
        &XrCbCaptureEnd,
        &XrCbCaptureFrame,
    };
    XrCallbackInterface s_xrCallback = { &s_xrCallbackVtbl, nullptr };
}

// View map: 0 = HDR scene, 1 = intro video, 2 = combine, 3 = HUD, 4 = game UI, 5 = ImGui, 6 = scene FX.

bgfxRenderDeviceRender::bgfxRenderDeviceRender()
    : m_bInitialized(false)
    , m_hWnd(nullptr)
    , m_width(0)
    , m_height(0)
    , m_fGamma(1.0f)
    , m_fBrightness(1.0f)
    , m_fContrast(1.0f)
    , m_bForceGPU_REF(FALSE)
    , m_deviceState(dsOK)
{
}

bgfxRenderDeviceRender::~bgfxRenderDeviceRender()
{
    ShutdownBGFX();
}

void bgfxRenderDeviceRender::Copy(IRenderDeviceRender &_in)
{
    *this = *(bgfxRenderDeviceRender*)&_in;
}

void bgfxRenderDeviceRender::setGamma(float fGamma)
{
    m_fGamma = fGamma;
}

void bgfxRenderDeviceRender::setBrightness(float fGamma)
{
    m_fBrightness = fGamma;
}

void bgfxRenderDeviceRender::setContrast(float fGamma)
{
    m_fContrast = fGamma;
}

void bgfxRenderDeviceRender::updateGamma()
{
}

void bgfxRenderDeviceRender::OnDeviceDestroy(BOOL bKeepTextures)
{
    if (m_bInitialized)
        bgfxHDR::DestroyHDRTarget();
}

void bgfxRenderDeviceRender::ValidateHW()
{
}

void bgfxRenderDeviceRender::DestroyHW()
{
    ShutdownBGFX();
}

void bgfxRenderDeviceRender::Reset(HWND hWnd, u32 &dwWidth, u32 &dwHeight, float &fWidth_2, float &fHeight_2)
{
    if (m_bInitialized)
    {
        bgfxHDR::DestroyHDRTarget();
        bgfx_reset(dwWidth, dwHeight, BGFX_RESET_NONE, BGFX_TEXTURE_FORMAT_COUNT);
    }
    m_width = dwWidth;
    m_height = dwHeight;

    RECT rc;
    if (GetClientRect(m_hWnd, &rc) && rc.right > 0 && rc.bottom > 0)
    {
        m_width = rc.right;
        m_height = rc.bottom;
    }

    g_bgfxRenderTarget.m_width = m_width;
    g_bgfxRenderTarget.m_height = m_height;

    if (m_bInitialized)
        bgfxHDR::CreateHDRTarget((uint16_t)m_width, (uint16_t)m_height);

    // Write the actual size back to the engine (out-params)
    dwWidth = m_width;
    dwHeight = m_height;
    fWidth_2 = float(dwWidth / 2);
    fHeight_2 = float(dwHeight / 2);
}

void bgfxRenderDeviceRender::SetupStates()
{
}

void bgfxRenderDeviceRender::OnDeviceCreate(LPCSTR shName)
{
}

void bgfxRenderDeviceRender::Create(HWND hWnd, u32 &dwWidth, u32 &dwHeight, float &fWidth_2, float &fHeight_2, bool)
{
    LogInfo("[BGFX] Create(%p, %u, %u)", (void*)hWnd, dwWidth, dwHeight);
    m_hWnd = hWnd;
    m_width = dwWidth;
    m_height = dwHeight;
    fWidth_2 = float(dwWidth / 2);
    fHeight_2 = float(dwHeight / 2);

    // Get actual window size (Create may be called before the window has its final size)
    RECT rc;
    if (GetClientRect(hWnd, &rc) && rc.right > 0 && rc.bottom > 0)
    {
        m_width = rc.right;
        m_height = rc.bottom;
    }

    g_bgfxRenderTarget.m_width = m_width;
    g_bgfxRenderTarget.m_height = m_height;

    // Write the actual size back to the engine (out-params): the engine's
    // Device.dwWidth/dwHeight drive UI scaling and font variant selection.
    dwWidth = m_width;
    dwHeight = m_height;
    fWidth_2 = float(dwWidth / 2);
    fHeight_2 = float(dwHeight / 2);

    // Use the actual window size (m_width/m_height), not the incoming
    // dwWidth/dwHeight which are still 0 at Create time before the window
    // has its final size. Passing 0x0 makes bgfx create a 0x0 swap chain
    // and nothing visible ever renders.
    InitBGFX(hWnd, m_width, m_height);

    // Initialize ImGui if not already done
    if (!g_bImGuiInitialized)
    {
        LogInfo("[BGFX] Initializing ImGui");
        ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        (void)io;
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        ImGui::StyleColorsDark();

        ImGui_ImplWin32_Init(hWnd);

        g_bImGuiInitialized = true;
        LogInfo("[BGFX] ImGui initialized");
    }

    bgfxImguiInit();

    LogInfo("[BGFX] Create complete");
}

void bgfxRenderDeviceRender::SetupGPU(BOOL bForceGPU_SW, BOOL bForceGPU_NonPure, BOOL bForceGPU_REF)
{
    m_bForceGPU_REF = bForceGPU_REF;
}

void bgfxRenderDeviceRender::overdrawBegin()
{
}

void bgfxRenderDeviceRender::overdrawEnd()
{
}

void bgfxRenderDeviceRender::DeferredLoad(BOOL E)
{
}

void bgfxRenderDeviceRender::ResourcesDeferredUpload()
{
}

void bgfxRenderDeviceRender::ResourcesGetMemoryUsage(u32& m_base, u32& c_base, u32& m_lmaps, u32& c_lmaps)
{
    m_base = 0;
    c_base = 0;
    m_lmaps = 0;
    c_lmaps = 0;
}

void bgfxRenderDeviceRender::ResourcesDestroyNecessaryTextures()
{
}

void bgfxRenderDeviceRender::ResourcesStoreNecessaryTextures()
{
}

void bgfxRenderDeviceRender::ResourcesDumpMemoryUsage()
{
}

void bgfxRenderDeviceRender::RenderPrefetchUITextures()
{
}

bool bgfxRenderDeviceRender::HWSupportsShaderYUV2RGB()
{
    return false;
}

IRenderDeviceRender::DeviceState bgfxRenderDeviceRender::GetDeviceState()
{
    return m_deviceState;
}

BOOL bgfxRenderDeviceRender::GetForceGPU_REF()
{
    return m_bForceGPU_REF;
}

u32 bgfxRenderDeviceRender::GetCacheStatPolys()
{
    return 0;
}

void bgfxRenderDeviceRender::Begin()
{
    if (!m_bInitialized)
        return;

    const bool hdrReady = bgfxHDR::RecreateOnResize((uint16_t)m_width, (uint16_t)m_height) && bgfxHDR::BindScene();
    if (!hdrReady)
    {
        LogError("[BGFX] HDR scene target unavailable; using direct backbuffer");
        bgfx_set_view_frame_buffer(bgfxHDR::kSceneView, BGFX_INVALID_HANDLE);
        bgfx_set_view_frame_buffer(bgfxHDR::kSceneFxView, BGFX_INVALID_HANDLE);
        bgfx_set_view_rect(bgfxHDR::kSceneView, 0, 0, (uint16_t)m_width, (uint16_t)m_height);
        bgfx_set_view_clear(bgfxHDR::kSceneView, BGFX_CLEAR_COLOR | BGFX_CLEAR_DEPTH, 0x000000ff, 1.0f, 0);
        bgfx_set_view_mode(bgfxHDR::kSceneView, BGFX_VIEW_MODE_SEQUENTIAL);
        bgfx_touch(bgfxHDR::kSceneView);
        bgfx_set_view_rect(bgfxHDR::kSceneFxView, 0, 0, (uint16_t)m_width, (uint16_t)m_height);
        bgfx_set_view_mode(bgfxHDR::kSceneFxView, BGFX_VIEW_MODE_SEQUENTIAL);
        bgfx_touch(bgfxHDR::kSceneFxView);
    }

    // Intro video / second-viewport playback. The view always exists in the
    // order; bgfxUISequenceVideoItem::Render submits into it only while an intro
    // clip is playing, and an empty view draws nothing.
    bgfx_set_view_frame_buffer(bgfxHDR::kIntroView, BGFX_INVALID_HANDLE);
    bgfx_set_view_rect(bgfxHDR::kIntroView, 0, 0, (uint16_t)m_width, (uint16_t)m_height);
    bgfx_set_view_clear(bgfxHDR::kIntroView, BGFX_CLEAR_NONE, 0, 1.0f, 0);
    bgfx_set_view_mode(bgfxHDR::kIntroView, BGFX_VIEW_MODE_SEQUENTIAL);
    bgfx_touch(bgfxHDR::kIntroView);

    bgfx_set_view_frame_buffer(bgfxHDR::kCombineView, BGFX_INVALID_HANDLE);
    bgfx_set_view_rect(bgfxHDR::kCombineView, 0, 0, (uint16_t)m_width, (uint16_t)m_height);
    bgfx_set_view_clear(bgfxHDR::kCombineView, BGFX_CLEAR_NONE, 0, 1.0f, 0);
    bgfx_set_view_mode(bgfxHDR::kCombineView, BGFX_VIEW_MODE_SEQUENTIAL);
    bgfx_touch(bgfxHDR::kCombineView);

    // combine_2_naa: the later reference combine pass. Bound here for the same
    // reason kCombineView is - bgfx drops the submits of a view that was never given
    // a framebuffer - and rebound to its real target by bgfxHDR::CombinePass2.
    bgfx_set_view_frame_buffer(bgfxHDR::kCombine2View, BGFX_INVALID_HANDLE);
    bgfx_set_view_rect(bgfxHDR::kCombine2View, 0, 0, (uint16_t)m_width, (uint16_t)m_height);
    bgfx_set_view_clear(bgfxHDR::kCombine2View, BGFX_CLEAR_NONE, 0, 1.0f, 0);
    bgfx_set_view_mode(bgfxHDR::kCombine2View, BGFX_VIEW_MODE_SEQUENTIAL);
    bgfx_touch(bgfxHDR::kCombine2View);

    // 2D UI: the default target of bgfxUISubmitView(). The video item switches that
    // to the intro view while a clip plays (bgfxUISequenceVideoItem.cpp), which is
    // why both views are bound here rather than at their submit sites.
    bgfx_set_view_frame_buffer(bgfxHDR::kHudView, BGFX_INVALID_HANDLE);
    bgfx_set_view_frame_buffer(bgfxHDR::kUiView, BGFX_INVALID_HANDLE);
    bgfx_set_view_rect(bgfxHDR::kUiView, 0, 0, (uint16_t)m_width, (uint16_t)m_height);
    bgfx_set_view_clear(bgfxHDR::kUiView, BGFX_CLEAR_NONE, 0, 1.0f, 0);
    bgfx_set_view_mode(bgfxHDR::kUiView, BGFX_VIEW_MODE_SEQUENTIAL);
    bgfx_touch(bgfxHDR::kUiView);

    // Screen-space ambient occlusion. The view always exists in the order so the
    // pass order stays stable; bgfxHDR::SSAOPass rebinds it to the half-res
    // occlusion target and submits only when that target, the jitter texture and
    // its program are available, otherwise the resolve samples the neutral 1.0.
    bgfx_set_view_frame_buffer(bgfxHDR::kSsaoView, BGFX_INVALID_HANDLE);
    bgfx_set_view_rect(bgfxHDR::kSsaoView, 0, 0, (uint16_t)(m_width / 2), (uint16_t)(m_height / 2));
    bgfx_set_view_clear(bgfxHDR::kSsaoView, BGFX_CLEAR_NONE, 0, 1.0f, 0);
    bgfx_set_view_mode(bgfxHDR::kSsaoView, BGFX_VIEW_MODE_SEQUENTIAL);
    bgfx_touch(bgfxHDR::kSsaoView);

    // Lighting resolve. The view always exists in the order so the pass order
    // stays stable; bgfxHDR::ResolvePass rebinds it to the lit target and submits
    // only when that target and its program are available, otherwise the view
    // draws nothing and the post chain falls back to the unlit attachment 0.
    bgfx_set_view_frame_buffer(bgfxHDR::kResolveView, BGFX_INVALID_HANDLE);
    bgfx_set_view_rect(bgfxHDR::kResolveView, 0, 0, (uint16_t)m_width, (uint16_t)m_height);
    bgfx_set_view_clear(bgfxHDR::kResolveView, BGFX_CLEAR_NONE, 0, 1.0f, 0);
    bgfx_set_view_mode(bgfxHDR::kResolveView, BGFX_VIEW_MODE_SEQUENTIAL);
    bgfx_touch(bgfxHDR::kResolveView);

    // Rain (AXR render_rain, r4_R_render.cpp:505). It draws rain and
    // thunderbolts, and the reference renders it forward with blending off
    // (dx10RainBlender.cpp:13) straight into rt_Generic_0
    // (r4_rendertarget_draw_rain.cpp), i.e. it is NOT deferred G-buffer
    // geometry. The streak pass is LDR forward: RenderLast runs inside
    // phase_combine between combine_1 and render_forward
    // (r4_rendertarget_phase_combine.cpp:365 before :386) into rt_Generic_0
    // with the scene depth attached (:358), so the view sits between
    // kCombineView and kForwardView and draws into GetForwardFrameBuffer().
    // The view always exists in the order; the pass rebinds it to the forward
    // target and submits only when that target is available.
    bgfx_set_view_frame_buffer(bgfxHDR::kRainView, BGFX_INVALID_HANDLE);
    bgfx_set_view_rect(bgfxHDR::kRainView, 0, 0, (uint16_t)m_width, (uint16_t)m_height);
    bgfx_set_view_clear(bgfxHDR::kRainView, BGFX_CLEAR_NONE, 0, 1.0f, 0);
    bgfx_set_view_mode(bgfxHDR::kRainView, BGFX_VIEW_MODE_SEQUENTIAL);
    bgfx_touch(bgfxHDR::kRainView);

    // Distortion mask (AXR rt_Generic_1, r4_rendertarget.cpp:490). The view
    // always exists in the order so the pass order stays stable;
    // bgfxHDR::DistortPass rebinds it to the mask target with the neutral
    // 127,127,0,127 clear and bgfxParticles::RenderDistortPass submits the
    // mask quads into it, both only when the target is available - otherwise
    // an empty view draws nothing. It sits between the last bloom gaussian
    // and the combine, so the mask is filled before the combine reads it
    // (collapsed 1:1: the reference fills it at
    // r4_rendertarget_phase_combine.cpp:411-437 and reads it in combine_2 at
    // :557-657, which this port folds into combine_ps.sc).
    bgfx_set_view_frame_buffer(bgfxHDR::kDistortView, BGFX_INVALID_HANDLE);
    bgfx_set_view_rect(bgfxHDR::kDistortView, 0, 0, (uint16_t)m_width, (uint16_t)m_height);
    bgfx_set_view_clear(bgfxHDR::kDistortView, BGFX_CLEAR_NONE, 0, 1.0f, 0);
    bgfx_set_view_mode(bgfxHDR::kDistortView, BGFX_VIEW_MODE_SEQUENTIAL);
    bgfx_touch(bgfxHDR::kDistortView);

    // Wallmarks (AXR CRenderTarget::phase_wallmarks,
    // r4_rendertarget_phase_combine.cpp:791-804). The view always exists in the
    // order; bgfxWallMarks::Render rebinds it to the albedo+depth target and
    // submits only when that target is available, otherwise an empty view draws
    // nothing. It sits after the scene FX view - the last G-buffer writer - and
    // before SSAO, matching r4_R_render.cpp:464 where the phase runs after the
    // level/lods/Detail passes and before the lighting accumulations.
    bgfx_set_view_frame_buffer(bgfxHDR::kWallmarkView, BGFX_INVALID_HANDLE);
    bgfx_set_view_rect(bgfxHDR::kWallmarkView, 0, 0, (uint16_t)m_width, (uint16_t)m_height);
    bgfx_set_view_clear(bgfxHDR::kWallmarkView, BGFX_CLEAR_NONE, 0, 1.0f, 0);
    bgfx_set_view_mode(bgfxHDR::kWallmarkView, BGFX_VIEW_MODE_SEQUENTIAL);
    bgfx_touch(bgfxHDR::kWallmarkView);

    // Sky and clouds (AXR skybox_2t.ps / clouds.ps, drawn by
    // CEnvDescriptorMixerRender into rt_Generic_0 / rt_Generic_1 at
    // r4_rendertarget_phase_combine.cpp:143-145, :166, :170 with CULL_NONE and no
    // stencil). The target is therefore the split-HDR pair plus the scene depth -
    // GetSkyFrameBuffer(), the twin of u_setrt(rt_Generic_0, rt_Generic_1, 0,
    // HW.pBaseZB) at :145 - and the view clears it to {0,0,0,0} first, which is
    // the reference's own ClearRenderTargetView pair at :143-144. combine_1 then
    // blends over this content with the reference's stencil mask and
    // D3DBLEND_INVSRCALPHA / D3DBLEND_SRCALPHA pair (blender_combine.cpp:16-18),
    // so the sky survives at the pixels no G-buffer writer covered.
    //
    // This view has to be bound once per frame, like every other one in the order:
    // bgfx drops the submits of a view that was never given a framebuffer, which is
    // what made the sky black - the cube, the clouds and the program were all
    // loaded and the sky was simply never rasterized.
    bgfx_set_view_frame_buffer(bgfxHDR::kSkyView, bgfxHDR::GetSkyFrameBuffer());
    bgfx_set_view_rect(bgfxHDR::kSkyView, 0, 0, (uint16_t)m_width, (uint16_t)m_height);
    // BGFX_CLEAR_COLOR only: :143-144 clears the two colour render targets and
    // leaves HW.pBaseZB (and its stencil plane, the accumulator's ">= 1" mask) alone.
    bgfx_set_view_clear(bgfxHDR::kSkyView, BGFX_CLEAR_COLOR, 0x00000000, 1.0f, 0);
    bgfx_set_view_mode(bgfxHDR::kSkyView, BGFX_VIEW_MODE_SEQUENTIAL);
    bgfx_touch(bgfxHDR::kSkyView);

    // SMAA (AXR blender_smaa + rendertarget_phase_smaa.cpp): edge -> weights ->
    // resolve. Views always exist in the order; bgfxHDR::SMAAPass submits into
    // them only when its targets/programs/textures are ready, otherwise the
    // combine presents to the backbuffer directly and empty views draw nothing.
    bgfx_set_view_frame_buffer(bgfxHDR::kSmaaEdgeView, BGFX_INVALID_HANDLE);
    bgfx_set_view_rect(bgfxHDR::kSmaaEdgeView, 0, 0, (uint16_t)m_width, (uint16_t)m_height);
    bgfx_set_view_clear(bgfxHDR::kSmaaEdgeView, BGFX_CLEAR_NONE, 0, 1.0f, 0);
    bgfx_set_view_mode(bgfxHDR::kSmaaEdgeView, BGFX_VIEW_MODE_SEQUENTIAL);
    bgfx_touch(bgfxHDR::kSmaaEdgeView);
    bgfx_set_view_frame_buffer(bgfxHDR::kSmaaBlendView, BGFX_INVALID_HANDLE);
    bgfx_set_view_rect(bgfxHDR::kSmaaBlendView, 0, 0, (uint16_t)m_width, (uint16_t)m_height);
    bgfx_set_view_clear(bgfxHDR::kSmaaBlendView, BGFX_CLEAR_NONE, 0, 1.0f, 0);
    bgfx_set_view_mode(bgfxHDR::kSmaaBlendView, BGFX_VIEW_MODE_SEQUENTIAL);
    bgfx_touch(bgfxHDR::kSmaaBlendView);
    bgfx_set_view_frame_buffer(bgfxHDR::kSmaaResolveView, BGFX_INVALID_HANDLE);
    bgfx_set_view_rect(bgfxHDR::kSmaaResolveView, 0, 0, (uint16_t)m_width, (uint16_t)m_height);
    bgfx_set_view_clear(bgfxHDR::kSmaaResolveView, BGFX_CLEAR_NONE, 0, 1.0f, 0);
    bgfx_set_view_mode(bgfxHDR::kSmaaResolveView, BGFX_VIEW_MODE_SEQUENTIAL);
    bgfx_touch(bgfxHDR::kSmaaResolveView);

    // Forward rendering (AXR r4_rendertarget_phase_combine.cpp:374-388,
    // RImplementation.render_forward() at :386): the geometry that cannot be
    // deferred. The view always exists in the order so the pass order stays
    // stable. It is bound here to GetForwardFrameBuffer() - s_smaaInput +
    // s_hdrDepth, the port's twin of the reference's rt_Generic_0 + HW.pBaseZB
    // pair (r4_rendertarget_phase_combine.cpp:358/:374-388) - because
    // bgfxSubmitSkinnedVisual submits forward models into it (port/
    // bgfxRenderCompat.cpp bgfxSkinDrawMesh). Nothing else rebinds it, so the
    // mixed/additive particle pass inherits this same target.
    bgfx_set_view_frame_buffer(bgfxHDR::kForwardView, bgfxHDR::GetForwardFrameBuffer());
    bgfx_set_view_rect(bgfxHDR::kForwardView, 0, 0, (uint16_t)m_width, (uint16_t)m_height);
    bgfx_set_view_clear(bgfxHDR::kForwardView, BGFX_CLEAR_NONE, 0, 1.0f, 0);
    bgfx_set_view_mode(bgfxHDR::kForwardView, BGFX_VIEW_MODE_SEQUENTIAL);
    bgfx_touch(bgfxHDR::kForwardView);

    // Screen-space sunshafts (AXR CRenderTarget::phase_sunshafts). The views
    // always exist in the order so the pass order stays stable;
    // bgfxHDR::SunshaftsPass rebinds them to the ping-pong / output targets and
    // submits only under the reference gate (no menu PP, ps_r_sun_shafts > 0,
    // screen-space or combine mode), otherwise empty views draw nothing. They
    // sit after the forward view and before the SMAA edge view, matching
    // r4_rendertarget_phase_combine.cpp:448-452. One view per target, because
    // the reference rebinds per draw and bgfx binds per view.
    const bgfx_view_id_t sunshaftsViews[] =
    {
        bgfxHDR::kSunshaftsView, bgfxHDR::kSunshaftsBlurAView,
        bgfxHDR::kSunshaftsBlurBView, bgfxHDR::kSunshaftsFinalView,
    };
    for (const bgfx_view_id_t view : sunshaftsViews)
    {
        bgfx_set_view_frame_buffer(view, BGFX_INVALID_HANDLE);
        bgfx_set_view_rect(view, 0, 0, (uint16_t)m_width, (uint16_t)m_height);
        bgfx_set_view_clear(view, BGFX_CLEAR_NONE, 0, 1.0f, 0);
        bgfx_set_view_mode(view, BGFX_VIEW_MODE_SEQUENTIAL);
        bgfx_touch(view);
    }

    // Volumetric combine placeholder (AXR r4_rendertarget_phase_combine.cpp:390-393).
    // In the order only so every id in [0, count) appears exactly once; draws nothing.
    bgfx_set_view_frame_buffer(bgfxHDR::kReservedVolumetricView, BGFX_INVALID_HANDLE);
    bgfx_set_view_rect(bgfxHDR::kReservedVolumetricView, 0, 0, (uint16_t)m_width, (uint16_t)m_height);
    bgfx_set_view_clear(bgfxHDR::kReservedVolumetricView, BGFX_CLEAR_NONE, 0, 1.0f, 0);
    bgfx_set_view_mode(bgfxHDR::kReservedVolumetricView, BGFX_VIEW_MODE_SEQUENTIAL);
    bgfx_touch(bgfxHDR::kReservedVolumetricView);

    // Volumetric sun-shaft accumulation (AXR CRenderTarget::accum_direct_volumetric,
    // r4_rendertarget_accum_direct.cpp:1074-1216, target rt_Generic_2). Same shape as
    // the slot above: the view always exists so the pass order stays stable, and
    // bgfxHDR::VolumetricSunPass rebinds it to the volumetric target and submits only
    // under the reference gate, otherwise the empty view draws nothing. It sits right
    // after kAccumView because that is where the reference makes the draw:
    // accum_direct_blend (r4_R_render.cpp:520) runs after the sun cascade and before
    // render_lights (:557).
    bgfx_set_view_frame_buffer(bgfxHDR::kVolumetricAccumView, BGFX_INVALID_HANDLE);
    bgfx_set_view_rect(bgfxHDR::kVolumetricAccumView, 0, 0, (uint16_t)m_width, (uint16_t)m_height);
    bgfx_set_view_clear(bgfxHDR::kVolumetricAccumView, BGFX_CLEAR_NONE, 0, 1.0f, 0);
    bgfx_set_view_mode(bgfxHDR::kVolumetricAccumView, BGFX_VIEW_MODE_SEQUENTIAL);
    bgfx_touch(bgfxHDR::kVolumetricAccumView);

    // DOF (AXR CRenderTarget::phase_dof, xrRender/rendertarget_phase_dof.cpp:3-77).
    // The reserved id 28 is now the real one: bgfxHDR::DofPass rebinds it to rt_dof
    // and submits only under the reference gate (R4FLAG_SSS_ADDON and R2FLAG_DOF,
    // r4_rendertarget_phase_combine.cpp:489 / :508-509), so the view stays in the
    // order either way and draws nothing when gated off. It sits after the FXAA slot
    // and before the rain drops, which is the reference's position in the SSS block.
    bgfx_set_view_frame_buffer(bgfxHDR::kDofView, BGFX_INVALID_HANDLE);
    bgfx_set_view_rect(bgfxHDR::kDofView, 0, 0, (uint16_t)m_width, (uint16_t)m_height);
    bgfx_set_view_clear(bgfxHDR::kDofView, BGFX_CLEAR_NONE, 0, 1.0f, 0);
    bgfx_set_view_mode(bgfxHDR::kDofView, BGFX_VIEW_MODE_SEQUENTIAL);
    bgfx_touch(bgfxHDR::kDofView);

    // SSFX indirect light (AXR CRenderTarget::phase_ssfx_il) and its rt_ssfx_prevPos
    // refresh, plus the Anomaly bloom (CRenderTarget::phase_ssfx_bloom). One view
    // per DRAW, not per target: the IL blur ping-pong and the bloom's 13 targets
    // interleave, and bgfx flushes a view as one unit, so two draws sharing a target
    // have to sit in different order[] slots to keep the reference's pass order.
    // Every view stays bound here so the order table holds each id exactly once;
    // the passes rebind them to their real targets and submit only under their
    // reference gates.
    const bgfx_view_id_t ssfxViews[] =
    {
        bgfxHDR::kSsfxIlView, bgfxHDR::kSsfxIlBlur1View, bgfxHDR::kSsfxIlBlur2View,
        bgfxHDR::kSsfxIlBlur3View, bgfxHDR::kSsfxIlBlur4View, bgfxHDR::kSsfxPrevPosView,
        bgfxHDR::kSsfxBloomBuildView, bgfxHDR::kSsfxBloomLensView,
        bgfxHDR::kSsfxBloomLensBlurAView, bgfxHDR::kSsfxBloomLensBlurBView,
        bgfxHDR::kSsfxBloomDown2View, bgfxHDR::kSsfxBloomDown4View,
        bgfxHDR::kSsfxBloomDown8View, bgfxHDR::kSsfxBloomDown16View,
        bgfxHDR::kSsfxBloomDown32View, bgfxHDR::kSsfxBloomDown64View,
        bgfxHDR::kSsfxBloomUp32View, bgfxHDR::kSsfxBloomUp16View,
        bgfxHDR::kSsfxBloomUp8View, bgfxHDR::kSsfxBloomUp4View,
        bgfxHDR::kSsfxBloomUp2View, bgfxHDR::kSsfxBloomCombineView,
    };
    for (const bgfx_view_id_t view : ssfxViews)
    {
        bgfx_set_view_frame_buffer(view, BGFX_INVALID_HANDLE);
        bgfx_set_view_rect(view, 0, 0, (uint16_t)m_width, (uint16_t)m_height);
        bgfx_set_view_clear(view, BGFX_CLEAR_NONE, 0, 1.0f, 0);
        bgfx_set_view_mode(view, BGFX_VIEW_MODE_SEQUENTIAL);
        bgfx_touch(view);
    }

    // Screen-space rain drops on the HUD glass (AXR PhaseRainDrops). The view
    // always exists in the order so the pass order stays stable;
    // bgfxHDR::RainDropsPass rebinds it to the drops target and submits only
    // when the eased rain factor is above zero, otherwise an empty view draws
    // nothing. It sits after the reserved volumetric slot and before the SMAA
    // edge view: the drops refract the finished combine LDR ahead of SMAA (see
    // the ORDER NOTE on RainDropsPass in port/bgfxHDR.h).
    bgfx_set_view_frame_buffer(bgfxHDR::kRainDropsView, BGFX_INVALID_HANDLE);
    bgfx_set_view_rect(bgfxHDR::kRainDropsView, 0, 0, (uint16_t)m_width, (uint16_t)m_height);
    bgfx_set_view_clear(bgfxHDR::kRainDropsView, BGFX_CLEAR_NONE, 0, 1.0f, 0);
    bgfx_set_view_mode(bgfxHDR::kRainDropsView, BGFX_VIEW_MODE_SEQUENTIAL);
    bgfx_touch(bgfxHDR::kRainDropsView);

    // Flagged post block (AXR r4_rendertarget_phase_combine.cpp:478-541): the
    // vignette, film grain, Anomaly LUT and chromatic aberration passes. One view
    // per effect, always in the order so the pass order stays stable;
    // bgfxHDR::FlaggedPostPass rebinds each to its own ping-pong target and
    // submits only the passes whose R4 flag is set. The order matches the
    // reference chain exactly: vignette -> film grain -> LUT -> chromatic, all
    // reading and rewriting rt_Generic_0, and the block sits after the rain drops
    // and ahead of SMAA (the reference runs it at :478-541 vs SMAA :470-475 and
    // rain drops :548 - the port's rain drops already sits ahead of SMAA, see the
    // ORDER NOTE on RainDropsPass in port/bgfxHDR.h).
    bgfx_set_view_frame_buffer(bgfxHDR::kVignetteView, BGFX_INVALID_HANDLE);
    bgfx_set_view_rect(bgfxHDR::kVignetteView, 0, 0, (uint16_t)m_width, (uint16_t)m_height);
    bgfx_set_view_clear(bgfxHDR::kVignetteView, BGFX_CLEAR_NONE, 0, 1.0f, 0);
    bgfx_set_view_mode(bgfxHDR::kVignetteView, BGFX_VIEW_MODE_SEQUENTIAL);
    bgfx_touch(bgfxHDR::kVignetteView);

    bgfx_set_view_frame_buffer(bgfxHDR::kFilmGrainView, BGFX_INVALID_HANDLE);
    bgfx_set_view_rect(bgfxHDR::kFilmGrainView, 0, 0, (uint16_t)m_width, (uint16_t)m_height);
    bgfx_set_view_clear(bgfxHDR::kFilmGrainView, BGFX_CLEAR_NONE, 0, 1.0f, 0);
    bgfx_set_view_mode(bgfxHDR::kFilmGrainView, BGFX_VIEW_MODE_SEQUENTIAL);
    bgfx_touch(bgfxHDR::kFilmGrainView);

    bgfx_set_view_frame_buffer(bgfxHDR::kLutView, BGFX_INVALID_HANDLE);
    bgfx_set_view_rect(bgfxHDR::kLutView, 0, 0, (uint16_t)m_width, (uint16_t)m_height);
    bgfx_set_view_clear(bgfxHDR::kLutView, BGFX_CLEAR_NONE, 0, 1.0f, 0);
    bgfx_set_view_mode(bgfxHDR::kLutView, BGFX_VIEW_MODE_SEQUENTIAL);
    bgfx_touch(bgfxHDR::kLutView);

    bgfx_set_view_frame_buffer(bgfxHDR::kChromaticView, BGFX_INVALID_HANDLE);
    bgfx_set_view_rect(bgfxHDR::kChromaticView, 0, 0, (uint16_t)m_width, (uint16_t)m_height);
    bgfx_set_view_clear(bgfxHDR::kChromaticView, BGFX_CLEAR_NONE, 0, 1.0f, 0);
    bgfx_set_view_mode(bgfxHDR::kChromaticView, BGFX_VIEW_MODE_SEQUENTIAL);
    bgfx_touch(bgfxHDR::kChromaticView);

    // LDR post-process (AXR CRenderTarget::phase_pp). The view always exists
    // in the order so the pass order stays stable; bgfxHDR::PpPass rebinds it
    // to the backbuffer and submits the s_color quad always (PP_Complex is
    // TRUE by the HOLGER-HACK). It sits after the SMAA resolve view and
    // before the G-buffer inspector: the backbuffer present lands here now.
    bgfx_set_view_frame_buffer(bgfxHDR::kPpView, BGFX_INVALID_HANDLE);
    bgfx_set_view_rect(bgfxHDR::kPpView, 0, 0, (uint16_t)m_width, (uint16_t)m_height);
    bgfx_set_view_clear(bgfxHDR::kPpView, BGFX_CLEAR_NONE, 0, 1.0f, 0);
    bgfx_set_view_mode(bgfxHDR::kPpView, BGFX_VIEW_MODE_SEQUENTIAL);
    bgfx_touch(bgfxHDR::kPpView);

    // Spot shadow-map atlas (AXR r2_R_lights.cpp:118-180). Always in the order
    // so the pass order stays stable; SpotSmapBegin rebinds it to the atlas and
    // per-light SpotSmapSpot repoints the rect/projection at each slot. Draws
    // nothing when no shadowed spot is packed.
    bgfx_set_view_frame_buffer(bgfxHDR::kSpotSmapView, BGFX_INVALID_HANDLE);
    bgfx_set_view_rect(bgfxHDR::kSpotSmapView, 0, 0, (uint16_t)m_width, (uint16_t)m_height);
    bgfx_set_view_clear(bgfxHDR::kSpotSmapView, BGFX_CLEAR_NONE, 0, 1.0f, 0);
    bgfx_set_view_mode(bgfxHDR::kSpotSmapView, BGFX_VIEW_MODE_SEQUENTIAL);
    bgfx_touch(bgfxHDR::kSpotSmapView);

    // Frame order, 1:1 with AXR R4:
    //
    //   casters -> scene (level / lods / Details) -> world dynamics ->
    //   wallmarks -> rain -> SSAO -> lighting resolve -> high -> sky + clouds ->
    //   bloom bright pass -> luminance -> gauss H/V -> combine_1 -> forward ->
    //   sunshafts -> SMAA -> G-buffer inspector -> UI.
    //
    // References: r4_R_render.cpp:392-397 (level, lods, Details), :633
    // (render_main / r_dsgraph_render_graph(1)), :538/:546
    // (r_dsgraph_render_emissive), :472 (phase_wallmarks), :505 (render_rain),
    // :509-521 (sun cascades + accum_direct_blend), :526-547 (phase_accumulator
    // + emissive), :553-557 (phase_accumulator + render_lights), :574
    // (phase_combine). Inside r4_rendertarget_accum_direct.cpp:685 the accum
    // family writes rt_Accumulator, a target of its own, which is why
    // r4_rendertarget_phase_combine.cpp:143-145 can clear rt_Generic_0/1 and
    // draw the sky and the clouds over the lit result (:166, :170, CULL_NONE at
    // :153, no stencil at :154) and still have combine_1 blend the sky over the
    // light by the stencil >= 1 mask (:178). In this port the accumulator IS the
    // lit target, so the resolve has to precede the sky and the high channel has
    // to precede it too - sky2.ps:60 writes the high channel itself.
    //
    // The rest of the chain: the bright pass (r4_rendertarget_phase_bloom.cpp:74-127)
    // reads the high channel (blender_bloom_build.cpp:18) and has to run after
    // both of its writers; the luminance chain (:131 -> r4_rendertarget_phase_luminance.cpp:19-143)
    // measures the bright-pass output (blender_luminance.cpp:18) before the two
    // gaussian passes overwrite rt_Bloom_1 (:237, :317); the combine is the
    // consumer of rt_Bloom_1 (combine_bloom); forward rendering follows
    // combine_1 (r4_rendertarget_phase_combine.cpp:374-388, render_forward :386);
    // sunshafts runs on the combined image after forward (:448-452) and feeds
    // the SMAA input; SMAA (:470-473) resolves into the backbuffer and the
    // inspector runs last because it repaints the finished frame.
    //
    // The array is not decoration: bgfx_set_viewOrder copies it verbatim into
    // m_viewRemap[0..count-1] (bgfx_p.h:7197 setViewOrder), i.e. entry k *is* the
    // internal slot of the raw view id k, and every id in [0, count) has to appear
    // exactly once. A missing id leaves m_viewOrder[slot] pointing at the other
    // view that shares the slot, and the two then share a sort bucket - the second
    // one renders with the first one's framebuffer and rect, so the two passes
    // land in one target. An id listed twice displaces another id, and that view
    // is then never rendered at all.
    //
    // The ids in port/bgfxHDR.h are numbered in this reference order, so the table
    // below is the identity and ascending id is the frame order. Two deliberate
    // exceptions:
    //   * kShadowView runs in front of the scene view even though its id is above
    //     0, because the caster pass has to run before the geometry so the map
    //     exists by the time the resolve samples it (r2_R_sun.cpp:722-741 is drawn
    //     before r4_R_render.cpp:392-397).
    //   * kSkyView runs immediately in front of kCombineView, which is its id 8 slot
    //     relative to id 7 (kCombine2View) but the reference's position in the frame:
    //     the sky and the clouds go into rt_Generic_0 / rt_Generic_1 at :166 / :170,
    //     between the clear at :143-144 and combine_1 at :316, and combine_1 preserves
    //     them with the stencil mask at :178 and the blend of blender_combine.cpp:16.
    //     The id is the reference's; only the ascending order had to be broken while
    //     the sky was still a G-buffer writer, which it no longer is.
    //   * kAccumView and kAmbientView are the two new slots between SSAO and the
    //     resolve. They are rt_Accumulator (r2_RT_accum, the BLEND ADD target of
    //     the whole accum family) and the ambient hdiffuse, and they are here - not
    //     at their numeric ids, which are 36 and 37 - because the reference phase
    //     they belong to has no view id of its own (see port/bgfxHDR.h). This is the
    //     reference's order: the accumulators read the G-buffer the scene views just
    //     finished and the sun map the first entry produced, the ambient reads the
    //     occlusion buffer SSAO just wrote, and the resolve reads both.
    //   * the four sunshafts views are one slot each even though the reference
    //     has a single pass: it rebinds the render target between the five draws
    //     (r4_rendertarget_phase_ss_sunshafts.cpp:37, :59, :84, :109, :136), and
    //     bgfx binds per view, copied once per frame (bgfx.cpp:2951). They keep
    //     the reference draw order here.
    const bgfx_view_id_t order[] = { bgfxHDR::kShadowView, bgfxHDR::kShadowMidView, bgfxHDR::kShadowFarView, bgfxHDR::kSpotSmapView, bgfxHDR::kSunMinmaxView, bgfxHDR::kSceneView, bgfxHDR::kSceneFxView,
bgfxHDR::kWallmarkView,
        bgfxHDR::kSsaoView, bgfxHDR::kAccumView,
        // The three sun-cascade accumulations. r2_R_sun.cpp:1313-1319 issues them in
        // NEAR, MIDDLE, FAR order into the one rt_Accumulator, and the resolve reads
        // that target, so the whole group sits where kAccumView sits: after the last
        // G-buffer writer and the min/max reduction, before the ambient and the resolve.
        bgfxHDR::kAccumNearView, bgfxHDR::kAccumMidView, bgfxHDR::kAccumFarView,
        // SSFX indirect light (AXR CRenderTarget::phase_ssfx_il, reached from
        // r4_rendertarget_phase_combine.cpp:131-135): the IL and its four blurs, one
        // view per draw. It reads rt_Accumulator (s_accumulator) and rt_Position, so it
        // sits after every accumulator write above; and hmodel_ps.sc taps its result as
        // ssfx_il between the two cube stages and s_occ, so it must precede the ambient
        // and the resolve. bgfx flushes per view, so this array - not the call order in
        // Render() - is what decides when the tap sees the IL of THIS frame.
        bgfxHDR::kSsfxIlView, bgfxHDR::kSsfxIlBlur1View, bgfxHDR::kSsfxIlBlur2View,
        bgfxHDR::kSsfxIlBlur3View, bgfxHDR::kSsfxIlBlur4View,
        bgfxHDR::kVolumetricAccumView, bgfxHDR::kAmbientView, bgfxHDR::kResolveView,
        // Sky + clouds into rt_Generic_0 / rt_Generic_1 (r4_rendertarget_phase_combine.cpp:166,
        // :170), then combine_1 blending over them: the reference's own sequence, with the
        // clear at :143-144 folded into the sky view's clear.
        bgfxHDR::kSkyView,
        bgfxHDR::kCombineView,
        bgfxHDR::kBloomBuildView,
        bgfxHDR::kLuminance64View, bgfxHDR::kLuminance8View, bgfxHDR::kLuminance1View,
        bgfxHDR::kBloomBlurHView, bgfxHDR::kBloomBlurVView,
        bgfxHDR::kRainView,
        // rt_ssfx_prevPos = rt_Position, r4_rendertarget_phase_combine.cpp:368-369 -
        // after the rain last pass (:365) and before render_forward (:374-388).
        bgfxHDR::kSsfxPrevPosView,
        bgfxHDR::kForwardView,
        bgfxHDR::kReservedVolumetricView,
        bgfxHDR::kDistortView,
        bgfxHDR::kCombine2View,
        bgfxHDR::kSunshaftsView, bgfxHDR::kSunshaftsBlurAView, bgfxHDR::kSunshaftsBlurBView,
        bgfxHDR::kSunshaftsFinalView,
        // FXAA between the sunshafts and the rain drops, 1:1 with
        // r4_rendertarget_phase_combine.cpp:448-452 sunshafts, :454-460 FXAA,
        // :548-549 rain drops.
        bgfxHDR::kFxaaView,
        // Anomaly bloom (AXR CRenderTarget::phase_ssfx_bloom,
        // r4_rendertarget_phase_bloom.cpp:342-509, reached from
        // r4_rendertarget_phase_combine.cpp:496-502 inside the R4FLAG_SSS_ADDON
        // block): its sixteen draws in the reference's pass order, one view each.
        // The block starts here - phase_blur's pyramid (pp_blur_ps.sc) is the one
        // member the port has not built, and it feeds the bloom's s_scene rather
        // than standing between the two.
        bgfxHDR::kSsfxBloomBuildView, bgfxHDR::kSsfxBloomLensView,
        bgfxHDR::kSsfxBloomLensBlurAView, bgfxHDR::kSsfxBloomLensBlurBView,
        bgfxHDR::kSsfxBloomDown2View, bgfxHDR::kSsfxBloomDown4View,
        bgfxHDR::kSsfxBloomDown8View, bgfxHDR::kSsfxBloomDown16View,
        bgfxHDR::kSsfxBloomDown32View, bgfxHDR::kSsfxBloomDown64View,
        bgfxHDR::kSsfxBloomUp32View, bgfxHDR::kSsfxBloomUp16View,
        bgfxHDR::kSsfxBloomUp8View, bgfxHDR::kSsfxBloomUp4View,
        bgfxHDR::kSsfxBloomUp2View, bgfxHDR::kSsfxBloomCombineView,
        // DOF (AXR CRenderTarget::phase_dof), the next member of the same block
        // (:508-509) and the last of the three here.
        bgfxHDR::kDofView, bgfxHDR::kRainDropsView,
        bgfxHDR::kVignetteView, bgfxHDR::kFilmGrainView,
        bgfxHDR::kLutView, bgfxHDR::kChromaticView,
        // HUD block right after the flagged post block, 1:1 with
        // r4_rendertarget_phase_combine.cpp:512-541 (blood / power / bleeding /
        // intoxication / mask / frost / nightvision).
        bgfxHDR::kHudBloodView, bgfxHDR::kHudPowerView, bgfxHDR::kHudBleedingView,
        bgfxHDR::kHudIntoxicationView, bgfxHDR::kHudMaskView, bgfxHDR::kHudFrostView,
        bgfxHDR::kNightVisionView,
        // The cut mask is a full-screen pass of its own, after the HUD block.
        bgfxHDR::kCutView,
        bgfxHDR::kSmaaEdgeView, bgfxHDR::kSmaaBlendView,
        bgfxHDR::kSmaaResolveView, bgfxHDR::kPpView,
        bgfxHDR::kIntroView, bgfxHDR::kHudView, bgfxHDR::kUiView, bgfxHDR::kImguiView };
    bgfx_set_view_order(bgfxHDR::kSceneView, sizeof(order) / sizeof(order[0]), order);
}

void bgfxRenderDeviceRender::Clear()
{
    bgfx_set_view_clear(bgfxHDR::kSceneView, BGFX_CLEAR_COLOR | BGFX_CLEAR_DEPTH, 0x000000ff, 1.0f, 0);
    bgfx_touch(bgfxHDR::kSceneView);
}

void bgfxRenderDeviceRender::End()
{
    // Reset the 2D UI view for the next frame: by default it renders after the
    // HUD view; the video item switches it to the intro view per frame.
    bgfxUISubmitView() = bgfxHDR::kUiView;
}

void bgfxRenderDeviceRender::ClearTarget()
{
}

void bgfxRenderDeviceRender::SetCacheXform(Fmatrix &mView, Fmatrix &mProject)
{
    bgfx_set_view_transform(bgfxHDR::kSceneView, mView.m, mProject.m);
    bgfx_set_view_transform(bgfxHDR::kSceneFxView, mView.m, mProject.m);
    // The wallmark quads are world-space (WallmarksEngine.cpp:348 sets the world
    // xform to identity and the projection to Device.mProject), so the phase view
    // needs the same transform the scene view has.
    bgfx_set_view_transform(bgfxHDR::kWallmarkView, mView.m, mProject.m);
    // The sky needs the same transform as the scene. RenderSky submits the half box
    // through u_modelViewProj (bgfxEnvironmentRender.cpp), so a view left without a
    // transform keeps bgfx's default projection, which flattens the box into a
    // degenerate screen-filling triangle: the cube then gets sampled at one constant
    // direction and the sky comes out as a flat gradient instead of the skybox.
    bgfx_set_view_transform(bgfxHDR::kCombine2View, mView.m, mProject.m);
    bgfx_set_view_transform(bgfxHDR::kSkyView, mView.m, mProject.m);
}

void bgfxRenderDeviceRender::OnAssetsChanged()
{
}

IResourceManager* bgfxRenderDeviceRender::GetResourceManager() const
{
    return nullptr;
}

void bgfxRenderDeviceRender::PresentFrame()
{
    bgfxImguiRenderFrame();
    bgfx_frame(BGFX_FRAME_NONE);
}

bool bgfxRenderDeviceRender::InitBGFX(HWND hWnd, u32 width, u32 height)
{
    if (m_bInitialized)
        return true;

    bgfx_init_t init;
    bgfx_init_ctor(&init);
    // All four backends are compiled (BGFX_CONFIG_RENDERER_DIRECT3D11/DIRECT3D12/VULKAN/OPENGL).
    // Shaders are precompiled into per-backend blobs (dxbc/dxil/glsl/spv), picked
    // at runtime by bgfx_get_renderer_type(); verify each backend below.
    init.type = BGFX_RENDERER_TYPE_VULKAN;
    init.platformData.nwh = hWnd;
    init.resolution.width = width;
    init.resolution.height = height;
    init.resolution.reset = BGFX_RESET_VSYNC;
    init.debug = false;
    init.profile = false;
    init.callback = &s_xrCallback;

    if (!bgfx_init(&init))
    {
        LogInfo("! [BGFX] Failed to initialize bgfx");
        return false;
    }

    bgfx_set_view_rect(bgfxHDR::kSceneView, 0, 0, width, height);
    bgfx_set_view_clear(bgfxHDR::kSceneView, BGFX_CLEAR_COLOR | BGFX_CLEAR_DEPTH, 0x000000ff, 1.0f, 0);
    bgfx_set_view_mode(bgfxHDR::kSceneView, BGFX_VIEW_MODE_SEQUENTIAL);
    bgfx_touch(bgfxHDR::kSceneView);

    m_bInitialized = true;
    LogInfo("[BGFX] Initialized: %dx%d, renderer: %s", width, height, bgfx_get_renderer_name(bgfx_get_renderer_type()));
    bgfxHDR::CreateHDRTarget((uint16_t)width, (uint16_t)height);

    return true;
}

void bgfxRenderDeviceRender::ShutdownBGFX()
{
    if (m_bInitialized)
    {
        bgfxHDR::DestroyHDRTarget();
        bgfx_shutdown();
        m_bInitialized = false;
    }
}
