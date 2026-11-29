// SPDX-License-Identifier: MIT
// M3 DComp 宠物窗 spike：用真实桌面实测窗口层（样式/DPI/双屏/命中/置顶/焦点/穿透/拖拽/alpha）。
//
// 跑法（WSL -> cmd.exe）：
//   scripts 或手写 bat 里调用 dsh-pet-dcomp-spike.exe --log .scratch/spike-core.txt
//
// 只做测量与自证，不参与产品运行路径；产出的 window=/dpi=/monitors=/hit_test=/topmost=/
// drag_fps=/alpha_edges=/black_frame= 数值进 docs/spikes/dcomp-spike.md。
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <d3d11.h>
#include <shellscalingapi.h>
#include <string>
#include <vector>
#include <wincodec.h>
#include <windowsx.h>

#include <dsh/platform/dpi_geometry.h>
#include <dsh/platform/hit_tester.h>
#include <dsh/platform/overlay_window.h>
#include <dsh/platform/topmost_watchdog.h>
#include <webp/decode.h>
#include <webp/demux.h>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;
using namespace dsh::platform;

namespace {

// ------------------------------------------------------------------ 输出

FILE* gLog = nullptr;
std::wstring gLogPath = L".scratch/spike-core.txt";
std::vector<std::string> gLines;

void Emit(const char* fmt, ...) {
    char buffer[2048];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buffer, sizeof(buffer), fmt, args);
    va_end(args);
    gLines.emplace_back(buffer);
}

void FlushLog() {
    // 每次重开并截断：rewind 不会清掉上一次更长的内容，日志尾部会残留旧行。
    if (gLog != nullptr) {
        std::fclose(gLog);
        gLog = nullptr;
    }
    gLog = _wfopen(gLogPath.c_str(), L"wb");
    if (gLog == nullptr)
        return;
    for (const auto& line : gLines) {
        std::fputs(line.c_str(), gLog);
        std::fputc('\n', gLog);
    }
    std::fflush(gLog);
}

double NowMs() {
    using namespace std::chrono;
    static const steady_clock::time_point start = steady_clock::now();
    return duration<double, std::milli>(steady_clock::now() - start).count();
}

void Pump(int milliseconds) {
    const double until = NowMs() + milliseconds;
    MSG msg;
    while (NowMs() < until) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        Sleep(1);
    }
}

// ------------------------------------------------------------------ 显示器

struct MonitorSet {
    std::vector<MonitorDesc> descs;
    std::vector<HMONITOR> handles;
};

BOOL CALLBACK MonitorProc(HMONITOR handle, HDC, LPRECT, LPARAM data) {
    auto* set = reinterpret_cast<MonitorSet*>(data);
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    if (GetMonitorInfoW(handle, &info) == FALSE)
        return TRUE;
    UINT dpiX = 96;
    UINT dpiY = 96;
    if (FAILED(GetDpiForMonitor(handle, MDT_EFFECTIVE_DPI, &dpiX, &dpiY))) {
        dpiX = 96;
        dpiY = 96;
    }
    MonitorDesc desc;
    desc.bounds = Rect{info.rcMonitor.left, info.rcMonitor.top, info.rcMonitor.right - info.rcMonitor.left,
                       info.rcMonitor.bottom - info.rcMonitor.top};
    desc.work = Rect{info.rcWork.left, info.rcWork.top, info.rcWork.right - info.rcWork.left,
                     info.rcWork.bottom - info.rcWork.top};
    desc.dpi = dpiX == 0 ? 96u : static_cast<unsigned>(dpiX);
    desc.primary = (info.dwFlags & MONITORINFOF_PRIMARY) != 0;
    set->descs.push_back(desc);
    set->handles.push_back(handle);
    return TRUE;
}

MonitorSet EnumerateMonitors() {
    MonitorSet set;
    EnumDisplayMonitors(nullptr, nullptr, &MonitorProc, reinterpret_cast<LPARAM>(&set));
    return set;
}

// ------------------------------------------------------------------ 截图（BitBlt + WIC）

bool SavePng(const wchar_t* path, const RECT& region) {
    const int width = region.right - region.left;
    const int height = region.bottom - region.top;
    if (width <= 0 || height <= 0)
        return false;
    HDC screen = GetDC(nullptr);
    HDC memory = CreateCompatibleDC(screen);
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP bitmap = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    bool ok = false;
    if (bitmap != nullptr && bits != nullptr) {
        HGDIOBJ old = SelectObject(memory, bitmap);
        BitBlt(memory, 0, 0, width, height, screen, region.left, region.top, SRCCOPY);
        SelectObject(memory, old);

        ComPtr<IWICImagingFactory> factory;
        if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                       IID_PPV_ARGS(&factory)))) {
            ComPtr<IWICStream> stream;
            ComPtr<IWICBitmapEncoder> encoder;
            ComPtr<IWICBitmapFrameEncode> frame;
            if (SUCCEEDED(factory->CreateStream(&stream)) &&
                SUCCEEDED(stream->InitializeFromFilename(path, GENERIC_WRITE)) &&
                SUCCEEDED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) &&
                SUCCEEDED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache)) &&
                SUCCEEDED(encoder->CreateNewFrame(&frame, nullptr)) &&
                SUCCEEDED(frame->Initialize(nullptr)) &&
                SUCCEEDED(frame->SetSize(static_cast<UINT>(width), static_cast<UINT>(height)))) {
                WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
                frame->SetPixelFormat(&format);
                const UINT stride = static_cast<UINT>(width) * 4;
                if (SUCCEEDED(frame->WritePixels(static_cast<UINT>(height), stride,
                                                 stride * static_cast<UINT>(height),
                                                 static_cast<BYTE*>(bits))) &&
                    SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit())) {
                    ok = true;
                }
            }
        }
    }
    if (bitmap != nullptr)
        DeleteObject(bitmap);
    DeleteDC(memory);
    ReleaseDC(nullptr, screen);
    return ok;
}

// ------------------------------------------------------------------ WIC 解码

bool LoadPngPremultiplied(const wchar_t* path, std::vector<std::uint8_t>* out, int* width, int* height) {
    ComPtr<IWICImagingFactory> factory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&factory)))) {
        return false;
    }
    ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(factory->CreateDecoderFromFilename(path, nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand,
                                                  &decoder))) {
        return false;
    }
    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, &frame)))
        return false;
    ComPtr<IWICFormatConverter> converter;
    if (FAILED(factory->CreateFormatConverter(&converter)))
        return false;
    if (FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone,
                                     nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
        return false;
    }
    UINT w = 0;
    UINT h = 0;
    if (FAILED(converter->GetSize(&w, &h)) || w == 0 || h == 0)
        return false;
    out->resize(static_cast<std::size_t>(w) * h * 4);
    if (FAILED(converter->CopyPixels(nullptr, w * 4, static_cast<UINT>(out->size()), out->data()))) {
        return false;
    }
    *width = static_cast<int>(w);
    *height = static_cast<int>(h);
    return true;
}

// ------------------------------------------------------------------ 测试画面

struct Canvas {
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> pixels;  // BGRA 预乘
    Rect petRect{};                    // 宠物（stage）在画布里的矩形
    Point samplePoint{};               // 保证不透明的取样点（画布坐标），用于命中/点击判据
};

/// 渐变 alpha 探针：一个柔边圆盘（0→255 的 12px 环），用来证明「逐点 alpha」而不是二值抠图。
void DrawGradientProbe(Canvas* canvas, int margin) {
    const int canvasW = canvas->width;
    const int canvasH = canvas->height;
    const int cx = margin / 2;
    const int cy = margin / 2;
    const int radius = std::max(8, margin / 3);
    const int soft = 12;
    for (int y = std::max(0, cy - radius - soft); y < std::min(canvasH, cy + radius + soft); ++y) {
        for (int x = std::max(0, cx - radius - soft); x < std::min(canvasW, cx + radius + soft); ++x) {
            const double dx = x - cx;
            const double dy = y - cy;
            const double dist = std::sqrt(dx * dx + dy * dy);
            double a = (radius + soft * 0.5 - dist) / soft;
            a = std::clamp(a, 0.0, 1.0);
            if (a <= 0.0)
                continue;
            const std::uint8_t alpha = static_cast<std::uint8_t>(std::lround(a * 255.0));
            const std::size_t index = (static_cast<std::size_t>(y) * canvasW + x) * 4;
            auto premul = [alpha](std::uint8_t value) {
                return static_cast<std::uint8_t>((value * alpha + 127) / 255);
            };
            canvas->pixels[index + 0] = premul(255);
            canvas->pixels[index + 1] = premul(160);
            canvas->pixels[index + 2] = premul(60);
            canvas->pixels[index + 3] = alpha;
        }
    }
}

/// 读整个文件（宽字符路径，走 Win32 免得 _wfopen 的编码坑）。
bool ReadWholeFile(const wchar_t* path, std::vector<std::uint8_t>* out) {
    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    LARGE_INTEGER size{};
    bool ok = false;
    if (GetFileSizeEx(file, &size) && size.QuadPart > 0 && size.QuadPart < (1LL << 30)) {
        out->resize(static_cast<std::size_t>(size.QuadPart));
        DWORD read = 0;
        ok = ReadFile(file, out->data(), static_cast<DWORD>(out->size()), &read, nullptr) != 0 &&
             read == out->size();
    }
    CloseHandle(file);
    return ok;
}

/// 用 WebPDecodeBGRA 解第一帧（直通 alpha）并预乘，铺到画布。
/// 这是 M4 的真实数据通路：libwebp 直接给 BGRA + alpha，不需要任何抠像。
bool BuildCanvasFromWebp(const wchar_t* webpPath, int canvasW, int canvasH, int petPx, Canvas* canvas) {
    std::vector<std::uint8_t> file;
    if (!ReadWholeFile(webpPath, &file))
        return false;
    int srcW = 0;
    int srcH = 0;
    std::uint8_t* decoded = WebPDecodeBGRA(file.data(), file.size(), &srcW, &srcH);
    WebPAnimDecoder* anim = nullptr;
    bool decoderOwnsBuffer = false;
    if (decoded != nullptr) {
        Emit("webp_decode=still_bgra %dx%d", srcW, srcH);
    } else {
        // 动态 WebP：WebPDecodeBGRA 只吃静图，改用 M4 要用的 WebPAnimDecoder 取第一帧。
        WebPData data{file.data(), file.size()};
        WebPAnimDecoderOptions options;
        if (!WebPAnimDecoderOptionsInit(&options))
            return false;
        options.color_mode = MODE_BGRA;
        anim = WebPAnimDecoderNew(&data, &options);
        if (anim == nullptr)
            return false;
        WebPAnimInfo info{};
        if (!WebPAnimDecoderGetInfo(anim, &info)) {
            WebPAnimDecoderDelete(anim);
            return false;
        }
        std::uint8_t* frameBuffer = nullptr;
        int timestamp = 0;
        if (!WebPAnimDecoderGetNext(anim, &frameBuffer, &timestamp)) {
            WebPAnimDecoderDelete(anim);
            return false;
        }
        decoded = frameBuffer;
        decoderOwnsBuffer = true;
        srcW = static_cast<int>(info.canvas_width);
        srcH = static_cast<int>(info.canvas_height);
        Emit("webp_decode=anim_first_frame ts=%d frames=%u %dx%d", timestamp, info.frame_count, srcW, srcH);
    }
    if (decoded == nullptr || srcW <= 0 || srcH <= 0) {
        if (anim != nullptr)
            WebPAnimDecoderDelete(anim);
        return false;
    }

    std::size_t opaque = 0;
    std::size_t partial = 0;
    std::size_t transparent = 0;
    for (std::size_t i = 0; i + 3 < static_cast<std::size_t>(srcW) * srcH * 4; i += 4) {
        const unsigned a = decoded[i + 3];
        if (a == 0) {
            ++transparent;
            decoded[i + 0] = 0;
            decoded[i + 1] = 0;
            decoded[i + 2] = 0;
            continue;
        }
        if (a == 255) {
            ++opaque;
            continue;
        }
        ++partial;
        decoded[i + 0] = static_cast<std::uint8_t>((decoded[i + 0] * a + 127) / 255);
        decoded[i + 1] = static_cast<std::uint8_t>((decoded[i + 1] * a + 127) / 255);
        decoded[i + 2] = static_cast<std::uint8_t>((decoded[i + 2] * a + 127) / 255);
    }
    Emit("webp_frame=%dx%d opaque=%zu partial=%zu transparent=%zu", srcW, srcH, opaque, partial, transparent);

    canvas->width = canvasW;
    canvas->height = canvasH;
    canvas->pixels.assign(static_cast<std::size_t>(canvasW) * canvasH * 4, 0);
    const int margin = (canvasW - petPx) / 2;
    const int stageH = petPx * kCanvasH / kStageW;
    const int bottomPad = (canvasH - stageH) / 2 - margin;
    const int stageY = margin + (bottomPad > 0 ? bottomPad : 0);
    canvas->petRect = Rect{margin, stageY, petPx, stageH};
    for (int dy = 0; dy < stageH; ++dy) {
        const int sy = std::min(srcH - 1, dy * srcH / stageH);
        const int cy = stageY + dy;
        if (cy < 0 || cy >= canvasH)
            continue;
        for (int dx = 0; dx < petPx; ++dx) {
            const int sx = std::min(srcW - 1, dx * srcW / petPx);
            const int cx = margin + dx;
            if (cx < 0 || cx >= canvasW)
                continue;
            const std::size_t from = (static_cast<std::size_t>(sy) * srcW + sx) * 4;
            const std::size_t to = (static_cast<std::size_t>(cy) * canvasW + cx) * 4;
            canvas->pixels[to + 0] = decoded[from + 0];
            canvas->pixels[to + 1] = decoded[from + 1];
            canvas->pixels[to + 2] = decoded[from + 2];
            canvas->pixels[to + 3] = decoded[from + 3];
        }
    }
    if (anim != nullptr) {
        WebPAnimDecoderDelete(anim);
    } else if (!decoderOwnsBuffer) {
        WebPFree(decoded);
    }
    DrawGradientProbe(canvas, margin);
    return true;
}

/// 取一个「保证不透明」的取样点：alpha 最大的像素（同 alpha 时取离画布中心最近的）。
Point PickSamplePoint(const Canvas& canvas) {
    int bestX = canvas.petRect.x + canvas.petRect.w / 2;
    int bestY = canvas.petRect.y + canvas.petRect.h / 2;
    unsigned bestAlpha = 0;
    long long bestDist = -1;
    const int centerX = canvas.width / 2;
    const int centerY = canvas.height / 2;
    for (int y = 0; y < canvas.height; ++y) {
        for (int x = 0; x < canvas.width; ++x) {
            const std::size_t index = (static_cast<std::size_t>(y) * canvas.width + x) * 4;
            const unsigned a = canvas.pixels[index + 3];
            if (a < 200)
                continue;
            const long long dx = x - centerX;
            const long long dy = y - centerY;
            const long long dist = dx * dx + dy * dy;
            if (a > bestAlpha || (a == bestAlpha && (bestDist < 0 || dist < bestDist))) {
                bestAlpha = a;
                bestDist = dist;
                bestX = x;
                bestY = y;
            }
        }
    }
    return Point{bestX, bestY};
}

/// 从真实素材帧构造画布：把「纯白卡片 / 纯黑边条」的连通过背景洪水填成透明
/// （仅 spike 用：仓库里 assets/webm 的 128 段素材实测无 alpha 通道，见文档「素材发现」一节）。
bool BuildCanvasFromFrame(const wchar_t* pngPath, int canvasW, int canvasH, int petPx, Canvas* canvas) {
    std::vector<std::uint8_t> src;
    int srcW = 0;
    int srcH = 0;
    if (!LoadPngPremultiplied(pngPath, &src, &srcW, &srcH))
        return false;

    auto isBackgroundCandidate = [&src, srcW](int x, int y) {
        const std::uint8_t* p = src.data() + (static_cast<std::size_t>(y) * srcW + x) * 4;
        const bool white = p[0] >= 248 && p[1] >= 248 && p[2] >= 248;
        const bool black = p[0] <= 8 && p[1] <= 8 && p[2] <= 8;
        return white || black;
    };

    std::vector<std::uint8_t> background(static_cast<std::size_t>(srcW) * srcH, 0);
    std::vector<std::pair<int, int>> stack;
    for (int x = 0; x < srcW; ++x) {
        if (isBackgroundCandidate(x, 0))
            stack.emplace_back(x, 0);
        if (isBackgroundCandidate(x, srcH - 1))
            stack.emplace_back(x, srcH - 1);
    }
    for (int y = 0; y < srcH; ++y) {
        if (isBackgroundCandidate(0, y))
            stack.emplace_back(0, y);
        if (isBackgroundCandidate(srcW - 1, y))
            stack.emplace_back(srcW - 1, y);
    }
    for (auto& entry : stack)
        background[static_cast<std::size_t>(entry.second) * srcW + entry.first] = 1;
    while (!stack.empty()) {
        const auto [x, y] = stack.back();
        stack.pop_back();
        const int dx[4] = {1, -1, 0, 0};
        const int dy[4] = {0, 0, 1, -1};
        for (int i = 0; i < 4; ++i) {
            const int nx = x + dx[i];
            const int ny = y + dy[i];
            if (nx < 0 || ny < 0 || nx >= srcW || ny >= srcH)
                continue;
            const std::size_t index = static_cast<std::size_t>(ny) * srcW + nx;
            if (background[index] != 0)
                continue;
            if (!isBackgroundCandidate(nx, ny))
                continue;
            background[index] = 1;
            stack.emplace_back(nx, ny);
        }
    }

    int minX = srcW;
    int minY = srcH;
    int maxX = -1;
    int maxY = -1;
    std::vector<std::uint8_t> pet(static_cast<std::size_t>(srcW) * srcH * 4, 0);
    for (int y = 0; y < srcH; ++y) {
        for (int x = 0; x < srcW; ++x) {
            const std::size_t index = static_cast<std::size_t>(y) * srcW + x;
            if (background[index] != 0)
                continue;
            std::memcpy(pet.data() + index * 4, src.data() + index * 4, 4);
            pet[index * 4 + 3] = 255;
            minX = std::min(minX, x);
            maxX = std::max(maxX, x);
            minY = std::min(minY, y);
            maxY = std::max(maxY, y);
        }
    }
    if (maxX < 0)
        return false;

    canvas->width = canvasW;
    canvas->height = canvasH;
    canvas->pixels.assign(static_cast<std::size_t>(canvasW) * canvasH * 4, 0);

    const int margin = (canvasW - petPx) / 2;
    const int stageH = petPx * kCanvasH / kStageW;
    const int bottomPad = (canvasH - stageH) / 2 - margin;
    const int stageY = margin + (bottomPad > 0 ? bottomPad : 0);
    canvas->petRect = Rect{margin, stageY, petPx, stageH};

    for (int dy = 0; dy < stageH; ++dy) {
        const int sy = std::min(srcH - 1, dy * srcH / stageH);
        const int cy = stageY + dy;
        if (cy < 0 || cy >= canvasH)
            continue;
        for (int dx = 0; dx < petPx; ++dx) {
            const int sx = std::min(srcW - 1, dx * srcW / petPx);
            const int cx = margin + dx;
            if (cx < 0 || cx >= canvasW)
                continue;
            const std::size_t from = (static_cast<std::size_t>(sy) * srcW + sx) * 4;
            const std::size_t to = (static_cast<std::size_t>(cy) * canvasW + cx) * 4;
            if (pet[from + 3] == 0)
                continue;
            canvas->pixels[to + 0] = pet[from + 0];
            canvas->pixels[to + 1] = pet[from + 1];
            canvas->pixels[to + 2] = pet[from + 2];
            canvas->pixels[to + 3] = 255;
        }
    }

    DrawGradientProbe(canvas, margin);
    (void)minX;
    (void)minY;
    return true;
}

// ------------------------------------------------------------------ 对拍用的辅助窗口

HWND CreatePlainWindow(const wchar_t* cls, const wchar_t* title, Rect bounds, DWORD exStyle, WNDPROC proc,
                       int* clickCounter, COLORREF fill) {
    HINSTANCE instance = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = proc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = CreateSolidBrush(fill);
    wc.lpszClassName = cls;
    RegisterClassExW(&wc);  // 已注册时返回 0 + ERROR_CLASS_ALREADY_EXISTS，无副作用
    HWND hwnd = CreateWindowExW(exStyle, cls, title, WS_POPUP, bounds.x, bounds.y, bounds.w, bounds.h,
                                nullptr, nullptr, instance, nullptr);
    if (hwnd != nullptr) {
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(clickCounter));
        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
    }
    return hwnd;
}

int gBackdropClicks = 0;

LRESULT CALLBACK BackdropProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_LBUTTONDOWN) {
        int* counter = reinterpret_cast<int*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (counter != nullptr)
            ++(*counter);
        return 0;
    }
    if (msg == WM_NCHITTEST)
        return HTCLIENT;
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT CALLBACK DisturberProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

int ZOrderIndex(HWND target) {
    int index = 0;
    for (HWND h = GetTopWindow(nullptr); h != nullptr; h = GetWindow(h, GW_HWNDNEXT)) {
        if (h == target)
            return index;
        ++index;
    }
    return -1;
}

void ClickAt(POINT point) {
    SetCursorPos(point.x, point.y);
    Sleep(40);
    INPUT inputs[2] = {};
    inputs[0].type = INPUT_MOUSE;
    inputs[0].mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
    inputs[1].type = INPUT_MOUSE;
    inputs[1].mi.dwFlags = MOUSEEVENTF_LEFTUP;
    SendInput(1, &inputs[0], sizeof(INPUT));
    Sleep(60);
    SendInput(1, &inputs[1], sizeof(INPUT));
    Sleep(60);
}

// ------------------------------------------------------------------ 拖拽事件接收

struct DragStats {
    int frames = 0;
    double worstMs = 0.0;
    double elapsedMs = 0.0;
    int maxFollowError = 0;
    bool active = false;
    POINT grabPoint{};
    Rect startBounds{};
    OverlayWindow* window = nullptr;
    Canvas* canvas = nullptr;
};

class DragSink : public OverlayWindowEvents {
public:
    explicit DragSink(DragStats* stats) : stats_(stats) {}

    void OnMouseButton(int button, bool down, Point screen) override {
        if (button != 0)
            return;
        if (down) {
            stats_->active = true;
            stats_->grabPoint = POINT{screen.x, screen.y};
            stats_->startBounds = stats_->window->Bounds();
            stats_->frames = 0;
            stats_->worstMs = 0.0;
            stats_->maxFollowError = 0;
            stats_->elapsedMs = 0.0;
            begin_ = NowMs();
        } else {
            stats_->active = false;
            stats_->elapsedMs = NowMs() - begin_;
        }
    }

    void OnMouseMove(Point screen) override {
        if (!stats_->active)
            return;
        const int dx = screen.x - stats_->grabPoint.x;
        const int dy = screen.y - stats_->grabPoint.y;
        const Rect target{stats_->startBounds.x + dx, stats_->startBounds.y + dy, stats_->startBounds.w,
                          stats_->startBounds.h};
        const double t0 = NowMs();
        stats_->window->SetBounds(target);
        FrameView frame{stats_->canvas->pixels.data(), stats_->canvas->width, stats_->canvas->height,
                        stats_->canvas->width * 4};
        stats_->window->Present(frame);
        const double dt = NowMs() - t0;
        stats_->worstMs = std::max(stats_->worstMs, dt);
        ++stats_->frames;
        const Rect actual = stats_->window->Bounds();
        const int error = std::max(std::abs(actual.x - target.x), std::abs(actual.y - target.y));
        stats_->maxFollowError = std::max(stats_->maxFollowError, error);
    }

private:
    DragStats* stats_;
    double begin_ = 0.0;
};

}  // namespace

int wmain(int argc, wchar_t** argv) {
    // 控制台窗口藏起来：截图里不该出现黑色的 cmd 窗口；stdout 重定向到管道时仍然可用。
    if (HWND console = GetConsoleWindow())
        ShowWindow(console, SW_HIDE);

    int holdMs = 0;
    const wchar_t* logPath = L".scratch/spike-core.txt";
    const wchar_t* framePath = L".scratch/frame0.png";
    const wchar_t* webpPath = nullptr;
    const wchar_t* shotDir = L".scratch/shots";
    for (int i = 1; i < argc; ++i) {
        const std::wstring arg = argv[i];
        if (arg.rfind(L"--hold-ms=", 0) == 0)
            holdMs = _wtoi(arg.c_str() + 10);
        else if (arg.rfind(L"--log=", 0) == 0)
            logPath = argv[i] + 6;
        else if (arg.rfind(L"--frame=", 0) == 0)
            framePath = argv[i] + 8;
        else if (arg.rfind(L"--frame-webp=", 0) == 0)
            webpPath = argv[i] + 13;
        else if (arg.rfind(L"--shots=", 0) == 0)
            shotDir = argv[i] + 8;
    }

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    gLogPath = logPath;
    gLog = _wfopen(logPath, L"wb");
    Emit("SPIKE version=1 start");

    // ---------------- 显示器与进程 DPI ----------------
    MonitorSet monitors = EnumerateMonitors();
    Emit("monitors=%zu", monitors.descs.size());
    for (std::size_t i = 0; i < monitors.descs.size(); ++i) {
        const auto& m = monitors.descs[i];
        Emit("monitor[%zu]=bounds=(%d,%d,%d,%d) work=(%d,%d,%d,%d) dpi=%u scale=%.2f primary=%d", i,
             m.bounds.x, m.bounds.y, m.bounds.w, m.bounds.h, m.work.x, m.work.y, m.work.w, m.work.h, m.dpi,
             ScaleFromDpi(m.dpi), m.primary ? 1 : 0);
    }

    // 选目标屏：优先非主屏（有 DPI 差异的那块），没有则用主屏。
    std::size_t target = 0;
    for (std::size_t i = 0; i < monitors.descs.size(); ++i) {
        if (!monitors.descs[i].primary) {
            target = i;
            break;
        }
    }
    const MonitorDesc& screen = monitors.descs[target];
    const int configSize = 462;
    const int petPx = PhysicalSizeForConfig(configSize, screen.dpi);
    const int margin = (petPx + 1) / 2;
    const int stageH = petPx * kCanvasH / kStageW;
    const int bottomPad = stageH * (kCanvasH - 330) / kCanvasH;
    const int canvasW = petPx + margin * 2;
    const int canvasH = stageH + bottomPad + margin * 2;
    Emit("dpi_target=monitor[%zu] dpi=%u scale=%.2f config_size=%d expect_px=%d", target, screen.dpi,
         ScaleFromDpi(screen.dpi), configSize, petPx);

    Canvas canvas;
    const bool fromWebp = (webpPath != nullptr);
    const bool canvasBuilt = fromWebp ? BuildCanvasFromWebp(webpPath, canvasW, canvasH, petPx, &canvas)
                                      : BuildCanvasFromFrame(framePath, canvasW, canvasH, petPx, &canvas);
    if (!canvasBuilt) {
        Emit("error=canvas_build_failed path=%ls", fromWebp ? webpPath : framePath);
        FlushLog();
        return 1;
    }
    canvas.samplePoint = PickSamplePoint(canvas);
    Emit("frame_source=%s path=%ls sample=(%d,%d)", fromWebp ? "webp" : "png",
         fromWebp ? webpPath : framePath, canvas.samplePoint.x, canvas.samplePoint.y);
    Emit("canvas=%dx%d pet_rect=(%d,%d,%d,%d)", canvas.width, canvas.height, canvas.petRect.x,
         canvas.petRect.y, canvas.petRect.w, canvas.petRect.h);

    Rect bounds{};
    bounds.w = canvasW;
    bounds.h = canvasH;
    bounds.x = screen.work.x + (screen.work.w - canvasW) / 2;
    bounds.y = screen.work.y + screen.work.h - canvasH - 24;
    if (bounds.y < screen.work.y)
        bounds.y = screen.work.y + 24;

    HWND foregroundBefore = GetForegroundWindow();

    OverlayWindow::Options options;
    options.bounds = bounds;
    options.title = L"dsh-pet-ng dcomp spike";
    options.windowClass = L"dsh.pet.spike.overlay";
    options.topmost = true;
    options.hitThreshold = 128;
    OverlayWindow::Status status = OverlayWindow::Status::ok;
    std::wstring error;
    auto window = OverlayWindow::Create(options, &status, &error);
    if (!window) {
        Emit("error=create_failed status=%d message=%ls", static_cast<int>(status), error.c_str());
        FlushLog();
        return 2;
    }

    DragStats drag;
    drag.window = window.get();
    drag.canvas = &canvas;
    DragSink sink(&drag);
    window->SetEvents(&sink);

    FrameView frame{canvas.pixels.data(), canvas.width, canvas.height, canvas.width * 4};
    window->Present(frame);
    Pump(120);

    RECT windowRect{};
    GetWindowRect(static_cast<HWND>(window->Hwnd()), &windowRect);
    Emit("window_style=%s visible=%d", window->ExStyleString().c_str(),
         IsWindowVisible(static_cast<HWND>(window->Hwnd())) ? 1 : 0);
    Emit("window_rect=%ld,%ld,%ld,%ld dpi=%u client_origin=%d,%d", static_cast<long>(windowRect.left),
         static_cast<long>(windowRect.top), static_cast<long>(windowRect.right),
         static_cast<long>(windowRect.bottom), window->WindowDpi(), window->ClientOrigin().x,
         window->ClientOrigin().y);

    // ---------------- 逐屏 DPI/尺寸：同一窗口逐屏移动，实测物理尺寸 ----------------
    for (std::size_t i = 0; i < monitors.descs.size(); ++i) {
        const MonitorDesc& m = monitors.descs[i];
        const int px = PhysicalSizeForConfig(configSize, m.dpi);
        const int mg = (px + 1) / 2;
        const int sh = px * kCanvasH / kStageW;
        const int bp = sh * (kCanvasH - 330) / kCanvasH;
        Rect candidate{m.work.x + (m.work.w - (px + mg * 2)) / 2,
                       m.work.y + (m.work.h - (sh + bp + mg * 2)) / 2, px + mg * 2, sh + bp + mg * 2};
        window->SetBounds(candidate);
        Pump(80);
        RECT rc{};
        GetWindowRect(static_cast<HWND>(window->Hwnd()), &rc);
        const long actualPetW = static_cast<long>(rc.right - rc.left) - mg * 2;
        const bool match = actualPetW == px && rc.left == candidate.x && rc.top == candidate.y;
        Emit(
            "dpi_probe monitor[%zu] dpi=%u scale=%.2f config=%d expect_pet_px=%d actual_pet_px=%ld "
            "window_w=%ld position=(%ld,%ld) expected=(%d,%d) dpi_window=%u match=%d",
            i, m.dpi, ScaleFromDpi(m.dpi), configSize, px, actualPetW, static_cast<long>(rc.right - rc.left),
            static_cast<long>(rc.left), static_cast<long>(rc.top), candidate.x, candidate.y,
            window->WindowDpi(), match ? 1 : 0);
    }

    // 回到目标屏的交互窗口
    window->SetBounds(bounds);
    window->Present(frame);
    Pump(80);

    // ---------------- 焦点：创建/显示/移动/置顶 都不许抢焦点 ----------------
    HWND foregroundAfter = GetForegroundWindow();
    const bool focusStolen = foregroundBefore != foregroundAfter;
    Emit("focus foreground_before=0x%llX foreground_after=0x%llX stolen=%d",
         static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(foregroundBefore)),
         static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(foregroundAfter)), focusStolen ? 1 : 0);

    // ---------------- 命中测试 ----------------
    const Point origin = window->ClientOrigin();
    const Point bodyPoint{origin.x + canvas.samplePoint.x, origin.y + canvas.samplePoint.y};
    const Point cornerPoint{origin.x + 2, origin.y + 2};
    const int discR = std::max(8, margin / 3);
    const Point discEdgePoint{origin.x + margin / 2 + discR - 20, origin.y + margin / 2};
    const Point discFarPoint{origin.x + margin / 2 + discR + 24, origin.y + margin / 2};
    const Point outsidePoint{origin.x - 30, origin.y - 30};

    auto sendNcHitTest = [&window](Point p) -> long {
        return static_cast<long>(
            SendMessageW(static_cast<HWND>(window->Hwnd()), WM_NCHITTEST, 0, MAKELPARAM(p.x, p.y)));
    };
    long htBody = sendNcHitTest(bodyPoint);
    long htCorner = sendNcHitTest(cornerPoint);
    long htDiscEdge = sendNcHitTest(discEdgePoint);
    long htDiscFar = sendNcHitTest(discFarPoint);
    long htOutside = sendNcHitTest(outsidePoint);
    Emit(
        "hit_test body=(%d,%d)->%ld transparent=(%d,%d)->%ld disc_opaque=(%d,%d)->%ld "
        "disc_edge=(%d,%d)->%ld outside=(%d,%d)->%ld",
        bodyPoint.x, bodyPoint.y, htBody, cornerPoint.x, cornerPoint.y, htCorner, discEdgePoint.x,
        discEdgePoint.y, htDiscEdge, discFarPoint.x, discFarPoint.y, htDiscFar, outsidePoint.x,
        outsidePoint.y, htOutside);
    const bool hitOk = htBody == HTCLIENT && htCorner == HTTRANSPARENT && htDiscEdge == HTCLIENT &&
                       htDiscFar == HTTRANSPARENT && htOutside == HTTRANSPARENT;
    Emit("hit_test pass=%d (HTCLIENT=%d HTTRANSPARENT=%d)", hitOk ? 1 : 0, HTCLIENT, HTTRANSPARENT);

    // ---------------- 后台缓冲读回：alpha 边缘与黑帧 ----------------
    window->RequestCapture();
    window->Present(frame);
    std::vector<std::uint8_t> back;
    int backW = 0;
    int backH = 0;
    if (window->TakeCapture(&back, &backW, &backH)) {
        std::size_t transparent = 0;
        std::size_t opaque = 0;
        std::size_t partial = 0;
        std::size_t badPremul = 0;
        std::size_t colorOnTransparent = 0;
        for (std::size_t i = 0; i + 3 < back.size(); i += 4) {
            const unsigned a = back[i + 3];
            const unsigned b = back[i + 0];
            const unsigned g = back[i + 1];
            const unsigned r = back[i + 2];
            if (a == 0) {
                ++transparent;
                if ((b | g | r) != 0)
                    ++colorOnTransparent;
            } else if (a == 255) {
                ++opaque;
            } else {
                ++partial;
            }
            if (b > a || g > a || r > a)
                ++badPremul;
        }
        Emit(
            "alpha_edges size=%dx%d transparent=%zu opaque=%zu partial=%zu "
            "premultiplied_violations=%zu color_on_transparent=%zu",
            backW, backH, transparent, opaque, partial, badPremul, colorOnTransparent);

        // 渐变圆盘的横向 alpha 剖面（证明逐点 alpha，不是二值抠图）
        std::string profile;
        const int scanY = margin / 2;
        for (int dx = discR - 24; dx <= discR + 8; dx += 2) {
            const int x = margin / 2 + dx;
            if (x < 0 || x >= backW || scanY < 0 || scanY >= backH)
                continue;
            const std::size_t index = (static_cast<std::size_t>(scanY) * backW + x) * 4;
            char cell[8];
            std::snprintf(cell, sizeof(cell), "%u ", back[index + 3]);
            profile += cell;
        }
        Emit("alpha_profile disc_scanline alpha=%s", profile.c_str());
        Emit("alpha_edges pass=%d", (badPremul == 0 && colorOnTransparent == 0 && partial > 0) ? 1 : 0);
    } else {
        Emit("alpha_edges pass=0 reason=capture_failed");
    }

    // 黑帧统计：连续 60 帧里身体像素必须每帧都不透明
    int blackFrames = 0;
    const int kFrames = 60;
    for (int i = 0; i < kFrames; ++i) {
        window->RequestCapture();
        window->Present(frame);
        std::vector<std::uint8_t> pixels;
        int w = 0;
        int h = 0;
        if (!window->TakeCapture(&pixels, &w, &h)) {
            ++blackFrames;
            continue;
        }
        const int px = canvas.petRect.x + canvas.petRect.w / 2;
        const int py = canvas.petRect.y + canvas.petRect.h / 2;
        if (px < 0 || py < 0 || px >= w || py >= h) {
            ++blackFrames;
            continue;
        }
        const std::size_t index = (static_cast<std::size_t>(py) * w + px) * 4;
        if (pixels[index + 3] == 0)
            ++blackFrames;
    }
    Emit("black_frame=%d over=%d presents", blackFrames, kFrames);

    // ---------------- 置顶：正常窗在下、置顶窗扰动后看门狗复位 ----------------
    Rect backdropBounds{window->Bounds().x + 10, window->Bounds().y + 10, window->Bounds().w - 20,
                        window->Bounds().h - 20};
    HWND backdrop = CreatePlainWindow(
        L"dsh.pet.spike.backdrop", L"spike backdrop",
        Rect{origin.x - 200, origin.y - 200, window->Bounds().w + 400, window->Bounds().h + 400}, 0,
        BackdropProc, &gBackdropClicks, RGB(250, 250, 255));
    Pump(120);
    const int zPetBefore = ZOrderIndex(static_cast<HWND>(window->Hwnd()));
    const int zBackdrop = ZOrderIndex(backdrop);
    Emit("zorder pet=%d backdrop=%d pet_above_backdrop=%d", zPetBefore, zBackdrop,
         (zPetBefore >= 0 && zBackdrop >= 0 && zPetBefore < zBackdrop) ? 1 : 0);

    // 系统自己的命中测试（WindowFromPoint 走真实 WM_NCHITTEST 链路）：
    // 透明点应解析到下层窗口，身体点应解析到宠物窗。
    HWND petHwnd = static_cast<HWND>(window->Hwnd());
    const HWND hitAtTransparent = WindowFromPoint(POINT{cornerPoint.x + 8, cornerPoint.y + 8});
    const HWND hitAtBody = WindowFromPoint(POINT{bodyPoint.x, bodyPoint.y});
    Emit("window_from_point transparent->0x%llX(backdrop=%d pet=%d) body->0x%llX(pet=%d)",
         static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(hitAtTransparent)),
         hitAtTransparent == backdrop ? 1 : 0, hitAtTransparent == petHwnd ? 1 : 0,
         static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(hitAtBody)),
         hitAtBody == petHwnd ? 1 : 0);

    HWND disturber = CreatePlainWindow(L"dsh.pet.spike.disturber", L"spike disturber",
                                       Rect{window->Bounds().x + 40, window->Bounds().y + 40, 240, 240},
                                       WS_EX_TOPMOST, DisturberProc, nullptr, RGB(40, 40, 40));
    Pump(120);
    const int zPetAfterDisturb = ZOrderIndex(static_cast<HWND>(window->Hwnd()));
    const int zDisturber = ZOrderIndex(disturber);
    Emit("topmost disturb pet=%d disturber=%d pet_below_after_disturb=%d", zPetAfterDisturb, zDisturber,
         (zDisturber >= 0 && zPetAfterDisturb > zDisturber) ? 1 : 0);

    const double waitStart = NowMs();
    bool recovered = false;
    while (NowMs() - waitStart < 7000.0) {
        Pump(250);
        const int zPet = ZOrderIndex(static_cast<HWND>(window->Hwnd()));
        const int zDis = ZOrderIndex(disturber);
        if (zPet >= 0 && zDis >= 0 && zPet < zDis) {
            recovered = true;
            break;
        }
    }
    Emit("topmost reassert_latency_ms=%.0f recovered=%d reassert_count=%d", NowMs() - waitStart,
         recovered ? 1 : 0, window->TopmostReassertCount());
    if (disturber != nullptr) {
        DestroyWindow(disturber);
        disturber = nullptr;
    }
    Pump(120);

    // ---------------- 点击穿透：透明像素落到下层窗口，身体像素不外泄 ----------------
    const int clicksBefore = gBackdropClicks;
    const POINT transparentScreen{cornerPoint.x + 8, cornerPoint.y + 8};
    SetForegroundWindow(backdrop);
    Pump(120);
    const HWND foregroundBeforeTransparentClick = GetForegroundWindow();
    ClickAt(transparentScreen);
    Pump(120);
    const int clicksAfterTransparent = gBackdropClicks;
    const HWND foregroundAfterTransparentClick = GetForegroundWindow();
    Emit(
        "clickthrough transparent_point=(%d,%d) backdrop_clicks=%d->%d foreground=%llX->%llX "
        "click_reached_backdrop=%d",
        transparentScreen.x, transparentScreen.y, clicksBefore, clicksAfterTransparent,
        static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(foregroundBeforeTransparentClick)),
        static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(foregroundAfterTransparentClick)),
        (clicksAfterTransparent > clicksBefore) ? 1 : 0);

    SetForegroundWindow(backdrop);
    Pump(100);
    const int clicksBeforeBody = gBackdropClicks;
    ClickAt(POINT{bodyPoint.x, bodyPoint.y});
    Pump(150);
    const int clicksAfterBody = gBackdropClicks;
    Emit(
        "clickthrough body_point=(%d,%d) backdrop_clicks=%d->%d body_click_absorbed=%d "
        "foreground_is_pet=%d",
        bodyPoint.x, bodyPoint.y, clicksBeforeBody, clicksAfterBody,
        (clicksAfterBody == clicksBeforeBody) ? 1 : 0,
        GetForegroundWindow() == static_cast<HWND>(window->Hwnd()) ? 1 : 0);

    // ---------------- 合成拖拽：帧率/最差帧 ----------------
    const Rect startBounds = window->Bounds();
    int syntheticFrames = 0;
    double worstSyntheticMs = 0.0;
    const double syntheticStart = NowMs();
    for (int i = 0; i < 180; ++i) {
        const double t0 = NowMs();
        const Rect slide{startBounds.x + (i % 60) * 4, startBounds.y, startBounds.w, startBounds.h};
        window->SetBounds(slide);
        window->Present(frame);
        const double dt = NowMs() - t0;
        worstSyntheticMs = std::max(worstSyntheticMs, dt);
        ++syntheticFrames;
    }
    const double syntheticElapsed = NowMs() - syntheticStart;
    Emit("drag_fps synthetic frames=%d elapsed_ms=%.0f fps=%.1f worst_frame_ms=%.1f", syntheticFrames,
         syntheticElapsed, syntheticFrames * 1000.0 / std::max(syntheticElapsed, 0.001), worstSyntheticMs);
    window->SetBounds(startBounds);
    window->Present(frame);
    Pump(80);

    // ---------------- 真实拖拽：SendInput 按住身体拖 120px ----------------
    SetCursorPos(bodyPoint.x, bodyPoint.y);
    Pump(80);
    INPUT down[1] = {};
    down[0].type = INPUT_MOUSE;
    down[0].mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
    SendInput(1, down, sizeof(INPUT));
    const double realDragStart = NowMs();
    for (int i = 0; i < 40; ++i) {
        SetCursorPos(bodyPoint.x + i * 3, bodyPoint.y + (i % 8));
        Pump(8);
    }
    INPUT up[1] = {};
    up[0].type = INPUT_MOUSE;
    up[0].mi.dwFlags = MOUSEEVENTF_LEFTUP;
    SendInput(1, up, sizeof(INPUT));
    const double realDragElapsed = NowMs() - realDragStart;
    const Rect afterDrag = window->Bounds();
    Emit(
        "drag_real frames=%d elapsed_ms=%.0f fps=%.1f worst_frame_ms=%.1f "
        "max_follow_error_px=%d moved=(%d,%d)->(%d,%d) foreground_stolen=%d",
        drag.frames, realDragElapsed, drag.frames * 1000.0 / std::max(realDragElapsed, 0.001), drag.worstMs,
        drag.maxFollowError, startBounds.x, startBounds.y, afterDrag.x, afterDrag.y,
        GetForegroundWindow() == static_cast<HWND>(window->Hwnd()) ? 1 : 0);

    // 拖完放回原位，便于截图
    window->SetBounds(startBounds);
    window->Present(frame);
    Pump(100);

    // ---------------- 截图 ----------------
    CreateDirectoryW(shotDir, nullptr);
    {
        RECT shot{window->Bounds().x - 40, window->Bounds().y - 40,
                  window->Bounds().x + window->Bounds().w + 40, window->Bounds().y + window->Bounds().h + 40};
        const std::wstring overBackdrop = std::wstring(shotDir) + L"\\overlay-over-backdrop.png";
        Emit("shot %ls ok=%d", overBackdrop.c_str(), SavePng(overBackdrop.c_str(), shot) ? 1 : 0);
        ShowWindow(backdrop, SW_HIDE);
        Pump(200);
        const std::wstring overDesktop = std::wstring(shotDir) + L"\\overlay-over-desktop.png";
        Emit("shot %ls ok=%d", overDesktop.c_str(), SavePng(overDesktop.c_str(), shot) ? 1 : 0);
        ShowWindow(backdrop, SW_SHOWNOACTIVATE);
        Pump(120);
    }

    // ---------------- 汇总 ----------------
    Emit("window=WS_EX_NOREDIRECTIONBITMAP+TOOLWINDOW+NOACTIVATE (WS_POPUP)");
    Emit("dpi=%u%% monitors=%zu hit_test=%s topmost=%s focus_steal=%d", screen.dpi * 100 / 96,
         monitors.descs.size(), hitOk ? "HTTRANSPARENT" : "fail", recovered ? "pass" : "fail",
         focusStolen ? 1 : 0);
    Emit("SPIKE done lines=%zu", gLines.size());
    FlushLog();

    if (holdMs > 0) {
        Emit("hold_ms=%d hwnd=%lld", holdMs,
             static_cast<long long>(reinterpret_cast<uintptr_t>(window->Hwnd())));
        FlushLog();
        Pump(holdMs);
    }

    window->Destroy();
    if (backdrop != nullptr)
        DestroyWindow(backdrop);
    if (gLog != nullptr)
        std::fclose(gLog);
    CoUninitialize();
    return 0;
}
