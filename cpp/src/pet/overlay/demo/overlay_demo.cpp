// SPDX-License-Identifier: MIT
// M5b/M6b 验收工装：把「宠物帧 + 气泡 + 菜单 + 悬浮提示」合成到**真实 OverlayWindow** 上，
// 用 platform 的 RequestCapture/TakeCapture 读回 DComp 后台缓冲写 PNG，并输出像素抽检报告。
//
// 跑法（WSL → cmd.exe，见 docs/spikes/overlay-compose.md 的复拍命令）：
//   dsh-pet-overlay-demo.exe --assets D:/dsh-pet-standalone-cpp/assets \
//       --frame assets/webp/<动作>.webp --shot docs/spikes/overlay-compose.png --log
//       .scratch/overlay-demo.log
//
// 只做测量与自证，不在产品运行路径里。
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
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
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>
#include <wincodec.h>

#include <wrl/client.h>

#ifdef DSH_OVERLAY_DEMO_WEBP
#include <webp/demux.h>
#endif

#include <dsh/pet/overlay/frame_composer.h>
#include <dsh/platform/overlay_window.h>

using Microsoft::WRL::ComPtr;
using namespace dsh::pet::overlay;

namespace platform = dsh::platform;

namespace {

FILE* gLog = nullptr;
std::vector<std::string> gLines;

void Emit(const char* format, ...) {
    char buffer[2048];
    va_list args;
    va_start(args, format);
    std::vsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);
    gLines.emplace_back(buffer);
    std::printf("%s\n", buffer);
}

void FlushLog() {
    if (gLog == nullptr)
        return;
    std::rewind(gLog);
    for (const std::string& line : gLines) {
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
    MSG message;
    while (NowMs() < until) {
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        Sleep(1);
    }
}

std::wstring Utf8ToWide(std::string_view text) {
    if (text.empty())
        return std::wstring();
    const int needed =
        MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (needed <= 0)
        return std::wstring();
    std::wstring out(static_cast<std::size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), needed);
    return out;
}

bool ReadFileBytes(const std::string& path, std::vector<std::uint8_t>* out) {
    // 一律走宽字符路径：素材目录是 CJK 文件名，ANSI 的 fopen 在 CP936/UTF-8 混用时会打不开。
    FILE* file = nullptr;
    const std::wstring widePath = Utf8ToWide(path);
    if (_wfopen_s(&file, widePath.c_str(), L"rb") != 0 || file == nullptr)
        return false;
    std::fseek(file, 0, SEEK_END);
    const long size = std::ftell(file);
    std::fseek(file, 0, SEEK_SET);
    if (size <= 0) {
        std::fclose(file);
        return false;
    }
    out->resize(static_cast<std::size_t>(size));
    const std::size_t read = std::fread(out->data(), 1, out->size(), file);
    std::fclose(file);
    return read == out->size();
}

/// 解码宠物帧：.webp 走 libwebp 的动图 demux（保留 alpha，取第一帧），其余走 WIC。
/// 输出统一为**非预乘 BGRA**（WebP/WIC 都是直通 alpha，交给合成器乘）。
bool LoadPetFrame(const std::string& path, std::vector<std::uint8_t>* pixels, int* width, int* height,
                  std::string* note) {
    const bool wantWebp = path.size() >= 5 && (path.compare(path.size() - 5, 5, ".webp") == 0 ||
                                               path.compare(path.size() - 5, 5, ".WEBP") == 0);
#ifdef DSH_OVERLAY_DEMO_WEBP
    if (wantWebp) {
        std::vector<std::uint8_t> bytes;
        if (!ReadFileBytes(path, &bytes)) {
            *note = "cannot read webp file";
            return false;
        }
        WebPData data{bytes.data(), bytes.size()};
        WebPAnimDecoderOptions options;
        if (!WebPAnimDecoderOptionsInit(&options)) {
            *note = "WebPAnimDecoderOptionsInit failed";
            return false;
        }
        options.color_mode = MODE_BGRA;
        options.use_threads = 0;
        WebPAnimDecoder* decoder = WebPAnimDecoderNew(&data, &options);
        if (decoder == nullptr) {
            *note = "WebPAnimDecoderNew failed";
            return false;
        }
        WebPAnimInfo info{};
        bool ok = WebPAnimDecoderGetInfo(decoder, &info) != 0;
        std::uint8_t* buffer = nullptr;
        int timestamp = 0;
        ok = ok && WebPAnimDecoderGetNext(decoder, &buffer, &timestamp) != 0;
        if (ok && buffer != nullptr) {
            *width = static_cast<int>(info.canvas_width);
            *height = static_cast<int>(info.canvas_height);
            const std::size_t size =
                static_cast<std::size_t>(*width) * static_cast<std::size_t>(*height) * 4u;
            pixels->assign(buffer, buffer + size);
            *note = "webp demux frame 0 (libwebp, MODE_BGRA)";
        } else {
            *note = "WebPAnimDecoderGetNext failed";
        }
        WebPAnimDecoderDelete(decoder);
        return ok;
    }
#else
    if (wantWebp) {
        *note = "built without libwebp; pass a PNG frame instead";
        return false;
    }
#endif

    ComPtr<IWICImagingFactory> wic;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(wic.GetAddressOf())))) {
        *note = "WIC factory unavailable";
        return false;
    }
    const std::wstring widePath = Utf8ToWide(path);
    ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(wic->CreateDecoderFromFilename(widePath.c_str(), nullptr, GENERIC_READ,
                                              WICDecodeMetadataCacheOnLoad, decoder.GetAddressOf()))) {
        *note = "WIC decoder failed (not an image?)";
        return false;
    }
    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, frame.GetAddressOf()))) {
        *note = "WIC GetFrame failed";
        return false;
    }
    ComPtr<IWICFormatConverter> converter;
    if (FAILED(wic->CreateFormatConverter(converter.GetAddressOf())) ||
        FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone,
                                     nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
        *note = "WIC pixel format conversion failed";
        return false;
    }
    UINT w = 0;
    UINT h = 0;
    if (FAILED(converter->GetSize(&w, &h)) || w == 0 || h == 0) {
        *note = "WIC image has zero size";
        return false;
    }
    const UINT stride = w * 4u;
    pixels->assign(static_cast<std::size_t>(stride) * h, 0);
    if (FAILED(converter->CopyPixels(nullptr, stride, static_cast<UINT>(pixels->size()), pixels->data()))) {
        *note = "WIC CopyPixels failed";
        return false;
    }
    *width = static_cast<int>(w);
    *height = static_cast<int>(h);
    *note = "WIC decode (png/jpg)";
    return true;
}

std::string WideToUtf8(const std::wstring& text) {
    if (text.empty())
        return std::string();
    const int needed = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (needed <= 1)
        return std::string();
    std::string out(static_cast<std::size_t>(needed - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, out.data(), needed, nullptr, nullptr);
    return out;
}

/// 默认宠物帧：优先 assets/webp/可爱.webp（真实素材，含 alpha），否则取目录里第一个 .webp。
/// 走 FindFirstFileW 而不是命令行参数：cmd.exe 的控制台代码页会把 CJK 路径参数弄坏。
std::string PickDefaultFrame(const std::string& assetsDir) {
    const std::wstring pattern = Utf8ToWide(assetsDir + "/webp/*.webp");
    WIN32_FIND_DATAW data{};
    HANDLE find = FindFirstFileW(pattern.c_str(), &data);
    if (find == INVALID_HANDLE_VALUE)
        return std::string();
    // 鲸娘-待机眨眼.webp（内置待机池唯一动作）——真实素材，带 alpha。
    const std::wstring preferred =
        Utf8ToWide("\xE9\xB2\xB8\xE5\xA8\x98-\xE5\xBE\x85\xE6\x9C\xBA\xE7\x9C\xA8\xE7\x9C\xBC.webp");
    std::wstring first;
    std::wstring match;
    do {
        if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0)
            continue;
        if (first.empty())
            first = data.cFileName;
        if (data.cFileName == preferred) {
            match = data.cFileName;
            break;
        }
    } while (FindNextFileW(find, &data) != FALSE);
    FindClose(find);
    if (match.empty())
        match = first;
    if (match.empty())
        return std::string();
    return assetsDir + "/webp/" + WideToUtf8(match);
}

bool WritePng(const std::string& path, const std::vector<std::uint8_t>& pixels, int width, int height) {
    ComPtr<IWICImagingFactory> wic;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(wic.GetAddressOf())))) {
        return false;
    }
    const std::wstring widePath = Utf8ToWide(path);
    ComPtr<IWICStream> stream;
    if (FAILED(wic->CreateStream(stream.GetAddressOf())) ||
        FAILED(stream->InitializeFromFilename(widePath.c_str(), GENERIC_WRITE))) {
        return false;
    }
    ComPtr<IWICBitmapEncoder> encoder;
    if (FAILED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.GetAddressOf())) ||
        FAILED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache))) {
        return false;
    }
    ComPtr<IWICBitmapFrameEncode> frame;
    if (FAILED(encoder->CreateNewFrame(frame.GetAddressOf(), nullptr)) ||
        FAILED(frame->Initialize(nullptr))) {
        return false;
    }
    frame->SetSize(static_cast<UINT>(width), static_cast<UINT>(height));
    WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
    if (FAILED(frame->SetPixelFormat(&format)))
        return false;
    const UINT stride = static_cast<UINT>(width) * 4u;
    if (FAILED(frame->WritePixels(static_cast<UINT>(height), stride, static_cast<UINT>(pixels.size()),
                                  const_cast<BYTE*>(pixels.data())))) {
        return false;
    }
    if (FAILED(frame->Commit()) || FAILED(encoder->Commit()))
        return false;
    return true;
}

std::vector<std::uint8_t> CaptureOrFallback(std::vector<std::uint8_t>* capture, int* capW, int* capH,
                                            const std::vector<std::uint8_t>& composed, int width,
                                            int height) {
    if (capture != nullptr && !capture->empty() && *capW == width && *capH == height)
        return *capture;
    return composed;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    std::string assetsDir = "D:/dsh-pet-standalone-cpp/assets";
    std::string framePath;
    std::string shotPath = "docs/spikes/overlay-compose.png";
    std::string logPath = ".scratch/overlay-demo.log";
    int aliveMs = 4000;
    for (int i = 1; i < argc; ++i) {
        const std::wstring arg = argv[i];
        auto value = [&](std::string* out) {
            if (i + 1 >= argc)
                return false;
            const std::wstring wide = argv[++i];
            const int needed =
                WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), -1, nullptr, 0, nullptr, nullptr);
            out->assign(static_cast<std::size_t>(needed > 0 ? needed - 1 : 0), '\0');
            if (needed > 1)
                WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), -1, out->data(), needed, nullptr, nullptr);
            return true;
        };
        if (arg == L"--assets") {
            value(&assetsDir);
        } else if (arg == L"--frame") {
            value(&framePath);
        } else if (arg == L"--shot") {
            value(&shotPath);
        } else if (arg == L"--log") {
            value(&logPath);
        } else if (arg == L"--alive-ms") {
            std::string text;
            if (value(&text))
                aliveMs = std::max(0, std::atoi(text.c_str()));
        }
    }
    if (framePath.empty())
        framePath = PickDefaultFrame(assetsDir);

    if (fopen_s(&gLog, logPath.c_str(), "w") != 0)
        gLog = nullptr;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    std::vector<std::uint8_t> petPixels;
    int petWidth = 0;
    int petHeight = 0;
    std::string frameNote;
    const bool frameOk = LoadPetFrame(framePath, &petPixels, &petWidth, &petHeight, &frameNote);
    Emit("frame_path=%s", framePath.c_str());
    Emit("frame_load=%s (%s) size=%dx%d", frameOk ? "ok" : "failed", frameNote.c_str(), petWidth, petHeight);
    if (!frameOk) {
        Emit("result=FAILED (no pet frame)");
        FlushLog();
        return 1;
    }

    FrameComposerOptions options;
    options.fontFileUtf8 =
        assetsDir +
        "/fonts/\xE4\xB8\x8A\xE9\xA6\x96\xE8\xBD\xAF\xE7\xB3\x96\xE4\xBD\x93.ttf";  // 上首软糖体.ttf
    options.memesDirUtf8 = assetsDir + "/memes";
    std::string error;
    std::unique_ptr<FrameComposer> composer = FrameComposer::Create(options, &error);
    if (composer == nullptr) {
        Emit("composer_create=failed (%s)", error.c_str());
        Emit("result=FAILED");
        FlushLog();
        return 1;
    }

    // 窗口几何与 app::ComputeStageMetrics 的默认配置一致（size=462, 屏缩放 1.0）：
    //   height=259.875→260, bottomPad=21.656→22, 窗口 924×ceil(743.53)=744，宠物盒在 (231,231)。
    const int windowW = 924;
    const int windowH = 744;
    const platform::Rect petRect{231, 231, 462, 260};
    const int bottomPad = 22;

    platform::OverlayWindow::Options windowOptions;
    windowOptions.bounds = platform::Rect{200, 120, windowW, windowH};
    windowOptions.title = L"dsh-pet-ng overlay compose demo";
    platform::OverlayWindow::Status status = platform::OverlayWindow::Status::ok;
    std::wstring windowError;
    std::unique_ptr<platform::OverlayWindow> window =
        platform::OverlayWindow::Create(windowOptions, &status, &windowError);
    if (window == nullptr) {
        Emit("overlay_window=create_failed status=%d", static_cast<int>(status));
        Emit("result=FAILED");
        FlushLog();
        return 1;
    }
    window->SetBounds(windowOptions.bounds);
    Emit("overlay_window=%dx%d at (%d,%d) exstyle=%s dpi=%u canvas_mode=%d", window->Bounds().w,
         window->Bounds().h, window->Bounds().x, window->Bounds().y, window->ExStyleString().c_str(),
         window->WindowDpi(), window->CanvasMode());

    ComposeInput input;
    input.canvas = platform::Rect{0, 0, windowW, windowH};
    input.petRect = petRect;
    input.bottomPad = bottomPad;
    input.pet = PetFrame{petPixels.data(), petWidth, petHeight, petWidth * 4, false};
    input.bubble.text = "\xE6\xAD\xA3\xE5\x9C\xA8\xE8\xB7\x91\xE6\xB5\x8B\xE8\xAF\x95";  // 正在跑测试
    input.bubble.subtext =
        "\xE5\x83\x8F\xE7\xB4\xA0\xE9\xB2\xB8\xE5\xA8\x98 \xC2\xB7 working";  // 像素鲸娘 · working
    input.bubble.memeName = "\xE5\x8F\xAF\xE7\x88\xB1";                       // 可爱
    input.menu = {MenuItem{"Open settings", 1, true}, MenuItem{"Chat", 2, true},
                  MenuItem{"Reload config", 3, true}, MenuItem{"Idle", 4, true},
                  MenuItem{"Turn left", 5, true},     MenuItem{"Quit", 6, true}};
    input.menuAnchor = platform::Point{petRect.x + petRect.w - 40, petRect.y + bottomPad + 40};
    input.menuHighlight = 1;
    input.tooltip.text = "\xE5\x83\x8F\xE7\xB4\xA0\xE9\xB2\xB8\xE5\xA8\x98";  // 像素鲸娘
    input.tooltip.cursor = platform::Point{input.menuAnchor.x + 260, input.menuAnchor.y + 120};
    input.tooltipVisible = true;
    input.screenClip = input.canvas;

    std::vector<std::uint8_t> composed;
    int composedW = 0;
    int composedH = 0;
    if (!composer->Compose(input, &composed, &composedW, &composedH)) {
        Emit("compose=failed");
        Emit("result=FAILED");
        FlushLog();
        return 1;
    }
    Emit("compose=ok canvas=%dx%d bytes=%zu font_family=%s bundled_font=%s", composedW, composedH,
         composed.size(), composer->FontFamily().c_str(), composer->UsingBundledFont() ? "yes" : "no");

    platform::FrameView view;
    view.bgra = composed.data();
    view.width = composedW;
    view.height = composedH;
    view.stride = composedW * 4;
    view.hasAlpha = true;
    if (!window->Present(view)) {
        Emit("present=1 failed");
        Emit("result=FAILED");
        FlushLog();
        return 1;
    }
    window->RequestCapture();
    if (!window->Present(view)) {
        Emit("present=2 failed");
        Emit("result=FAILED");
        FlushLog();
        return 1;
    }
    std::vector<std::uint8_t> captured;
    int captureW = 0;
    int captureH = 0;
    const bool captureOk = window->TakeCapture(&captured, &captureW, &captureH);
    Emit("capture=%s size=%dx%d", captureOk ? "ok" : "failed", captureW, captureH);

    const std::vector<std::uint8_t> evidence =
        CaptureOrFallback(&captured, &captureW, &captureH, composed, windowW, windowH);
    const int evidenceW = evidence.size() == composed.size() ? composedW : windowW;
    const int evidenceH = evidence.size() == composed.size() ? composedH : windowH;
    if (!WritePng(shotPath, evidence, evidenceW, evidenceH)) {
        Emit("shot_write=failed path=%s", shotPath.c_str());
    } else {
        Emit("shot=%s size=%dx%d", shotPath.c_str(), evidenceW, evidenceH);
    }

    // ---- 像素抽检（全部基于真实读回的 DComp 后台缓冲）----
    auto pixelAt = [&](int x, int y, int channel) -> int {
        if (x < 0 || y < 0 || x >= evidenceW || y >= evidenceH)
            return -1;
        const std::size_t index = (static_cast<std::size_t>(y) * static_cast<std::size_t>(evidenceW) +
                                   static_cast<std::size_t>(x)) *
                                      4u +
                                  static_cast<std::size_t>(channel);
        return evidence[index];
    };
    const BubbleLayout& bubble = composer->Bubble();
    const int panelProbeInset = 10;  // 面板实心区（避开圆角）
    int bubbleFillAlpha = -1;
    int bubbleEdgeAlpha = -1;
    int bubblePartial = 0;
    int bubbleMinAlpha = 255;
    int bubbleMaxAlpha = 0;
    if (bubble.visible) {
        bubbleFillAlpha = pixelAt(bubble.panel.x + bubble.panel.w / 2, bubble.panel.y + 3, 3);
        bubbleEdgeAlpha = pixelAt(bubble.panel.x + 1, bubble.panel.y + 1, 3);  // 圆角抗锯齿处
        for (int y = bubble.panel.y; y < bubble.panel.y + bubble.panel.h; ++y) {
            for (int x = bubble.panel.x; x < bubble.panel.x + bubble.panel.w; ++x) {
                const int alpha = pixelAt(x, y, 3);
                if (alpha > 0 && alpha < 255)
                    ++bubblePartial;
                bubbleMinAlpha = std::min(bubbleMinAlpha, alpha);
                bubbleMaxAlpha = std::max(bubbleMaxAlpha, alpha);
            }
        }
    }
    Emit("probe bubble_rect=(%d,%d,%d,%d)", bubble.panel.x, bubble.panel.y, bubble.panel.w, bubble.panel.h);
    Emit("probe bubble_fill_alpha=%d (expect ~235 = rgba(255,255,255,.92))", bubbleFillAlpha);
    Emit("probe bubble_edge_alpha=%d (圆角抗锯齿处，1..254 表示预乘半透明边)", bubbleEdgeAlpha);
    Emit("probe bubble_straight_edge_alpha=%d (直边内侧)",
         bubble.visible ? pixelAt(bubble.panel.x, bubble.panel.y + bubble.panel.h / 2, 3) : -1);
    Emit("probe subtext_alpha=%d (次要行仍落在白底上)",
         (!bubble.subLine.empty() && bubble.subRect.w > 0)
             ? pixelAt(bubble.subRect.x + 2, bubble.subRect.y + bubble.subRect.h / 2, 3)
             : -1);
    Emit("probe bubble_partial_pixels=%d min=%d max=%d", bubblePartial, bubbleMinAlpha, bubbleMaxAlpha);

    // 文字对比度：在正文首行区域内找最暗像素，和面板底色做 WCAG 相对亮度比。
    double contrast = 0.0;
    if (!bubble.lines.empty() && bubble.content.w > 0) {
        int darkest = 255 * 3;
        int darkR = 0;
        int darkG = 0;
        int darkB = 0;
        const int lineHeight = static_cast<int>(std::lround(bubble.metrics.lineHeight));
        for (int y = bubble.content.y; y < bubble.content.y + lineHeight; ++y) {
            for (int x = bubble.content.x; x < bubble.content.x + bubble.content.w; ++x) {
                const int b = pixelAt(x, y, 0);
                const int g = pixelAt(x, y, 1);
                const int r = pixelAt(x, y, 2);
                const int alpha = pixelAt(x, y, 3);
                if (alpha != 255)
                    continue;
                const int sum = r + g + b;
                if (sum < darkest) {
                    darkest = sum;
                    darkR = r;
                    darkG = g;
                    darkB = b;
                }
            }
        }
        auto linear = [](int channel) {
            const double value = static_cast<double>(channel) / 255.0;
            return value <= 0.03928 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
        };
        auto luminance = [&](int r, int g, int b) {
            return 0.2126 * linear(r) + 0.7152 * linear(g) + 0.0722 * linear(b);
        };
        const double textLum = luminance(darkR, darkG, darkB);
        const double bgLum = luminance(235, 235, 235);  // 0.92 白底合成到透明后的颜色
        const double lighter = std::max(textLum, bgLum);
        const double darker = std::min(textLum, bgLum);
        contrast = (lighter + 0.05) / (darker + 0.05);
        Emit("probe text_darkest_rgb=(%d,%d,%d) text_contrast=%.2f:1", darkR, darkG, darkB, contrast);
    }

    Emit("probe pet_center_alpha=%d (宠物帧不透明)",
         pixelAt(petRect.x + petRect.w / 2, petRect.y + bottomPad + petRect.h / 2, 3));
    Emit("probe canvas_corner_alpha=%d (窗口角落必须逐像素透明)", pixelAt(2, 2, 3));
    Emit("probe menu_fill_alpha=%d (expect ~250 = rgba(255,255,255,.98))",
         composer->Menu().visible ? pixelAt(composer->Menu().panel.x + 3, composer->Menu().panel.y + 3, 3)
                                  : -1);

    // 命中判定（透明像素穿透 / 气泡与菜单可点）——用 platform 的逐像素命中。
    const int hitTransparent =
        window->HitTest(platform::Point{window->Bounds().x + 2, window->Bounds().y + 2});
    const int hitPet =
        window->HitTest(platform::Point{window->Bounds().x + petRect.x + petRect.w / 2,
                                        window->Bounds().y + petRect.y + bottomPad + petRect.h / 2});
    const int hitBubble =
        window->HitTest(platform::Point{window->Bounds().x + bubble.panel.x + bubble.panel.w / 2,
                                        window->Bounds().y + bubble.panel.y + panelProbeInset});
    Emit("hit_test transparent_corner=%d pet=%d bubble=%d (HTTRANSPARENT=-1, HTCLIENT=1)", hitTransparent,
         hitPet, hitBubble);

    Emit("menu_hit_row1=%d (期望 actionId=2)",
         composer->HitTestMenu(
             platform::Point{composer->Menu().rows[1].rect.x + 6, composer->Menu().rows[1].rect.y + 6}));
    Emit("overlay_redraws=%lld", composer->OverlayRedraws());

    // 让窗口在桌面上真实显示一会儿（可配合 PowerShell 截全屏作旁证）。
    Pump(aliveMs);

    const bool ok = captureOk && bubbleFillAlpha >= 200 && bubble.visible && pixelAt(2, 2, 3) == 0;
    Emit("result=%s", ok ? "OK" : "CHECK");
    FlushLog();
    window->Destroy();
    CoUninitialize();
    return ok ? 0 : 2;
}
