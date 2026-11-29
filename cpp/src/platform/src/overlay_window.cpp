// SPDX-License-Identifier: MIT
#include <dsh/platform/overlay_window.h>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <d2d1_1.h>
#include <d2d1_1helper.h>
#include <d3d11.h>
#include <dcomp.h>
#include <dxgi1_3.h>
#include <shellscalingapi.h>
#include <string>
#include <utility>
#include <vector>
#include <windowsx.h>

#include <wrl/client.h>

using Microsoft::WRL::ComPtr;

namespace dsh::platform {
namespace {

constexpr UINT_PTR kWatchdogTimerId = 1;
constexpr UINT kSwapChainBufferCount = 2;

long long NowMs() {
    return static_cast<long long>(GetTickCount64());
}

std::string ExStyleToText(DWORD ex) {
    struct Entry {
        DWORD flag;
        const char* name;
    };
    const Entry entries[] = {
        {WS_EX_NOREDIRECTIONBITMAP, "NOREDIRECTIONBITMAP"},
        {WS_EX_TOOLWINDOW, "TOOLWINDOW"},
        {WS_EX_NOACTIVATE, "NOACTIVATE"},
        {WS_EX_TOPMOST, "TOPMOST"},
        {WS_EX_LAYERED, "LAYERED"},
        {WS_EX_TRANSPARENT, "TRANSPARENT"},
    };
    std::string names;
    for (const auto& e : entries) {
        if ((ex & e.flag) == 0)
            continue;
        if (!names.empty())
            names += "|";
        names += e.name;
    }
    char hex[16] = {};
    std::snprintf(hex, sizeof(hex), "0x%08lX", static_cast<unsigned long>(ex));
    return std::string(hex) + "(" + names + ")";
}

}  // namespace

// 架构说明（实测教训，见 docs/spikes/dcomp-spike.md）：
//   D2D1 无法在 CreateSwapChainForComposition 的后台缓冲上建目标位图 —— 本机对着
//   GetBuffer(0..1) 的 IDXGISurface 调 CreateBitmapFromDxgiSurface，四种
//   (bitmapOptions × alphaMode) 组合全部返回 E_INVALIDARG(0x80070057)；DXGI surface 本身可读可用，
//   只是不能当 D2D target。因此渲染路径改成两段：
//     CPU 帧 → uploadTexture（源位图）→ D2D 画到 canvasTexture（普通 D3D 纹理，D2D target 正常）
//     → CopyResource(canvas → 后台缓冲) → Present。
//   多一次全幅 blit（1387×1115 约 0.3ms），换来 D2D/DWrite 在宠物层（气泡）里可用；
//   若 D2D 连 canvasTexture 都建不出来，退回「帧尺寸 == 缓冲尺寸时直接 CopyResource」。
struct OverlayWindow::Impl {
    Options options;
    HWND hwnd = nullptr;
    HINSTANCE instance = nullptr;

    ComPtr<ID3D11Device> d3dDevice;
    ComPtr<ID3D11DeviceContext> d3dContext;
    ComPtr<IDXGISwapChain1> swapchain;

    ComPtr<IDCompositionDevice> dcompDevice;
    ComPtr<IDCompositionTarget> dcompTarget;
    ComPtr<IDCompositionVisual> dcompVisual;

    ComPtr<ID2D1Factory1> d2dFactory;
    ComPtr<ID2D1Device> d2dDevice;
    ComPtr<ID2D1DeviceContext> d2dContext;

    ComPtr<ID3D11Texture2D> uploadTexture;  // 上传的 CPU 帧（源）
    ComPtr<ID2D1Bitmap1> uploadBitmap;
    int uploadW = 0;
    int uploadH = 0;

    ComPtr<ID3D11Texture2D> canvasTexture;  // 合成画布（D2D target）
    ComPtr<ID2D1Bitmap1> canvasBitmap;
    bool canvasReady = false;

    ComPtr<IDXGISwapChain3> swapchain3;
    ComPtr<ID3D11Texture2D> backBuffers[kSwapChainBufferCount];
    ComPtr<ID3D11Texture2D> staging;
    int bufferW = 0;
    int bufferH = 0;
    UINT nextBufferIndex = 0;

    // 帧缓存：每个 slot 一块「画布子区域」大小的纹理 + D2D 位图。
    struct CacheEntry {
        ComPtr<ID3D11Texture2D> texture;
        ComPtr<ID2D1Bitmap1> bitmap;
        int width = 0;
        int height = 0;
    };
    std::vector<CacheEntry> frameCache;

    bool captureRequested = false;
    bool captureReady = false;
    std::vector<std::uint8_t> captured;
    int capturedW = 0;
    int capturedH = 0;

    HitTester hitTester;
    OverlayWindowEvents* events = nullptr;
    long long lastAssertMs = 0;
    int reassertCount = 0;
    bool visible = false;

    HRESULT lastError = S_OK;
    int errorStage = 0;

    // 实际使用的 D3D11 适配器（排障：本机有 NVIDIA 与虚拟显示器两个适配器）。
    std::wstring adapterName;
    unsigned adapterVendorId = 0;
    unsigned long long adapterDedicatedVideoMemory = 0;

    static LRESULT CALLBACK WndProcThunk(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        auto* self = reinterpret_cast<Impl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (self == nullptr)
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        return self->HandleMessage(hwnd, msg, wParam, lParam);
    }

    Point ClientToScreenPoint(LPARAM lParam) const {
        POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        if (hwnd != nullptr)
            ClientToScreen(hwnd, &pt);
        return Point{pt.x, pt.y};
    }

    Point ClientOrigin() const {
        POINT pt{0, 0};
        if (hwnd != nullptr)
            ClientToScreen(hwnd, &pt);
        return Point{pt.x, pt.y};
    }

    void WatchdogTick() {
        TopmostWatchdogState state;
        state.nowMs = NowMs();
        state.lastAssertMs = lastAssertMs;
        state.destroyed = (hwnd == nullptr);
        state.visible = visible;
        state.paused = false;
        if (!ShouldReassertTopmost(state))
            return;
        lastAssertMs = state.nowMs;
        SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
        ++reassertCount;
    }

    LRESULT HandleMessage(HWND h, UINT msg, WPARAM wParam, LPARAM lParam) {
        switch (msg) {
            case WM_NCHITTEST: {
                const Point screen{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
                const int base =
                    options.enableClickThrough ? hitTester.NcHitTest(screen, ClientOrigin()) : kHitClient;
                const int result = (events != nullptr) ? events->OnHitTest(screen, base) : base;
                return static_cast<LRESULT>(result);
            }
            case WM_MOUSEACTIVATE:
                return MA_NOACTIVATE;
            case WM_ERASEBKGND:
                return 1;
            case WM_PAINT: {
                PAINTSTRUCT ps{};
                BeginPaint(h, &ps);
                EndPaint(h, &ps);
                return 0;
            }
            case WM_LBUTTONDOWN:
            case WM_RBUTTONDOWN: {
                SetCapture(h);
                if (events != nullptr) {
                    events->OnMouseButton(msg == WM_LBUTTONDOWN ? 0 : 1, true, ClientToScreenPoint(lParam));
                }
                return 0;
            }
            case WM_LBUTTONUP:
            case WM_RBUTTONUP: {
                if (GetCapture() == h)
                    ReleaseCapture();
                if (events != nullptr) {
                    events->OnMouseButton(msg == WM_LBUTTONUP ? 0 : 1, false, ClientToScreenPoint(lParam));
                }
                return 0;
            }
            case WM_MOUSEMOVE: {
                if (events != nullptr && GetCapture() == h) {
                    events->OnMouseMove(ClientToScreenPoint(lParam));
                }
                return 0;
            }
            case WM_TIMER: {
                if (wParam == kWatchdogTimerId && options.topmost)
                    WatchdogTick();
                return 0;
            }
            case WM_DPICHANGED: {
                // 不采纳 suggested rect：位置与尺寸由上层按物理像素决定；采纳会被系统按 DIP 语义
                // 改尺寸，破坏「物理宽度 = 配置 size × 该屏缩放」的对齐。
                const unsigned dpi = static_cast<unsigned>(HIWORD(wParam));
                if (events != nullptr)
                    events->OnDpiChanged(dpi);
                return 0;
            }
            case WM_DISPLAYCHANGE: {
                if (events != nullptr)
                    events->OnDpiChanged(WindowDpi());
                return 0;
            }
            case WM_DESTROY: {
                KillTimer(h, kWatchdogTimerId);
                visible = false;
                return 0;
            }
            default:
                break;
        }
        return DefWindowProcW(h, msg, wParam, lParam);
    }

    unsigned WindowDpi() const {
        HMODULE user32 = GetModuleHandleW(L"user32.dll");
        if (user32 == nullptr || hwnd == nullptr)
            return 96;
        using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
        auto fn = reinterpret_cast<GetDpiForWindowFn>(
            reinterpret_cast<void*>(GetProcAddress(user32, "GetDpiForWindow")));
        if (fn == nullptr)
            return 96;
        const UINT dpi = fn(hwnd);
        return dpi == 0 ? 96u : static_cast<unsigned>(dpi);
    }

    bool CreateDevice() {
        UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
        D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1,
                                      D3D_FEATURE_LEVEL_10_0};
        D3D_FEATURE_LEVEL obtained = D3D_FEATURE_LEVEL_10_0;
        HRESULT hr =
            D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, levels, ARRAYSIZE(levels),
                              D3D11_SDK_VERSION, &d3dDevice, &obtained, &d3dContext);
        if (FAILED(hr)) {
            hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags, levels, ARRAYSIZE(levels),
                                   D3D11_SDK_VERSION, &d3dDevice, &obtained, &d3dContext);
        }
        if (FAILED(hr)) {
            lastError = hr;
            errorStage = 1;
            return false;
        }
        ComPtr<IDXGIDevice> dxgiDevice;
        if (SUCCEEDED(d3dDevice.As(&dxgiDevice))) {
            ComPtr<IDXGIAdapter> adapter;
            if (SUCCEEDED(dxgiDevice->GetAdapter(&adapter))) {
                DXGI_ADAPTER_DESC desc{};
                if (SUCCEEDED(adapter->GetDesc(&desc))) {
                    adapterName = desc.Description;
                    adapterVendorId = desc.VendorId;
                    adapterDedicatedVideoMemory = static_cast<unsigned long long>(desc.DedicatedVideoMemory);
                }
            }
        }
        return true;
    }

    bool CreateSwapChainAndComposition() {
        ComPtr<IDXGIDevice> dxgiDevice;
        HRESULT hr = d3dDevice.As(&dxgiDevice);
        if (FAILED(hr)) {
            lastError = hr;
            errorStage = 2;
            return false;
        }
        ComPtr<IDXGIAdapter> adapter;
        hr = dxgiDevice->GetAdapter(&adapter);
        if (FAILED(hr)) {
            lastError = hr;
            errorStage = 2;
            return false;
        }
        ComPtr<IDXGIFactory2> factory;
        hr = adapter->GetParent(IID_PPV_ARGS(&factory));
        if (FAILED(hr)) {
            lastError = hr;
            errorStage = 2;
            return false;
        }

        DXGI_SWAP_CHAIN_DESC1 desc{};
        desc.Width = static_cast<UINT>(std::max(options.bounds.w, 1));
        desc.Height = static_cast<UINT>(std::max(options.bounds.h, 1));
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.Stereo = FALSE;
        desc.SampleDesc.Count = 1;
        desc.SampleDesc.Quality = 0;
        desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount = kSwapChainBufferCount;
        desc.Scaling = DXGI_SCALING_STRETCH;
        desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
        desc.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
        desc.Flags = 0;
        hr = factory->CreateSwapChainForComposition(d3dDevice.Get(), &desc, nullptr, &swapchain);
        if (FAILED(hr)) {
            lastError = hr;
            errorStage = 3;
            return false;
        }
        // flip-model 交换链的“当前后台缓冲”由 DXGI 自己轮转，不能靠本地计数器猜——
        // 猜错就会把这一帧画进不在呈现位的那块缓冲，表现为**画面频闪**（本机实测）。
        swapchain.As(&swapchain3);

        hr = DCompositionCreateDevice(dxgiDevice.Get(), IID_PPV_ARGS(&dcompDevice));
        if (FAILED(hr)) {
            lastError = hr;
            errorStage = 4;
            return false;
        }
        hr = dcompDevice->CreateTargetForHwnd(hwnd, TRUE, &dcompTarget);
        if (FAILED(hr)) {
            lastError = hr;
            errorStage = 4;
            return false;
        }
        hr = dcompDevice->CreateVisual(&dcompVisual);
        if (FAILED(hr)) {
            lastError = hr;
            errorStage = 4;
            return false;
        }
        hr = dcompVisual->SetContent(swapchain.Get());
        if (FAILED(hr)) {
            lastError = hr;
            errorStage = 4;
            return false;
        }
        hr = dcompTarget->SetRoot(dcompVisual.Get());
        if (FAILED(hr)) {
            lastError = hr;
            errorStage = 4;
            return false;
        }
        hr = dcompDevice->Commit();
        if (FAILED(hr)) {
            lastError = hr;
            errorStage = 4;
            return false;
        }

        bufferW = std::max(options.bounds.w, 1);
        bufferH = std::max(options.bounds.h, 1);
        return true;
    }

    bool CreateD2D() {
        D2D1_FACTORY_OPTIONS factoryOptions{};
        HRESULT hr = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory1),
                                       &factoryOptions, reinterpret_cast<void**>(d2dFactory.GetAddressOf()));
        if (FAILED(hr)) {
            lastError = hr;
            errorStage = 5;
            return false;
        }
        ComPtr<IDXGIDevice> dxgiDevice;
        hr = d3dDevice.As(&dxgiDevice);
        if (FAILED(hr)) {
            lastError = hr;
            errorStage = 5;
            return false;
        }
        hr = d2dFactory->CreateDevice(dxgiDevice.Get(), &d2dDevice);
        if (FAILED(hr)) {
            lastError = hr;
            errorStage = 5;
            return false;
        }
        hr = d2dDevice->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &d2dContext);
        if (FAILED(hr)) {
            lastError = hr;
            errorStage = 5;
            return false;
        }
        d2dContext->SetDpi(96.0f, 96.0f);
        d2dContext->SetUnitMode(D2D1_UNIT_MODE_PIXELS);
        return true;
    }

    bool CreateCanvasResources() {
        canvasBitmap.Reset();
        canvasTexture.Reset();
        canvasReady = false;
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = static_cast<UINT>(std::max(bufferW, 1));
        desc.Height = static_cast<UINT>(std::max(bufferH, 1));
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        if (d2dContext == nullptr)
            return true;  // 无 D2D：走直接拷贝路径
        HRESULT hr = d3dDevice->CreateTexture2D(&desc, nullptr, &canvasTexture);
        if (FAILED(hr)) {
            lastError = hr;
            errorStage = 6;
            return true;  // 不致命：退回直接拷贝
        }
        ComPtr<IDXGISurface> surface;
        hr = canvasTexture.As(&surface);
        if (FAILED(hr)) {
            lastError = hr;
            errorStage = 6;
            return true;
        }
        D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
            D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.0f, 96.0f);
        hr = d2dContext->CreateBitmapFromDxgiSurface(surface.Get(), &props, &canvasBitmap);
        if (FAILED(hr)) {
            lastError = hr;
            errorStage = 6;
            canvasBitmap.Reset();
            return true;
        }
        canvasReady = true;
        return true;
    }

    bool CreateUploadResources(int width, int height) {
        if (width == uploadW && height == uploadH && uploadBitmap != nullptr)
            return true;
        uploadBitmap.Reset();
        uploadTexture.Reset();
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = static_cast<UINT>(width);
        desc.Height = static_cast<UINT>(height);
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        HRESULT hr = d3dDevice->CreateTexture2D(&desc, nullptr, &uploadTexture);
        if (FAILED(hr)) {
            lastError = hr;
            errorStage = 7;
            return false;
        }
        if (d2dContext != nullptr) {
            ComPtr<IDXGISurface> surface;
            hr = uploadTexture.As(&surface);
            if (SUCCEEDED(hr)) {
                D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
                    D2D1_BITMAP_OPTIONS_NONE,
                    D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.0f,
                    96.0f);
                hr = d2dContext->CreateBitmapFromDxgiSurface(surface.Get(), &props, &uploadBitmap);
                if (FAILED(hr))
                    uploadBitmap.Reset();
            }
        }
        uploadW = width;
        uploadH = height;
        return true;
    }

    bool CreateBackBufferRefs() {
        for (auto& buffer : backBuffers)
            buffer.Reset();
        for (UINT i = 0; i < kSwapChainBufferCount; ++i) {
            const HRESULT hr = swapchain->GetBuffer(i, IID_PPV_ARGS(&backBuffers[i]));
            if (FAILED(hr)) {
                lastError = hr;
                errorStage = 8;
                return false;
            }
        }
        return true;
    }

    bool CreateStaging() {
        staging.Reset();
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = static_cast<UINT>(std::max(bufferW, 1));
        desc.Height = static_cast<UINT>(std::max(bufferH, 1));
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_STAGING;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        const HRESULT hr = d3dDevice->CreateTexture2D(&desc, nullptr, &staging);
        if (FAILED(hr)) {
            lastError = hr;
            errorStage = 9;
            return false;
        }
        return true;
    }

    bool ResizeBuffers(int width, int height) {
        if (width <= 0 || height <= 0 || swapchain == nullptr)
            return false;
        if (d2dContext != nullptr)
            d2dContext->SetTarget(nullptr);
        canvasBitmap.Reset();
        canvasTexture.Reset();
        for (auto& buffer : backBuffers)
            buffer.Reset();
        staging.Reset();
        const HRESULT hr = swapchain->ResizeBuffers(0, static_cast<UINT>(width), static_cast<UINT>(height),
                                                    DXGI_FORMAT_UNKNOWN, 0);
        if (FAILED(hr)) {
            lastError = hr;
            errorStage = 10;
            return false;
        }
        bufferW = width;
        bufferH = height;
        return CreateBackBufferRefs() && CreateCanvasResources() && CreateStaging();
    }

    /// Present 末尾按需把刚画好的后台缓冲读回（自检路径，会同步 GPU）。
    bool CaptureCurrentBackBuffer(UINT index) {
        if (staging == nullptr || index >= kSwapChainBufferCount)
            return false;
        d3dContext->CopyResource(staging.Get(), backBuffers[index].Get());
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(d3dContext->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped)))
            return false;
        const int width = bufferW;
        const int height = bufferH;
        captured.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4);
        for (int y = 0; y < height; ++y) {
            std::memcpy(captured.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(width) * 4,
                        static_cast<const std::uint8_t*>(mapped.pData) +
                            static_cast<std::size_t>(y) * static_cast<std::size_t>(mapped.RowPitch),
                        static_cast<std::size_t>(width) * 4);
        }
        d3dContext->Unmap(staging.Get(), 0);
        capturedW = width;
        capturedH = height;
        captureReady = true;
        return true;
    }
};

OverlayWindow::OverlayWindow() : impl_(std::make_unique<Impl>()) {}

OverlayWindow::~OverlayWindow() {
    Destroy();
}

std::unique_ptr<OverlayWindow> OverlayWindow::Create(const Options& options, Status* status,
                                                     std::wstring* error) {
    auto setStatus = [status, error](Status value, const std::wstring& message) {
        if (status != nullptr)
            *status = value;
        if (error != nullptr)
            *error = message;
    };
    if (options.bounds.w <= 0 || options.bounds.h <= 0) {
        setStatus(Status::win32Error, L"invalid bounds");
        return nullptr;
    }

    auto window = std::unique_ptr<OverlayWindow>(new OverlayWindow());
    Impl& self = *window->impl_;
    self.options = options;
    self.instance = GetModuleHandleW(nullptr);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = 0;
    wc.lpfnWndProc = &Impl::WndProcThunk;
    wc.hInstance = self.instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = options.windowClass.c_str();
    if (RegisterClassExW(&wc) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        setStatus(Status::win32Error, L"RegisterClassExW failed");
        return nullptr;
    }

    HWND hwnd = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                                options.windowClass.c_str(), options.title.c_str(), WS_POPUP,
                                options.bounds.x, options.bounds.y, options.bounds.w, options.bounds.h,
                                nullptr, nullptr, self.instance, nullptr);
    if (hwnd == nullptr) {
        setStatus(Status::win32Error, L"CreateWindowExW failed");
        return nullptr;
    }
    self.hwnd = hwnd;
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&self));

    bool ok = self.CreateDevice() && self.CreateSwapChainAndComposition() && self.CreateD2D() &&
              self.CreateBackBufferRefs() && self.CreateCanvasResources();
    if (!ok) {
        wchar_t detail[96] = {};
        std::swprintf(detail, 96, L"overlay init failed stage=%d hr=0x%08lX", self.errorStage,
                      static_cast<unsigned long>(self.lastError));
        setStatus(Status::d3dError, detail);
        window->Destroy();
        return nullptr;
    }

    ShowWindow(hwnd, SW_SHOWNOACTIVATE);
    self.visible = true;
    if (options.topmost) {
        SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
        ++self.reassertCount;
    }
    self.lastAssertMs = NowMs();
    SetTimer(hwnd, kWatchdogTimerId, static_cast<UINT>(kTopmostWatchdogTickMs), nullptr);

    setStatus(Status::ok, L"");
    return window;
}

void OverlayWindow::Destroy() {
    if (!impl_)
        return;
    Impl& self = *impl_;
    if (self.hwnd != nullptr) {
        KillTimer(self.hwnd, kWatchdogTimerId);
        SetWindowLongPtrW(self.hwnd, GWLP_USERDATA, 0);
        DestroyWindow(self.hwnd);
        self.hwnd = nullptr;
    }
    self.visible = false;
    if (self.dcompTarget != nullptr)
        self.dcompTarget->SetRoot(nullptr);
    self.hitTester.Clear();
    self.captureReady = false;
    self.captureRequested = false;
    self.canvasBitmap.Reset();
    self.canvasTexture.Reset();
    self.uploadBitmap.Reset();
    self.uploadTexture.Reset();
    for (auto& buffer : self.backBuffers)
        buffer.Reset();
    self.staging.Reset();
    self.dcompVisual.Reset();
    self.dcompTarget.Reset();
    self.dcompDevice.Reset();
    self.swapchain.Reset();
    self.d2dContext.Reset();
    self.d2dDevice.Reset();
    self.d2dFactory.Reset();
    self.d3dContext.Reset();
    self.d3dDevice.Reset();
}

bool OverlayWindow::IsValid() const {
    return impl_ && impl_->hwnd != nullptr;
}

void* OverlayWindow::Hwnd() const {
    return impl_ ? impl_->hwnd : nullptr;
}

bool OverlayWindow::Present(const FrameView& frame) {
    if (!IsValid() || !frame.valid())
        return false;
    Impl& self = *impl_;
    if (!self.CreateUploadResources(frame.width, frame.height))
        return false;

    const UINT width = static_cast<UINT>(frame.width);
    const UINT height = static_cast<UINT>(frame.height);
    D3D11_BOX box{0, 0, 0, width, height, 1};
    self.d3dContext->UpdateSubresource(self.uploadTexture.Get(), 0, &box, frame.bgra,
                                       static_cast<UINT>(frame.stride), 0);
    if (frame.hasAlpha) {
        self.hitTester.SetFrame(static_cast<const std::uint8_t*>(frame.bgra), frame.width, frame.height,
                                frame.stride, self.options.hitThreshold);
    } else {
        self.hitTester.SetOpaque(frame.width, frame.height);
    }

    // 始终画进 DXGI 报告的当前后台缓冲（没有 SwapChain3 时才退回本地计数）。
    UINT index = self.nextBufferIndex;
    if (self.swapchain3 != nullptr) {
        const UINT current = self.swapchain3->GetCurrentBackBufferIndex();
        if (current < kSwapChainBufferCount && self.backBuffers[current] != nullptr)
            index = current;
    }
    ID3D11Texture2D* backBuffer = self.backBuffers[index].Get();
    if (backBuffer == nullptr)
        return false;

    const bool oneToOne = (frame.width == self.bufferW && frame.height == self.bufferH);
    if (self.canvasReady && self.uploadBitmap != nullptr) {
        self.d2dContext->SetTarget(self.canvasBitmap.Get());
        self.d2dContext->BeginDraw();
        self.d2dContext->SetTransform(D2D1::Matrix3x2F::Identity());
        self.d2dContext->Clear(nullptr);
        const D2D1_RECT_F dst =
            D2D1::RectF(0.0f, 0.0f, static_cast<float>(self.bufferW), static_cast<float>(self.bufferH));
        self.d2dContext->DrawBitmap(self.uploadBitmap.Get(), &dst, 1.0f,
                                    oneToOne ? D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR
                                             : D2D1_BITMAP_INTERPOLATION_MODE_LINEAR,
                                    nullptr);
        const HRESULT drawHr = self.d2dContext->EndDraw();
        self.d2dContext->SetTarget(nullptr);
        if (FAILED(drawHr)) {
            self.lastError = drawHr;
            self.canvasReady = false;  // 掉回直接拷贝路径
        } else {
            self.d3dContext->CopyResource(backBuffer, self.canvasTexture.Get());
        }
    }
    if (!self.canvasReady) {
        if (!oneToOne)
            return false;  // 无 D2D 时只支持 1:1 呈现（文档约定）
        self.d3dContext->CopyResource(backBuffer, self.uploadTexture.Get());
    }

    if (self.captureRequested) {
        self.CaptureCurrentBackBuffer(index);
        self.captureRequested = false;
    }
    if (FAILED(self.swapchain->Present(0, 0)))
        return false;
    self.nextBufferIndex = (index + 1) % kSwapChainBufferCount;
    return true;
}

void OverlayWindow::SetBounds(const Rect& bounds) {
    if (!IsValid() || bounds.w <= 0 || bounds.h <= 0)
        return;
    Impl& self = *impl_;
    self.options.bounds = bounds;
    SetWindowPos(self.hwnd, nullptr, bounds.x, bounds.y, bounds.w, bounds.h,
                 SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
    self.ResizeBuffers(bounds.w, bounds.h);
    self.nextBufferIndex = 0;
}

Rect OverlayWindow::Bounds() const {
    if (!IsValid())
        return Rect{};
    Rect out{};
    RECT rc{};
    if (GetWindowRect(impl_->hwnd, &rc) != 0) {
        out.x = rc.left;
        out.y = rc.top;
        out.w = rc.right - rc.left;
        out.h = rc.bottom - rc.top;
    }
    return out;
}

void OverlayWindow::SetTopmost(bool topmost) {
    if (!IsValid())
        return;
    Impl& self = *impl_;
    self.options.topmost = topmost;
    SetWindowPos(self.hwnd, topmost ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
    self.lastAssertMs = NowMs();
}

unsigned OverlayWindow::WindowDpi() const {
    return IsValid() ? impl_->WindowDpi() : 96;
}

int OverlayWindow::HitTest(Point screenPoint) const {
    if (!IsValid())
        return kHitTransparent;
    return impl_->hitTester.NcHitTest(screenPoint, impl_->ClientOrigin());
}

int OverlayWindow::TopmostReassertCount() const {
    return impl_ ? impl_->reassertCount : 0;
}

int OverlayWindow::CanvasMode() const {
    if (!impl_)
        return -1;
    return impl_->canvasReady ? 0 : 1;  // 0 = D2D 合成，1 = 直接拷贝
}

void OverlayWindow::SetEvents(OverlayWindowEvents* events) {
    if (impl_)
        impl_->events = events;
}

void OverlayWindow::RequestCapture() {
    if (impl_)
        impl_->captureRequested = true;
}

bool OverlayWindow::TakeCapture(std::vector<std::uint8_t>* bgra, int* width, int* height) {
    if (!impl_ || !impl_->captureReady)
        return false;
    Impl& self = *impl_;
    if (bgra != nullptr)
        *bgra = self.captured;
    if (width != nullptr)
        *width = self.capturedW;
    if (height != nullptr)
        *height = self.capturedH;
    self.captureReady = false;
    return true;
}

Point OverlayWindow::ClientOrigin() const {
    return IsValid() ? impl_->ClientOrigin() : Point{};
}

void OverlayWindow::ClearFrameCache() {
    if (impl_)
        impl_->frameCache.clear();
}

int OverlayWindow::CachedFrameCount() const {
    return impl_ ? static_cast<int>(impl_->frameCache.size()) : 0;
}

bool OverlayWindow::CacheFrame(int slot, const FrameView& frame, Rect region) {
    if (!IsValid() || !frame.valid() || slot < 0)
        return false;
    Impl& self = *impl_;
    if (region.w <= 0 || region.h <= 0)
        return false;
    if (region.x < 0 || region.y < 0 || region.x + region.w > frame.width ||
        region.y + region.h > frame.height) {
        return false;
    }

    // 子区域先拷成紧凑缓冲（D3D11_SUBRESOURCE_DATA 要求行距连续）。
    const int stride = region.w * 4;
    std::vector<std::uint8_t> packed(static_cast<std::size_t>(stride) * region.h);
    const auto* source = static_cast<const std::uint8_t*>(frame.bgra);
    for (int y = 0; y < region.h; ++y) {
        const std::uint8_t* srcRow = source + static_cast<std::size_t>(region.y + y) * frame.stride +
                                     static_cast<std::size_t>(region.x) * 4;
        std::memcpy(packed.data() + static_cast<std::size_t>(y) * stride, srcRow,
                    static_cast<std::size_t>(stride));
    }

    if (static_cast<int>(self.frameCache.size()) <= slot)
        self.frameCache.resize(slot + 1);
    Impl::CacheEntry& entry = self.frameCache[static_cast<std::size_t>(slot)];
    const bool sameSize = entry.texture != nullptr && entry.width == region.w && entry.height == region.h;
    if (!sameSize) {
        entry.texture.Reset();
        entry.bitmap.Reset();
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = static_cast<UINT>(region.w);
        desc.Height = static_cast<UINT>(region.h);
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA data{};
        data.pSysMem = packed.data();
        data.SysMemPitch = static_cast<UINT>(stride);
        if (FAILED(self.d3dDevice->CreateTexture2D(&desc, &data, &entry.texture)))
            return false;
        entry.width = region.w;
        entry.height = region.h;
        if (self.d2dContext != nullptr) {
            ComPtr<IDXGISurface> surface;
            if (SUCCEEDED(entry.texture.As(&surface))) {
                const D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
                    D2D1_BITMAP_OPTIONS_NONE,
                    D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.0f,
                    96.0f);
                if (FAILED(
                        self.d2dContext->CreateBitmapFromDxgiSurface(surface.Get(), &props, &entry.bitmap))) {
                    entry.bitmap.Reset();
                }
            }
        }
    } else {
        const D3D11_BOX box{0, 0, 0, static_cast<UINT>(region.w), static_cast<UINT>(region.h), 1};
        self.d3dContext->UpdateSubresource(entry.texture.Get(), 0, &box, packed.data(),
                                           static_cast<UINT>(stride), 0);
    }
    return true;
}

bool OverlayWindow::PresentCached(int slot, Rect dest) {
    if (!IsValid() || slot < 0)
        return false;
    Impl& self = *impl_;
    if (static_cast<int>(self.frameCache.size()) <= slot)
        return false;
    Impl::CacheEntry& entry = self.frameCache[static_cast<std::size_t>(slot)];
    if (entry.texture == nullptr)
        return false;

    UINT index = self.nextBufferIndex;
    if (self.swapchain3 != nullptr) {
        const UINT current = self.swapchain3->GetCurrentBackBufferIndex();
        if (current < kSwapChainBufferCount && self.backBuffers[current] != nullptr)
            index = current;
    }
    ID3D11Texture2D* backBuffer = self.backBuffers[index].Get();
    if (backBuffer == nullptr)
        return false;

    if (self.canvasReady && self.d2dContext != nullptr && self.canvasBitmap != nullptr &&
        entry.bitmap != nullptr) {
        self.d2dContext->SetTarget(self.canvasBitmap.Get());
        self.d2dContext->BeginDraw();
        self.d2dContext->SetTransform(D2D1::Matrix3x2F::Identity());
        self.d2dContext->Clear(nullptr);
        const D2D1_RECT_F dst =
            D2D1::RectF(static_cast<float>(dest.x), static_cast<float>(dest.y),
                        static_cast<float>(dest.x + dest.w), static_cast<float>(dest.y + dest.h));
        self.d2dContext->DrawBitmap(entry.bitmap.Get(), &dst, 1.0f,
                                    D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR, nullptr);
        const HRESULT drawHr = self.d2dContext->EndDraw();
        self.d2dContext->SetTarget(nullptr);
        if (FAILED(drawHr)) {
            self.lastError = drawHr;
            return false;
        }
        self.d3dContext->CopyResource(backBuffer, self.canvasTexture.Get());
    } else {
        return false;
    }

    if (FAILED(self.swapchain->Present(0, 0)))
        return false;
    self.nextBufferIndex = (index + 1) % kSwapChainBufferCount;
    return true;
}

std::wstring OverlayWindow::AdapterName() const {
    return impl_->adapterName;
}

std::string OverlayWindow::ExStyleString() const {
    if (!IsValid())
        return "0x00000000()";
    const DWORD ex = static_cast<DWORD>(GetWindowLongPtrW(impl_->hwnd, GWL_EXSTYLE));
    return ExStyleToText(ex);
}

}  // namespace dsh::platform
