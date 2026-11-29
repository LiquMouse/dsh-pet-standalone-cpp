// SPDX-License-Identifier: MIT
// FrameComposer 的 Direct2D/DirectWrite 实现。
//
// 结构：
//   - 宠物帧：纯 CPU NEAREST 贴图（compose_geometry.cpp），每帧重贴（动画本来就在变）；
//   - 气泡/菜单/提示：画进**独立的 WIC 位图**（预乘 BGRA，与画布等大），只在内容变化时重画，
//     然后按覆盖层脏矩形做一次预乘 alpha 的 over 合成；
//   - 输出：与窗口等大的预乘 BGRA 画布，交给 OverlayWindow::Present。
//
// 为什么覆盖层单独一层而不是每帧全量 D2D 重画：
//   1) 稳态（动画播放中、气泡不变）每帧只做一次 memset + 一次 NEAREST 贴图 + 一次脏矩形合成；
//   2) 文本排版/度量是重活，按内容哈希缓存后每秒最多重画几十次（气泡文字变化频率远低于 24fps）；
//   3) 透明区域的 alpha 只来自宠物帧，命中掩码（OverlayWindow 逐像素判定）不会被覆盖层干扰。
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "dsh/pet/overlay/frame_composer.h"
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <d2d1.h>
#include <dwrite.h>
#include <dwrite_3.h>
#include <objbase.h>
#include <string>
#include <unordered_map>
#include <vector>
#include <wincodec.h>

#include <wrl/client.h>

#include "dsh/pet/overlay/compose_geometry.h"

using Microsoft::WRL::ComPtr;

namespace dsh::pet::overlay {
namespace {

// ------------------------------------------------------------------ 小工具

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

D2D1_COLOR_F Color(float r, float g, float b, float a) {
    return D2D1::ColorF(r, g, b, a);
}

// 颜色口径（与 docs/spikes/overlay-compose.md 的对照表一致）：
//   气泡底 rgba(255,255,255,.92) / 文字 #2b2b2b / 次要行 rgba(43,43,43,.6)
//   提示底 rgba(255,255,255,.96) / 边框 rgba(0,0,0,.12) / 文字 #1f1f1f
//   菜单底 rgba(255,255,255,.98) / 边框 rgba(0,0,0,.12) / 高亮 rgba(43,99,255,.14) / 文字 #2b2b2b
D2D1_COLOR_F BubbleFill() {
    return Color(1.0f, 1.0f, 1.0f, 0.92f);
}
D2D1_COLOR_F BubbleText() {
    return Color(43.0f / 255.0f, 43.0f / 255.0f, 43.0f / 255.0f, 1.0f);
}
D2D1_COLOR_F BubbleSubText() {
    return Color(43.0f / 255.0f, 43.0f / 255.0f, 43.0f / 255.0f, 0.6f);
}
D2D1_COLOR_F TooltipFill() {
    return Color(1.0f, 1.0f, 1.0f, 0.96f);
}
D2D1_COLOR_F TooltipText() {
    return Color(31.0f / 255.0f, 31.0f / 255.0f, 31.0f / 255.0f, 1.0f);
}
D2D1_COLOR_F MenuFill() {
    return Color(1.0f, 1.0f, 1.0f, 0.98f);
}
D2D1_COLOR_F MenuBorder() {
    return Color(0.0f, 0.0f, 0.0f, 0.12f);
}
D2D1_COLOR_F MenuHighlight() {
    return Color(43.0f / 255.0f, 99.0f / 255.0f, 1.0f, 0.14f);
}
D2D1_COLOR_F MenuText() {
    return Color(43.0f / 255.0f, 43.0f / 255.0f, 43.0f / 255.0f, 1.0f);
}

D2D1_RECT_F RectF(const platform::Rect& r) {
    return D2D1::RectF(static_cast<float>(r.x), static_cast<float>(r.y), static_cast<float>(r.x + r.w),
                       static_cast<float>(r.y + r.h));
}

// ------------------------------------------------------------------ 内容哈希（决定覆盖层是否重画）

inline constexpr std::uint64_t kHashOffset = 1469598103934665603ull;
inline constexpr std::uint64_t kHashPrime = 1099511628211ull;

void HashBytes(std::uint64_t* hash, const void* data, std::size_t size) {
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    for (std::size_t i = 0; i < size; ++i) {
        *hash ^= bytes[i];
        *hash *= kHashPrime;
    }
}

void HashInt(std::uint64_t* hash, long long value) {
    HashBytes(hash, &value, sizeof(value));
}

void HashDouble(std::uint64_t* hash, double value) {
    // 量化到 1/1024 像素，避免浮点尾巴导致无意义重画。
    const long long quantized = static_cast<long long>(std::llround(value * 1024.0));
    HashInt(hash, quantized);
}

void HashString(std::uint64_t* hash, const std::string& value) {
    HashInt(hash, static_cast<long long>(value.size()));
    HashBytes(hash, value.data(), value.size());
}

void HashRect(std::uint64_t* hash, const platform::Rect& r) {
    HashInt(hash, r.x);
    HashInt(hash, r.y);
    HashInt(hash, r.w);
    HashInt(hash, r.h);
}

void HashPoint(std::uint64_t* hash, platform::Point p) {
    HashInt(hash, p.x);
    HashInt(hash, p.y);
}

}  // namespace

// ------------------------------------------------------------------ Impl

struct FrameComposer::Impl {
    FrameComposerOptions options;
    bool comInitialized = false;

    ComPtr<ID2D1Factory> d2dFactory;
    ComPtr<IDWriteFactory> dwrite;
    ComPtr<IWICImagingFactory> wic;

    // 内嵌字体（可选）：加载失败时 fontFamily 回落系统字体，fontNote 记录原因（不静默）。
    ComPtr<IDWriteFontCollection> fontCollection;
    ComPtr<IDWriteFontCollection> bundledCollection;
    std::wstring fontFamilyWide;
    std::wstring bundledFamilyWide;
    std::string fontFamily = kFallbackFontFamily;
    bool usingBundledFont = false;
    std::string fontNote;

    // 覆盖层：与画布等大的 WIC 位图 + D2D 目标。
    int overlayW = 0;
    int overlayH = 0;
    ComPtr<IWICBitmap> overlayBitmap;
    ComPtr<ID2D1RenderTarget> overlayTarget;
    std::vector<std::uint8_t> overlayPixels;
    platform::Rect overlayDirty;
    std::uint64_t overlayHash = 0;
    bool overlayHashValid = false;
    long long overlayRedraws = 0;

    // 文本度量缓存（每次覆盖层重画清空）。
    std::unordered_map<std::string, float> measureCache;
    std::unordered_map<int, ComPtr<IDWriteTextFormat>> formatCache;

    // 配图缓存（按名字）。
    std::string memeKey;
    double memeAspect = 0.0;
    ComPtr<ID2D1Bitmap> memeBitmap;

    // 最近一次布局（命中测试/排障）。
    BubbleLayout bubble;
    MenuLayout menu;
    TooltipLayout tooltip;

    bool Initialize(std::string* error);
    void Shutdown();

    bool LoadBundledFont(const std::string& pathUtf8);
    bool SystemHasFamily(const std::wstring& family);
    /// 按 config.font.family 预设切换字体族（candy 用内嵌字体，其余用系统族；都不可用回落 YaHei）。
    void ApplyPresetFamily(const std::string& presetId);
    IDWriteTextFormat* FormatFor(double fontPx);
    float MeasureText(const std::string& utf8, double fontPx);
    MeasureFn MakeMeasureFn();

    bool EnsureOverlay(int width, int height, std::string* error);
    bool RenderOverlay(const ComposeInput& input);
    void CopyOverlayPixels();
    void AddDirty(const platform::Rect& rect);

    double LoadMemeAspect(const std::string& name);
    void DrawBubble(const ComposeInput& input);
    void DrawMenu(const ComposeInput& input);
    void DrawTooltip(const ComposeInput& input);
    void DrawSoftShadow(const platform::Rect& rect, float radius, float dy, float blur, float alpha);
    void DrawTextLine(const std::string& text, double fontPx, const platform::Rect& rect, D2D1_COLOR_F color);
    void FillRoundRect(const platform::Rect& rect, float radius, D2D1_COLOR_F color);
    void StrokeRoundRect(const platform::Rect& rect, float radius, D2D1_COLOR_F color, float width);
};

bool FrameComposer::Impl::Initialize(std::string* error) {
    // COM：App 主线程通常已经初始化过；这里只在需要时补一次，析构时按需反初始化。
    const HRESULT comHr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    comInitialized = SUCCEEDED(comHr);

    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory), nullptr,
                                 reinterpret_cast<void**>(d2dFactory.GetAddressOf())))) {
        if (error)
            *error = "D2D1CreateFactory failed";
        return false;
    }
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                   reinterpret_cast<IUnknown**>(dwrite.GetAddressOf())))) {
        if (error)
            *error = "DWriteCreateFactory failed";
        return false;
    }
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(wic.GetAddressOf())))) {
        if (error)
            *error = "WIC imaging factory unavailable";
        return false;
    }

    // 字体：candy 预设优先加载随包发布的上首软糖体；任何一步失败都回落系统字体并记下原因。
    fontFamilyWide = Utf8ToWide(kFallbackFontFamily);
    fontFamily = std::string(kFallbackFontFamily);
    if (!options.fontFileUtf8.empty()) {
        if (LoadBundledFont(options.fontFileUtf8)) {
            usingBundledFont = true;
            fontNote = "bundled font loaded: " + fontFamily;
        } else {
            if (!fontNote.empty())
                fontNote += "; ";
            fontNote += "bundled font unavailable, fell back to " + std::string(kFallbackFontFamily);
        }
    } else {
        fontNote = "no bundled font path, using " + std::string(kFallbackFontFamily);
    }
    return true;
}

void FrameComposer::Impl::Shutdown() {
    formatCache.clear();
    measureCache.clear();
    memeBitmap.Reset();
    overlayTarget.Reset();
    overlayBitmap.Reset();
    fontCollection.Reset();
    wic.Reset();
    dwrite.Reset();
    d2dFactory.Reset();
    if (comInitialized) {
        CoUninitialize();
        comInitialized = false;
    }
}

bool FrameComposer::Impl::LoadBundledFont(const std::string& pathUtf8) {
    ComPtr<IDWriteFactory5> factory5;
    if (FAILED(dwrite.As(&factory5)) || factory5 == nullptr) {
        fontNote = "IDWriteFactory5 unavailable (requires Windows 10)";
        return false;
    }
    const std::wstring path = Utf8ToWide(pathUtf8);
    if (path.empty()) {
        fontNote = "bundled font path is empty";
        return false;
    }
    ComPtr<IDWriteFontFile> fontFile;
    if (FAILED(factory5->CreateFontFileReference(path.c_str(), nullptr, &fontFile))) {
        fontNote = "CreateFontFileReference failed";
        return false;
    }
    BOOL supported = FALSE;
    DWRITE_FONT_FILE_TYPE fileType = DWRITE_FONT_FILE_TYPE_UNKNOWN;
    DWRITE_FONT_FACE_TYPE faceType = DWRITE_FONT_FACE_TYPE_UNKNOWN;
    UINT32 faceCount = 0;
    if (FAILED(fontFile->Analyze(&supported, &fileType, &faceType, &faceCount)) || supported == FALSE) {
        fontNote = "font file not supported by DirectWrite";
        return false;
    }
    ComPtr<IDWriteFontSetBuilder1> builder;
    if (FAILED(factory5->CreateFontSetBuilder(&builder))) {
        fontNote = "CreateFontSetBuilder failed";
        return false;
    }
    if (FAILED(builder->AddFontFile(fontFile.Get()))) {
        fontNote = "AddFontFile failed";
        return false;
    }
    ComPtr<IDWriteFontSet> fontSet;
    if (FAILED(builder->CreateFontSet(&fontSet))) {
        fontNote = "CreateFontSet failed";
        return false;
    }
    ComPtr<IDWriteFontCollection1> collection;
    if (FAILED(factory5->CreateFontCollectionFromFontSet(fontSet.Get(), &collection))) {
        fontNote = "CreateFontCollectionFromFontSet failed";
        return false;
    }
    if (collection->GetFontFamilyCount() == 0) {
        fontNote = "bundled font has no family";
        return false;
    }
    ComPtr<IDWriteFontFamily> family;
    if (FAILED(collection->GetFontFamily(0, &family))) {
        fontNote = "GetFontFamily failed";
        return false;
    }
    ComPtr<IDWriteLocalizedStrings> names;
    if (FAILED(family->GetFamilyNames(&names)) || names == nullptr) {
        fontNote = "GetFamilyNames failed";
        return false;
    }
    UINT32 length = 0;
    if (FAILED(names->GetStringLength(0, &length)) || length == 0) {
        fontNote = "family name is empty";
        return false;
    }
    fontFamilyWide.assign(static_cast<std::size_t>(length), L'\0');
    if (FAILED(names->GetString(0, fontFamilyWide.data(), length + 1))) {
        fontNote = "GetString failed";
        return false;
    }
    bundledFamilyWide = fontFamilyWide;
    bundledCollection = collection;
    fontCollection = collection;
    const int needed =
        WideCharToMultiByte(CP_UTF8, 0, fontFamilyWide.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (needed > 1) {
        std::string utf8(static_cast<std::size_t>(needed - 1), '\0');
        WideCharToMultiByte(CP_UTF8, 0, fontFamilyWide.c_str(), -1, utf8.data(), needed, nullptr, nullptr);
        fontFamily = utf8;
    }
    return true;
}

IDWriteTextFormat* FrameComposer::Impl::FormatFor(double fontPx) {
    const int key = std::max(1, static_cast<int>(std::lround(fontPx * 4.0)));
    auto it = formatCache.find(key);
    if (it != formatCache.end())
        return it->second.Get();
    ComPtr<IDWriteTextFormat> format;
    const float size = static_cast<float>(key) / 4.0f;
    const HRESULT hr = dwrite->CreateTextFormat(fontFamilyWide.c_str(), fontCollection.Get(),
                                                DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                                                DWRITE_FONT_STRETCH_NORMAL, size, L"zh-cn", &format);
    if (FAILED(hr) || format == nullptr)
        return nullptr;
    format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    format->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
    format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    IDWriteTextFormat* raw = format.Get();
    formatCache.emplace(key, std::move(format));
    return raw;
}

float FrameComposer::Impl::MeasureText(const std::string& utf8, double fontPx) {
    if (utf8.empty())
        return 0.0f;
    char keyBuffer[64];
    std::snprintf(keyBuffer, sizeof(keyBuffer), "%lld|", static_cast<long long>(std::llround(fontPx * 64.0)));
    std::string key(keyBuffer);
    key += utf8;
    auto it = measureCache.find(key);
    if (it != measureCache.end())
        return it->second;

    float width = ApproximateWidth(utf8, fontPx);
    IDWriteTextFormat* format = FormatFor(fontPx);
    if (format != nullptr) {
        const std::wstring wide = Utf8ToWide(utf8);
        ComPtr<IDWriteTextLayout> layout;
        if (SUCCEEDED(dwrite->CreateTextLayout(wide.c_str(), static_cast<UINT32>(wide.size()), format,
                                               100000.0f, 100000.0f, &layout)) &&
            layout != nullptr) {
            DWRITE_TEXT_METRICS metrics{};
            if (SUCCEEDED(layout->GetMetrics(&metrics))) {
                width = metrics.widthIncludingTrailingWhitespace;
            }
        }
    }
    measureCache.emplace(std::move(key), width);
    return width;
}

MeasureFn FrameComposer::Impl::MakeMeasureFn() {
    return [this](std::string_view utf8, double fontPx) { return MeasureText(std::string(utf8), fontPx); };
}

bool FrameComposer::Impl::EnsureOverlay(int width, int height, std::string* error) {
    if (width <= 0 || height <= 0) {
        if (error)
            *error = "invalid canvas size";
        return false;
    }
    if (overlayTarget != nullptr && overlayW == width && overlayH == height)
        return true;

    overlayTarget.Reset();
    overlayBitmap.Reset();
    overlayPixels.clear();
    formatCache.clear();
    measureCache.clear();
    memeKey.clear();
    memeAspect = 0.0;
    memeBitmap.Reset();
    overlayHashValid = false;
    overlayDirty = platform::Rect{};

    overlayW = width;
    overlayH = height;
    if (FAILED(wic->CreateBitmap(static_cast<UINT>(width), static_cast<UINT>(height),
                                 GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnDemand,
                                 overlayBitmap.GetAddressOf()))) {
        if (error)
            *error = "IWICImagingFactory::CreateBitmap failed";
        return false;
    }
    // 覆盖层用软件渲染目标：与平台的 D3D 交换链无关，合成器可以独立测试/截图。
    const D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_SOFTWARE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.0f, 96.0f);
    if (FAILED(d2dFactory->CreateWicBitmapRenderTarget(overlayBitmap.Get(), props,
                                                       overlayTarget.GetAddressOf()))) {
        overlayBitmap.Reset();
        if (error)
            *error = "CreateWicBitmapRenderTarget failed";
        return false;
    }
    overlayTarget->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    overlayTarget->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    overlayPixels.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u, 0);
    return true;
}

void FrameComposer::Impl::AddDirty(const platform::Rect& rect) {
    if (rect.w <= 0 || rect.h <= 0)
        return;
    if (overlayDirty.w <= 0 || overlayDirty.h <= 0) {
        overlayDirty = rect;
        return;
    }
    const int left = std::min(overlayDirty.x, rect.x);
    const int top = std::min(overlayDirty.y, rect.y);
    const int right = std::max(overlayDirty.x + overlayDirty.w, rect.x + rect.w);
    const int bottom = std::max(overlayDirty.y + overlayDirty.h, rect.y + rect.h);
    overlayDirty = platform::Rect{left, top, right - left, bottom - top};
}

void FrameComposer::Impl::CopyOverlayPixels() {
    if (overlayBitmap == nullptr || overlayW <= 0 || overlayH <= 0)
        return;
    const std::size_t bytes = static_cast<std::size_t>(overlayW) * static_cast<std::size_t>(overlayH) * 4u;
    if (overlayPixels.size() != bytes)
        overlayPixels.assign(bytes, 0);
    ComPtr<IWICBitmapLock> lock;
    WICRect region{0, 0, overlayW, overlayH};
    if (FAILED(overlayBitmap->Lock(&region, WICBitmapLockRead, lock.GetAddressOf())))
        return;
    UINT bufferSize = 0;
    BYTE* data = nullptr;
    UINT stride = 0;
    if (FAILED(lock->GetDataPointer(&bufferSize, &data)) || data == nullptr)
        return;
    if (FAILED(lock->GetStride(&stride)))
        return;
    for (int y = 0; y < overlayH; ++y) {
        std::memcpy(overlayPixels.data() + static_cast<std::size_t>(y) * overlayW * 4u,
                    data + static_cast<std::size_t>(y) * stride, static_cast<std::size_t>(overlayW) * 4u);
    }
}

double FrameComposer::Impl::LoadMemeAspect(const std::string& name) {
    if (name.empty() || options.memesDirUtf8.empty() || overlayTarget == nullptr)
        return 0.0;
    if (name == memeKey)
        return memeAspect;
    memeKey = name;
    memeAspect = 0.0;
    memeBitmap.Reset();

    std::string path = options.memesDirUtf8;
    if (!path.empty() && path.back() != '\\' && path.back() != '/')
        path.push_back('\\');
    path += name + ".png";
    const std::wstring widePath = Utf8ToWide(path);
    ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(wic->CreateDecoderFromFilename(widePath.c_str(), nullptr, GENERIC_READ,
                                              WICDecodeMetadataCacheOnLoad, decoder.GetAddressOf()))) {
        return 0.0;  // 文件缺失/读不动 → 本次不画配图（旧版同样「缺图就不画」）
    }
    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, frame.GetAddressOf())))
        return 0.0;
    ComPtr<IWICFormatConverter> converter;
    if (FAILED(wic->CreateFormatConverter(converter.GetAddressOf())))
        return 0.0;
    if (FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone,
                                     nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
        return 0.0;
    }
    UINT width = 0;
    UINT height = 0;
    if (FAILED(converter->GetSize(&width, &height)) || width == 0 || height == 0)
        return 0.0;
    ComPtr<ID2D1Bitmap> bitmap;
    if (FAILED(overlayTarget->CreateBitmapFromWicBitmap(converter.Get(), nullptr, bitmap.GetAddressOf()))) {
        return 0.0;
    }
    memeBitmap = bitmap;
    memeAspect = static_cast<double>(width) / static_cast<double>(height);
    return memeAspect;
}

void FrameComposer::Impl::DrawSoftShadow(const platform::Rect& rect, float radius, float dy, float blur,
                                         float alpha) {
    if (overlayTarget == nullptr || rect.w <= 0 || rect.h <= 0)
        return;
    ComPtr<ID2D1SolidColorBrush> brush;
    if (FAILED(overlayTarget->CreateSolidColorBrush(Color(0.0f, 0.0f, 0.0f, alpha), brush.GetAddressOf()))) {
        return;
    }
    // 没有模糊滤镜可用时的近似：由外到内叠几圈逐渐收窄的半透明圆角矩形，
    // 视觉上贴近 CSS box-shadow 的柔边（像素抽检见 docs/spikes/overlay-compose.md）。
    const int layers = 6;
    for (int i = layers; i >= 1; --i) {
        const float t = static_cast<float>(i) / static_cast<float>(layers);
        const float grow = blur * t;
        const float layerAlpha = alpha * (1.0f - t) * (1.0f - t) / static_cast<float>(layers) * 1.6f;
        brush->SetColor(Color(0.0f, 0.0f, 0.0f, layerAlpha));
        const D2D1_RECT_F shadowRect = D2D1::RectF(
            static_cast<float>(rect.x) - grow, static_cast<float>(rect.y) - grow + dy,
            static_cast<float>(rect.x + rect.w) + grow, static_cast<float>(rect.y + rect.h) + grow + dy);
        overlayTarget->FillRoundedRectangle(D2D1::RoundedRect(shadowRect, radius + grow, radius + grow),
                                            brush.Get());
    }
}

void FrameComposer::Impl::FillRoundRect(const platform::Rect& rect, float radius, D2D1_COLOR_F color) {
    if (overlayTarget == nullptr || rect.w <= 0 || rect.h <= 0)
        return;
    ComPtr<ID2D1SolidColorBrush> brush;
    if (FAILED(overlayTarget->CreateSolidColorBrush(color, brush.GetAddressOf())))
        return;
    overlayTarget->FillRoundedRectangle(D2D1::RoundedRect(RectF(rect), radius, radius), brush.Get());
}

void FrameComposer::Impl::StrokeRoundRect(const platform::Rect& rect, float radius, D2D1_COLOR_F color,
                                          float width) {
    if (overlayTarget == nullptr || rect.w <= 0 || rect.h <= 0)
        return;
    ComPtr<ID2D1SolidColorBrush> brush;
    if (FAILED(overlayTarget->CreateSolidColorBrush(color, brush.GetAddressOf())))
        return;
    overlayTarget->DrawRoundedRectangle(D2D1::RoundedRect(RectF(rect), radius, radius), brush.Get(), width);
}

void FrameComposer::Impl::DrawTextLine(const std::string& text, double fontPx, const platform::Rect& rect,
                                       D2D1_COLOR_F color) {
    if (overlayTarget == nullptr || text.empty() || rect.w <= 0 || rect.h <= 0)
        return;
    IDWriteTextFormat* format = FormatFor(fontPx);
    if (format == nullptr)
        return;
    ComPtr<ID2D1SolidColorBrush> brush;
    if (FAILED(overlayTarget->CreateSolidColorBrush(color, brush.GetAddressOf())))
        return;
    const std::wstring wide = Utf8ToWide(text);
    if (wide.empty())
        return;
    overlayTarget->DrawText(wide.c_str(), static_cast<UINT32>(wide.size()), format, RectF(rect), brush.Get(),
                            D2D1_DRAW_TEXT_OPTIONS_NONE, DWRITE_MEASURING_MODE_NATURAL);
}

void FrameComposer::Impl::DrawBubble(const ComposeInput& input) {
    (void)input;
    const BubbleMetrics& m = bubble.metrics;
    const float radius = static_cast<float>(m.radius);
    DrawSoftShadow(bubble.panel, radius, static_cast<float>(m.shadowDy), static_cast<float>(m.shadowBlur),
                   0.14f);
    const float tailHalf = static_cast<float>(bubble.tail.w) / 2.0f;
    const float tailLeft = static_cast<float>(bubble.tail.x);
    const float tailTop = static_cast<float>(bubble.tail.y);
    const float tailBottom = static_cast<float>(bubble.tail.y + bubble.tail.h);
    const float tailCenter = tailLeft + tailHalf;

    ComPtr<ID2D1SolidColorBrush> brush;
    if (FAILED(overlayTarget->CreateSolidColorBrush(BubbleFill(), brush.GetAddressOf())))
        return;
    if (bubble.tail.w > 0 && bubble.tail.h > 0) {
        ComPtr<ID2D1PathGeometry> path;
        ComPtr<ID2D1GeometrySink> sink;
        if (SUCCEEDED(d2dFactory->CreatePathGeometry(path.GetAddressOf())) &&
            SUCCEEDED(path->Open(sink.GetAddressOf()))) {
            sink->BeginFigure(D2D1::Point2F(tailCenter - tailHalf, tailTop), D2D1_FIGURE_BEGIN_FILLED);
            sink->AddLine(D2D1::Point2F(tailCenter + tailHalf, tailTop));
            sink->AddLine(D2D1::Point2F(tailCenter, tailBottom));
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            if (SUCCEEDED(sink->Close())) {
                overlayTarget->FillGeometry(path.Get(), brush.Get());
                AddDirty(bubble.tail);
            }
        }
    }
    overlayTarget->FillRoundedRectangle(D2D1::RoundedRect(RectF(bubble.panel), radius, radius), brush.Get());
    platform::Rect shadowBox = bubble.panel;
    const int inflation = static_cast<int>(std::ceil(m.shadowBlur + m.shadowDy)) + 2;
    shadowBox = platform::Rect{shadowBox.x - inflation, shadowBox.y - inflation, shadowBox.w + inflation * 2,
                               shadowBox.h + inflation * 2};
    AddDirty(shadowBox);

    if (bubble.hasMeme && memeBitmap != nullptr && bubble.meme.w > 0) {
        overlayTarget->DrawBitmap(memeBitmap.Get(), RectF(bubble.meme), 1.0f,
                                  D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    }
    const int lineHeight = static_cast<int>(std::lround(m.lineHeight));
    for (std::size_t i = 0; i < bubble.lines.size(); ++i) {
        const platform::Rect lineRect{bubble.textRect.x, bubble.textRect.y + static_cast<int>(i) * lineHeight,
                                      bubble.textRect.w, std::max(1, lineHeight)};
        DrawTextLine(bubble.lines[i].text, bubble.fontPx, lineRect, BubbleText());
    }
    if (!bubble.subLine.empty() && bubble.subRect.w > 0) {
        DrawTextLine(bubble.subLine, bubble.subFontPx, bubble.subRect, BubbleSubText());
    }
}

void FrameComposer::Impl::DrawMenu(const ComposeInput& input) {
    const MenuMetrics m = MeasureMenu(input.dpiScale);
    const float radius = static_cast<float>(m.panelRadius);
    DrawSoftShadow(menu.panel, radius, static_cast<float>(8.0 * input.dpiScale),
                   static_cast<float>(28.0 * input.dpiScale), 0.20f);
    platform::Rect shadowBox = menu.panel;
    const int inflation = static_cast<int>(std::ceil(28.0 * input.dpiScale)) + 2;
    shadowBox = platform::Rect{shadowBox.x - inflation, shadowBox.y - inflation, shadowBox.w + inflation * 2,
                               shadowBox.h + inflation * 2};
    AddDirty(shadowBox);

    FillRoundRect(menu.panel, radius, MenuFill());
    StrokeRoundRect(menu.panel, radius, MenuBorder(), static_cast<float>(m.borderPx));
    const float itemRadius = static_cast<float>(m.itemRadius);
    const int textPad = static_cast<int>(std::lround(m.itemPadX));
    for (const MenuLayoutRow& row : menu.rows) {
        if (row.highlighted && row.enabled) {
            FillRoundRect(row.rect, itemRadius, MenuHighlight());
        }
        const platform::Rect textRect{row.rect.x + textPad, row.rect.y, std::max(0, row.rect.w - textPad * 2),
                                      row.rect.h};
        D2D1_COLOR_F color = MenuText();
        if (!row.enabled)
            color = Color(43.0f / 255.0f, 43.0f / 255.0f, 43.0f / 255.0f, 0.45f);
        DrawTextLine(row.label, m.fontPx, textRect, color);
    }
}

void FrameComposer::Impl::DrawTooltip(const ComposeInput& input) {
    const double petWidth =
        input.petRect.w > 0 ? static_cast<double>(input.petRect.w) : static_cast<double>(input.canvas.w);
    const TipMetrics m = MeasureTooltip(input.font, petWidth, input.dpiScale);
    const float radius = static_cast<float>(m.radius);
    DrawSoftShadow(tooltip.panel, radius, static_cast<float>(0.004 * petWidth),
                   static_cast<float>(0.013 * petWidth), 0.18f);
    platform::Rect shadowBox = tooltip.panel;
    const int inflation = static_cast<int>(std::ceil(0.013 * petWidth)) + 2;
    shadowBox = platform::Rect{shadowBox.x - inflation, shadowBox.y - inflation, shadowBox.w + inflation * 2,
                               shadowBox.h + inflation * 2};
    AddDirty(shadowBox);

    FillRoundRect(tooltip.panel, radius, TooltipFill());
    StrokeRoundRect(tooltip.panel, radius, MenuBorder(), static_cast<float>(m.borderPx));
    const int border = static_cast<int>(std::lround(m.borderPx));
    const int padX = static_cast<int>(std::lround(m.padX));
    const int padY = static_cast<int>(std::lround(m.padY));
    const platform::Rect textRect{tooltip.panel.x + padX + border, tooltip.panel.y + padY + border,
                                  std::max(0, tooltip.panel.w - (padX + border) * 2),
                                  std::max(0, tooltip.panel.h - (padY + border) * 2)};
    DrawTextLine(tooltip.line, tooltip.fontPx, textRect, TooltipText());
}

bool FrameComposer::Impl::RenderOverlay(const ComposeInput& input) {
    std::string error;
    if (!EnsureOverlay(input.canvas.w, input.canvas.h, &error))
        return false;

    ID2D1RenderTarget* target = overlayTarget.Get();
    target->BeginDraw();
    target->SetTransform(D2D1::Matrix3x2F::Identity());
    target->Clear(nullptr);
    measureCache.clear();
    overlayDirty = platform::Rect{};
    const MeasureFn measure = MakeMeasureFn();

    BubbleLayoutInput bubbleInput;
    bubbleInput.text = input.bubble.text;
    bubbleInput.subtext = input.bubble.subtext;
    bubbleInput.canvas = input.canvas;
    bubbleInput.petRect = input.petRect;
    bubbleInput.bottomPad = input.bottomPad;
    bubbleInput.font = input.font;
    bubbleInput.dpiScale = input.dpiScale;
    bubbleInput.memeAspect = input.bubble.memeName.empty() ? 0.0 : LoadMemeAspect(input.bubble.memeName);
    bubble = LayoutBubble(bubbleInput, measure);
    if (bubble.visible)
        DrawBubble(input);

    MenuLayoutInput menuInput;
    menuInput.anchor = input.menuAnchor;
    menuInput.canvas = input.canvas;
    menuInput.clampRect = input.screenClip;
    menuInput.dpiScale = input.dpiScale;
    menuInput.highlight = input.menuHighlight;
    menuInput.scrollRows = input.menuScrollRows;
    menu = LayoutMenu(input.menu, menuInput, measure);
    if (menu.visible)
        DrawMenu(input);

    TooltipLayoutInput tooltipInput;
    tooltipInput.text = input.tooltipVisible ? input.tooltip.text : std::string();
    tooltipInput.cursor = input.tooltip.cursor;
    tooltipInput.canvas = input.canvas;
    tooltipInput.clampRect = input.screenClip;
    tooltipInput.font = input.font;
    tooltipInput.petWidthPx = static_cast<double>(input.petRect.w);
    tooltipInput.dpiScale = input.dpiScale;
    tooltip = LayoutTooltip(tooltipInput, measure);
    if (tooltip.visible)
        DrawTooltip(input);

    const HRESULT hr = target->EndDraw();
    if (FAILED(hr)) {
        overlayHashValid = false;
        return false;
    }
    CopyOverlayPixels();
    ++overlayRedraws;
    return true;
}

// ------------------------------------------------------------------ 内容哈希（覆盖层缓存）

namespace {

std::uint64_t HashComposeInput(const ComposeInput& input) {
    std::uint64_t hash = kHashOffset;
    HashRect(&hash, input.canvas);
    HashRect(&hash, input.petRect);
    HashInt(&hash, input.bottomPad);
    HashString(&hash, input.bubble.text);
    HashString(&hash, input.bubble.subtext);
    HashString(&hash, input.bubble.memeName);
    HashInt(&hash, static_cast<long long>(input.menu.size()));
    for (const MenuItem& item : input.menu) {
        HashString(&hash, item.label);
        HashInt(&hash, item.actionId);
        HashInt(&hash, item.enabled ? 1 : 0);
    }
    HashPoint(&hash, input.menuAnchor);
    HashInt(&hash, input.menuHighlight);
    HashInt(&hash, input.menuScrollRows);
    HashString(&hash, input.tooltip.text);
    HashPoint(&hash, input.tooltip.cursor);
    HashInt(&hash, input.tooltipVisible ? 1 : 0);
    HashRect(&hash, input.screenClip);
    HashString(&hash, input.font.family);
    HashDouble(&hash, input.font.size);
    HashInt(&hash, input.font.followPet ? 1 : 0);
    HashDouble(&hash, input.dpiScale);
    return hash;
}

}  // namespace

// ------------------------------------------------------------------ 字体切换 / 系统族探测

bool FrameComposer::Impl::SystemHasFamily(const std::wstring& family) {
    if (dwrite == nullptr || family.empty())
        return false;
    ComPtr<IDWriteFontCollection> system;
    if (FAILED(dwrite->GetSystemFontCollection(system.GetAddressOf(), FALSE)))
        return false;
    UINT32 index = 0;
    BOOL exists = FALSE;
    if (FAILED(system->FindFamilyName(family.c_str(), &index, &exists)))
        return false;
    return exists != FALSE;
}

void FrameComposer::Impl::ApplyPresetFamily(const std::string& presetId) {
    const char* systemFamily = FontFamilyForPreset(presetId);
    std::wstring wanted = fontFamilyWide;
    ComPtr<IDWriteFontCollection> wantedCollection = fontCollection;
    if (systemFamily == nullptr || systemFamily[0] == '\0') {
        // candy / 未知 id：有内嵌字体就用内嵌，没有就回落系统兜底族。
        if (usingBundledFont && !bundledFamilyWide.empty()) {
            wanted = bundledFamilyWide;
            wantedCollection = bundledCollection;
        } else {
            wanted = Utf8ToWide(kFallbackFontFamily);
            wantedCollection.Reset();
        }
    } else {
        std::wstring systemWide = Utf8ToWide(systemFamily);
        if (SystemHasFamily(systemWide)) {
            wanted = systemWide;
            wantedCollection.Reset();
        } else {
            // 配置里的预设在这台机器上没装：回落兜底族（旧版 CSS 栈的下一段）。
            wanted = Utf8ToWide(kFallbackFontFamily);
            wantedCollection.Reset();
        }
    }
    if (wanted == fontFamilyWide && wantedCollection == fontCollection)
        return;
    fontFamilyWide = wanted;
    fontCollection = wantedCollection;
    formatCache.clear();
    measureCache.clear();
    const int needed =
        WideCharToMultiByte(CP_UTF8, 0, fontFamilyWide.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (needed > 1) {
        std::string utf8(static_cast<std::size_t>(needed - 1), '\0');
        WideCharToMultiByte(CP_UTF8, 0, fontFamilyWide.c_str(), -1, utf8.data(), needed, nullptr, nullptr);
        fontFamily = utf8;
    }
}

// ------------------------------------------------------------------ 公开接口

FrameComposer::FrameComposer() : impl_(std::make_unique<Impl>()) {}

FrameComposer::~FrameComposer() {
    if (impl_ != nullptr)
        impl_->Shutdown();
}

std::unique_ptr<FrameComposer> FrameComposer::Create(const FrameComposerOptions& options,
                                                     std::string* error) {
    std::unique_ptr<FrameComposer> composer(new FrameComposer());
    if (composer->impl_ == nullptr) {
        if (error)
            *error = "out of memory";
        return nullptr;
    }
    composer->impl_->options = options;
    if (!composer->impl_->Initialize(error)) {
        composer->impl_->Shutdown();
        return nullptr;
    }
    return composer;
}

bool FrameComposer::Compose(const ComposeInput& input, std::vector<std::uint8_t>* outBgra, int* outW,
                            int* outH) {
    if (impl_ == nullptr || outBgra == nullptr)
        return false;
    if (input.canvas.w <= 0 || input.canvas.h <= 0)
        return false;
    Impl& self = *impl_;
    const int width = input.canvas.w;
    const int height = input.canvas.h;
    const std::size_t bytes = static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u;
    // 复用输出缓冲：尺寸不变时只清空，不重新分配（稳态零分配）。
    if (outBgra->size() != bytes) {
        outBgra->assign(bytes, 0);
    } else if (bytes > 0) {
        std::memset(outBgra->data(), 0, bytes);
    }

    const PetPlacement placement =
        ComputePetPlacement(input.canvas, input.petRect, input.bottomPad, input.pet.width, input.pet.height);
    if (placement.visible && input.pet.valid()) {
        BlitPetNearest(input.pet.bgra, input.pet.width, input.pet.height, input.pet.stride,
                       input.pet.premultiplied, placement, outBgra->data(), width, height);
    }

    self.ApplyPresetFamily(input.font.family);
    const std::uint64_t hash = HashComposeInput(input);
    const bool needRedraw = input.forceRedraw || !self.overlayHashValid || self.overlayHash != hash ||
                            self.overlayW != width || self.overlayH != height;
    if (needRedraw) {
        if (self.RenderOverlay(input)) {
            self.overlayHash = hash;
            self.overlayHashValid = true;
        }
    }
    if (self.overlayPixels.size() == bytes && self.overlayDirty.w > 0 && self.overlayDirty.h > 0) {
        BlendOverlay(self.overlayPixels.data(), width, height, self.overlayDirty, outBgra->data(), width,
                     height);
    }
    if (outW != nullptr)
        *outW = width;
    if (outH != nullptr)
        *outH = height;
    return true;
}

const BubbleLayout& FrameComposer::Bubble() const {
    static const BubbleLayout kEmpty;
    return impl_ != nullptr ? impl_->bubble : kEmpty;
}

const MenuLayout& FrameComposer::Menu() const {
    static const MenuLayout kEmpty;
    return impl_ != nullptr ? impl_->menu : kEmpty;
}

const TooltipLayout& FrameComposer::Tooltip() const {
    static const TooltipLayout kEmpty;
    return impl_ != nullptr ? impl_->tooltip : kEmpty;
}

int FrameComposer::HitTestMenu(platform::Point canvasPoint) const {
    if (impl_ == nullptr)
        return -1;
    return dsh::pet::overlay::HitTestMenu(impl_->menu, canvasPoint);
}

const std::string& FrameComposer::FontFamily() const {
    static const std::string kEmpty;
    return impl_ != nullptr ? impl_->fontFamily : kEmpty;
}

bool FrameComposer::UsingBundledFont() const {
    return impl_ != nullptr && impl_->usingBundledFont && impl_->fontCollection == impl_->bundledCollection;
}

long long FrameComposer::OverlayRedraws() const {
    return impl_ != nullptr ? impl_->overlayRedraws : 0;
}

}  // namespace dsh::pet::overlay
