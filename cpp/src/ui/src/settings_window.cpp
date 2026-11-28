#include "dsh/ui/settings_window.h"

#include <commctrl.h>
#include <shellapi.h>
#include <uxtheme.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <string>

#include <nlohmann/json.hpp>

#include "win_util.h"

namespace dsh::ui {
namespace {

using Json = nlohmann::ordered_json;

const COLORREF ColorOf(Rgb color) {
    return static_cast<COLORREF>(ToColorRef(color));
}

std::wstring TrimWide(std::wstring_view text) {
    std::size_t begin = 0;
    std::size_t end = text.size();
    while (begin < end && (text[begin] == L' ' || text[begin] == L'\t')) {
        ++begin;
    }
    while (end > begin && (text[end - 1] == L' ' || text[end - 1] == L'\t')) {
        --end;
    }
    return std::wstring(text.substr(begin, end - begin));
}

bool IsComboBox(HWND control) {
    wchar_t cls[64] = {};
    if (::GetClassNameW(control, cls, 64) <= 0) {
        return false;
    }
    return std::wstring_view(cls) == L"ComboBox";
}

void ComboAdd(HWND combo, const std::wstring& text, intptr_t data) {
    const LRESULT index = ::SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(text.c_str()));
    if (index >= 0) {
        ::SendMessageW(combo, CB_SETITEMDATA, static_cast<WPARAM>(index), static_cast<LPARAM>(data));
    }
}

int ComboIndexByData(HWND combo, intptr_t data) {
    const int count = static_cast<int>(::SendMessageW(combo, CB_GETCOUNT, 0, 0));
    for (int i = 0; i < count; ++i) {
        if (static_cast<intptr_t>(::SendMessageW(combo, CB_GETITEMDATA, static_cast<WPARAM>(i), 0)) == data) {
            return i;
        }
    }
    return -1;
}

intptr_t ComboDataOfSelection(HWND combo) {
    const int index = ComboBox_GetCurSel(combo);
    if (index < 0) {
        return -1;
    }
    return static_cast<intptr_t>(::SendMessageW(combo, CB_GETITEMDATA, static_cast<WPARAM>(index), 0));
}

}  // namespace

SettingsWindow::SettingsWindow(SettingsBackend* backend) : backend_(backend) {}

SettingsWindow::~SettingsWindow() {
    if (hwnd_ != nullptr) {
        ::SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
        ::DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    if (fontBody_ != nullptr) {
        ::DeleteObject(fontBody_);
    }
    if (fontTitle_ != nullptr) {
        ::DeleteObject(fontTitle_);
    }
    if (fontSmall_ != nullptr) {
        ::DeleteObject(fontSmall_);
    }
    if (fontPreview_ != nullptr) {
        ::DeleteObject(fontPreview_);
    }
    if (windowBrush_ != nullptr) {
        ::DeleteObject(windowBrush_);
    }
    if (editBrush_ != nullptr) {
        ::DeleteObject(editBrush_);
    }
    if (!className_.empty() && instance_ != nullptr) {
        ::UnregisterClassW(className_.c_str(), instance_);
    }
}

bool SettingsWindow::Create(HINSTANCE instance) {
    instance_ = instance;
    className_ = L"DshPetNgSettingsWindowClass";

    INITCOMMONCONTROLSEX common{};
    common.dwSize = sizeof(common);
    common.dwICC = ICC_TAB_CLASSES | ICC_UPDOWN_CLASS | ICC_STANDARD_CLASSES | ICC_LISTVIEW_CLASSES;
    ::InitCommonControlsEx(&common);

    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.style = CS_HREDRAW | CS_VREDRAW;
    windowClass.lpfnWndProc = &SettingsWindow::WindowProc;
    windowClass.hInstance = instance;
    windowClass.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
    windowClass.hIcon = ::LoadIconW(nullptr, IDI_APPLICATION);
    windowClass.hbrBackground = nullptr;
    windowClass.lpszClassName = className_.c_str();
    if (::RegisterClassExW(&windowClass) == 0 && ::GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return false;
    }

    HWND hwnd = ::CreateWindowExW(0, className_.c_str(), L"桌宠设置", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT,
                                  CW_USEDEFAULT, 860, 760, nullptr, nullptr, instance, this);
    if (hwnd == nullptr) {
        return false;
    }
    hwnd_ = hwnd;

    dpi_ = detail::QueryDpi(hwnd_);
    ApplyTheme();
    UpdateSpinBuddy();
    ReloadAll();
    LayoutPages();

    const int width = ScaleForDpi(860, dpi_);
    const int height = ScaleForDpi(760, dpi_);
    ::SetWindowPos(hwnd_, nullptr, 0, 0, width, height, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    return true;
}

void SettingsWindow::Show(int tabIndex) {
    if (hwnd_ == nullptr) {
        return;
    }
    SelectTab(tabIndex);
    ::ShowWindow(hwnd_, SW_SHOWNORMAL);
    ::SetForegroundWindow(hwnd_);
}

void SettingsWindow::Close() {
    if (hwnd_ != nullptr) {
        ::PostMessageW(hwnd_, WM_CLOSE, 0, 0);
    }
}

int SettingsWindow::TabCount() const {
    return kPageCount;
}

void SettingsWindow::SelectTab(int tab) {
    if (controls_.tab == nullptr) {
        return;
    }
    activeTab_ = ClampInt(tab, 0, kPageCount - 1);
    TabCtrl_SetCurSel(controls_.tab, activeTab_);
    ShowPage(activeTab_);
}

// ---------------------------------------------------------------------------
// 控件创建
// ---------------------------------------------------------------------------

HWND SettingsWindow::AddField(int page, const wchar_t* label, const wchar_t* cls, DWORD style, int id,
                              int controlWidth) {
    if (page < 0 || page >= kPageCount) {
        return nullptr;
    }
    RowSpec row;
    if (label != nullptr) {
        row.label = ::CreateWindowExW(0, L"STATIC", label, WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX, 0,
                                      0, 10, 10, hwnd_, nullptr, instance_, nullptr);
    }
    row.control = ::CreateWindowExW(WS_EX_CLIENTEDGE, cls, L"", WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10,
                                    hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance_,
                                    nullptr);
    row.controlWidth = controlWidth;
    rows_[page].push_back(row);
    return row.control;
}

HWND SettingsWindow::AddStatic(int page, const wchar_t* text, int id) {
    if (page < 0 || page >= kPageCount) {
        return nullptr;
    }
    RowSpec row;
    row.control = ::CreateWindowExW(0, L"STATIC", text, WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX, 0, 0,
                                    10, 10, hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                    instance_, nullptr);
    rows_[page].push_back(row);
    return row.control;
}

HWND SettingsWindow::AddCheck(int page, const wchar_t* text, int id) {
    if (page < 0 || page >= kPageCount) {
        return nullptr;
    }
    RowSpec row;
    row.control = ::CreateWindowExW(0, L"BUTTON", text,
                                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX, 0, 0, 10, 10,
                                    hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance_,
                                    nullptr);
    row.checkRow = true;
    rows_[page].push_back(row);
    return row.control;
}

HWND SettingsWindow::AddButton(int page, const wchar_t* text, int id) {
    if (page < 0 || page >= kPageCount) {
        return nullptr;
    }
    RowSpec row;
    row.control = ::CreateWindowExW(0, L"BUTTON", text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                    0, 0, 10, 10, hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                    instance_, nullptr);
    row.controlWidth = 200;
    rows_[page].push_back(row);
    return row.control;
}

HWND SettingsWindow::AddButtonPair(int page, const wchar_t* leftText, int leftId, const wchar_t* rightText,
                                   int rightId) {
    if (page < 0 || page >= kPageCount) {
        return nullptr;
    }
    RowSpec row;
    row.control = ::CreateWindowExW(0, L"BUTTON", leftText,
                                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 10, 10,
                                    hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(leftId)),
                                    instance_, nullptr);
    row.second = ::CreateWindowExW(0, L"BUTTON", rightText,
                                   WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 10, 10,
                                   hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(rightId)),
                                   instance_, nullptr);
    row.controlWidth = 200;
    rows_[page].push_back(row);
    return row.control;
}

HWND SettingsWindow::AddEdit(int page, const wchar_t* label, int id, bool spinner, int spinId) {
    HWND edit = AddField(page, label, L"EDIT", WS_TABSTOP | ES_AUTOHSCROLL | ES_LEFT, id, 200);
    if (spinner && edit != nullptr && !rows_[page].empty()) {
        HWND spin = ::CreateWindowExW(0, UPDOWN_CLASSW, L"",
                                      WS_CHILD | WS_VISIBLE | UDS_SETBUDDYINT | UDS_ARROWKEYS |
                                          UDS_NOTHOUSANDS,
                                      0, 0, 10, 10, hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(spinId)),
                                      instance_, nullptr);
        ::SendMessageW(spin, UDM_SETBUDDY, reinterpret_cast<WPARAM>(edit), 0);
        rows_[page].back().second = spin;
    }
    return edit;
}

void SettingsWindow::CreateControls() {
    controls_.tab = ::CreateWindowExW(0, WC_TABCONTROLW, L"", WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS |
                                                                            WS_TABSTOP,
                                      0, 0, 10, 10, hwnd_,
                                      reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdTab)), instance_, nullptr);
    static const wchar_t* const kPageTitles[kPageCount] = {L"宠物", L"外观与字体", L"手感", L"对话与配图",
                                                           L"AI 模型与密钥", L"存储与关于"};
    for (int i = 0; i < kPageCount; ++i) {
        TCITEMW item{};
        item.mask = TCIF_TEXT;
        item.pszText = const_cast<wchar_t*>(kPageTitles[i]);
        TabCtrl_InsertItem(controls_.tab, i, &item);
    }

    // ---- 宠物页 ----
    AddStatic(kPagePets, L"宠物列表（pets[]；新增会复制第一只宠物的字段）");
    {
        RowSpec row;
        row.control = ::CreateWindowExW(WS_EX_CLIENTEDGE, L"LISTBOX", L"",
                                        WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | LBS_NOTIFY |
                                            LBS_NOINTEGRALHEIGHT,
                                        0, 0, 10, 10, hwnd_,
                                        reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdPetList)), instance_,
                                        nullptr);
        row.fixedHeight = 140;
        rows_[kPagePets].push_back(row);
        controls_.petList = row.control;
    }
    controls_.addPet = AddButtonPair(kPagePets, L"新增宠物", kIdAddPet, L"删除宠物", kIdRemovePet);
    if (!rows_[kPagePets].empty()) {
        rows_[kPagePets].back().second = ::GetDlgItem(hwnd_, kIdRemovePet);
    }
    controls_.petName = AddField(kPagePets, L"名字", L"EDIT", WS_TABSTOP | ES_AUTOHSCROLL, kIdPetName, 260);
    controls_.petSize = AddEdit(kPagePets, L"大小（像素）", kIdPetSize, true, kIdPetSizeSpin);
    controls_.petDisplay = AddField(kPagePets, L"显示位置", L"COMBOBOX",
                                    WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, kIdPetDisplay, 260);
    controls_.petCorner = AddField(kPagePets, L"停靠角", L"COMBOBOX",
                                   WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, kIdPetCorner, 260);
    controls_.marginX = AddEdit(kPagePets, L"水平边距", kIdMarginX, true, kIdMarginXSpin);
    controls_.marginY = AddEdit(kPagePets, L"垂直边距", kIdMarginY, true, kIdMarginYSpin);
    controls_.balance = AddCheck(kPagePets, L"启用余额功能", kIdBalance);
    controls_.whisper = AddCheck(kPagePets, L"周期碎碎念", kIdWhisper);
    controls_.workStatus = AddCheck(kPagePets, L"工作状态联动", kIdWorkStatus);
    controls_.fixed = AddCheck(kPagePets, L"宠物固定（不自己转向/走开）", kIdFixed);

    for (int i = 0; i < 4; ++i) {
        ComboAdd(controls_.petDisplay, DisplayModeLabel(static_cast<DisplayMode>(i)), i);
    }
    for (int i = 0; i < 4; ++i) {
        ComboAdd(controls_.petCorner, CornerLabel(static_cast<Corner>(i)), i);
    }

    // ---- 外观与字体 ----
    controls_.fontFamily = AddField(kPageAppearance, L"字体种类", L"COMBOBOX",
                                    WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, kIdFontFamily, 260);
    {
        std::size_t count = 0;
        const FontFamilyOption* families = FontFamilies(&count);
        for (std::size_t i = 0; i < count; ++i) {
            ComboAdd(controls_.fontFamily, families[i].label, static_cast<intptr_t>(i));
        }
    }
    controls_.fontSize = AddEdit(kPageAppearance, L"字号（px）", kIdFontSize, true, kIdFontSizeSpin);
    controls_.followPet = AddCheck(kPageAppearance, L"字号随宠物大小等比缩放", kIdFollowPet);
    controls_.fontPreview = AddStatic(kPageAppearance, L"预览：像素鲸娘说：今天的风有点大。", kIdFontPreview);
    if (controls_.fontPreview != nullptr && !rows_[kPageAppearance].empty()) {
        rows_[kPageAppearance].back().fixedHeight = 56;
        const LONG_PTR style = ::GetWindowLongPtrW(controls_.fontPreview, GWL_STYLE);
        ::SetWindowLongPtrW(controls_.fontPreview, GWL_STYLE, style | SS_CENTERIMAGE);
    }
    AddStatic(kPageAppearance, L"font 段三个子键整段写回；字号只影响气泡与悬浮提示。");

    // ---- 手感 ----
    controls_.gravity = AddEdit(kPagePhysics, L"重力（px/s²）", kIdGravity, true, kIdGravitySpin);
    controls_.restitution = AddEdit(kPagePhysics, L"弹性系数（0~1）", kIdRestitution, false, 0);
    controls_.friction = AddEdit(kPagePhysics, L"地面摩擦（/s）", kIdFriction, false, 0);
    controls_.throwPower = AddEdit(kPagePhysics, L"抛掷力度（> 0）", kIdThrowPower, false, 0);
    controls_.ceilingBounce = AddCheck(kPagePhysics, L"顶部反弹（关 = 可飞出屏幕顶部）", kIdCeilingBounce);
    controls_.petCollision = AddCheck(kPagePhysics, L"多宠物互相碰撞", kIdPetCollision);
    AddStatic(kPagePhysics, L"physics 六项整段写回：重力 0 = 无重力，地面摩擦 0 = 冰面。");

    // ---- 对话与配图 ----
    controls_.memoryRounds = AddEdit(kPageBehavior, L"记忆轮数（0 = 不带历史）", kIdMemoryRounds, true,
                                     kIdMemoryRoundsSpin);
    controls_.imageLimit = AddEdit(kPageBehavior, L"配图上限（0 = 不限制）", kIdImageLimit, true,
                                   kIdImageLimitSpin);
    controls_.sleepAfter = AddEdit(kPageBehavior, L"超时睡觉（秒，0 = 不睡）", kIdSleepAfter, true,
                                   kIdSleepAfterSpin);
    controls_.whisperImage = AddCheck(kPageBehavior, L"碎碎念配图", kIdWhisperImage);
    controls_.chatImage = AddCheck(kPageBehavior, L"对话配图", kIdChatImage);
    controls_.confine = AddCheck(kPageBehavior, L"拖拽限制在当前屏幕", kIdConfine);
    AddStatic(kPageBehavior, L"全局默认，对所有宠物生效；memory.json 全存不删，轮数只决定每次带多少历史。");

    // ---- AI 模型与密钥 ----
    controls_.aiProvider = AddField(kPageAi, L"服务商", L"COMBOBOX",
                                    WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, kIdAiProvider, 260);
    controls_.aiModel = AddField(kPageAi, L"模型", L"COMBOBOX",
                                 WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, kIdAiModel, 260);
    controls_.aiBaseUrl = AddField(kPageAi, L"接口地址", L"EDIT", WS_TABSTOP | ES_AUTOHSCROLL, kIdAiBaseUrl,
                                   420);
    controls_.aiKey = AddField(kPageAi, L"API Key", L"EDIT",
                               WS_TABSTOP | ES_AUTOHSCROLL | ES_PASSWORD, kIdAiKey, 420);
    controls_.aiHint = AddStatic(kPageAi, L"", kIdAiHint);
    AddButtonPair(kPageAi, L"保存并应用", kIdAiSave, L"测试生成", kIdAiTest);
    if (!rows_[kPageAi].empty()) {
        rows_[kPageAi].back().second = ::GetDlgItem(hwnd_, kIdAiTest);
    }
    AddStatic(kPageAi, L"密钥明文只交给宿主落 DPAPI：本窗口不保存、不写日志、不回读。");

    // ---- 存储与关于 ----
    controls_.metaUser = AddStatic(kPageStorage, L"用户配置：读取中…", kIdMetaUser);
    controls_.metaDefault = AddStatic(kPageStorage, L"内置默认：读取中…", kIdMetaDefault);
    controls_.metaAnimations = AddStatic(kPageStorage, L"动画素材：读取中…", kIdMetaAnimations);
    controls_.metaMemes = AddStatic(kPageStorage, L"表情包：读取中…", kIdMetaMemes);
    AddButtonPair(kPageStorage, L"打开配置目录", kIdOpenConfigDir, L"打开素材目录", kIdOpenAnimDir);
    if (!rows_[kPageStorage].empty()) {
        rows_[kPageStorage].back().second = ::GetDlgItem(hwnd_, kIdOpenAnimDir);
    }
    controls_.autostart = AddCheck(kPageStorage, L"开机自启（立即生效，不随保存）", kIdAutostart);
    controls_.entryName = AddStatic(kPageStorage, L"当前条目：main");
    controls_.version = AddStatic(kPageStorage, L"版本：unknown");
    AddButton(kPageStorage, L"恢复默认配置…", kIdReset);

    // ---- 底部：状态 + 保存/关闭 ----
    controls_.status = ::CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX, 0,
                                         0, 10, 10, hwnd_,
                                         reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdStatus)), instance_,
                                         nullptr);
    controls_.save = ::CreateWindowExW(0, L"BUTTON", L"保存",
                                       WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, 0, 0, 10, 10,
                                       hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdSave)),
                                       instance_, nullptr);
    controls_.close = ::CreateWindowExW(0, L"BUTTON", L"关闭",
                                        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 10, 10,
                                        hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDCANCEL)),
                                        instance_, nullptr);

    ShowPage(0);
}

// ---------------------------------------------------------------------------
// 主题 / 字体 / 布局
// ---------------------------------------------------------------------------

void SettingsWindow::RecreateFonts() {
    if (fontBody_ != nullptr) {
        ::DeleteObject(fontBody_);
    }
    if (fontTitle_ != nullptr) {
        ::DeleteObject(fontTitle_);
    }
    if (fontSmall_ != nullptr) {
        ::DeleteObject(fontSmall_);
    }
    const LOGFONTW base = detail::QueryMessageLogFont(dpi_);
    fontBody_ = detail::CreateUiFont(base, metrics_.bodyFontPx, FW_NORMAL);
    fontTitle_ = detail::CreateUiFont(base, metrics_.titleFontPx, FW_SEMIBOLD);
    fontSmall_ = detail::CreateUiFont(base, metrics_.smallFontPx, FW_NORMAL);

    if (controls_.tab != nullptr) {
        detail::ApplyWindowFont(controls_.tab, fontBody_);
    }
    for (int page = 0; page < kPageCount; ++page) {
        for (const RowSpec& row : rows_[page]) {
            if (row.label != nullptr) {
                detail::ApplyWindowFont(row.label, fontBody_);
            }
            if (row.control != nullptr) {
                detail::ApplyWindowFont(row.control, fontBody_);
            }
            if (row.second != nullptr) {
                detail::ApplyWindowFont(row.second, fontBody_);
            }
        }
    }
    for (HWND control : {controls_.status, controls_.save, controls_.close, controls_.metaUser,
                         controls_.metaDefault, controls_.metaAnimations, controls_.metaMemes}) {
        detail::ApplyWindowFont(control, fontSmall_);
    }
    detail::ApplyWindowFont(controls_.entryName, fontBody_);
    detail::ApplyWindowFont(controls_.version, fontBody_);
}

void SettingsWindow::ApplyTheme() {
    if (applyingTheme_) {
        return;
    }
    applyingTheme_ = true;
    ThemeInputs inputs;
    inputs.highContrast = detail::IsHighContrastActive();
    inputs.darkMode = detail::IsDarkModePreferred();
    inputs.system = detail::ReadSystemColors();
    inputs.dpi = dpi_;
    inputs.bodyFontPx = detail::QueryBodyFontPx(dpi_);
    theme_ = ComputeTheme(inputs);
    metrics_ = theme_.metrics;

    RecreateFonts();

    if (windowBrush_ != nullptr) {
        ::DeleteObject(windowBrush_);
    }
    if (editBrush_ != nullptr) {
        ::DeleteObject(editBrush_);
    }
    windowBrush_ = ::CreateSolidBrush(ColorOf(theme_.window));
    editBrush_ = ::CreateSolidBrush(ColorOf(theme_.editBackground));

    if (hwnd_ != nullptr) {
        const bool dark = theme_.dark;
        const bool highContrast = theme_.highContrast;
        if (!highContrast) {
            detail::ApplyDarkFrame(hwnd_, dark);
        }
        // SetWindowTheme 只作用于被调用的那个窗口，子控件要各自调一次；
        // 否则深色模式下勾选框/标签页会保持系统浅色。
        detail::ApplyControlTheme(hwnd_, dark, highContrast);
        detail::ApplyControlTheme(controls_.tab, dark, highContrast);
        for (int page = 0; page < kPageCount; ++page) {
            for (const RowSpec& row : rows_[page]) {
                if (detail::IsCheckBoxControl(row.control)) {
                    detail::ApplyCheckBoxTheme(row.control, dark, highContrast);
                } else if (!detail::IsStaticControl(row.control)) {
                    detail::ApplyControlTheme(row.control, dark, highContrast);
                }
                detail::ApplyControlTheme(row.second, dark, highContrast);
            }
        }
        for (HWND control : {controls_.status, controls_.save, controls_.close}) {
            detail::ApplyControlTheme(control, dark, highContrast);
        }
        ::RedrawWindow(hwnd_, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
    }
    applyingTheme_ = false;
}

void SettingsWindow::LayoutPages() {
    if (hwnd_ == nullptr || controls_.tab == nullptr) {
        return;
    }
    RECT client{};
    ::GetClientRect(hwnd_, &client);
    const int pad = metrics_.pad;
    const int footerH = metrics_.buttonH + pad;
    const int tabW = std::max(200, static_cast<int>(client.right) - 2 * pad);
    const int tabH = std::max(120, static_cast<int>(client.bottom) - 2 * pad - footerH - pad);
    ::MoveWindow(controls_.tab, pad, pad, tabW, tabH, TRUE);

    const int statusWidth =
        std::max(80, static_cast<int>(client.right) - 2 * pad - ScaleForDpi(120, dpi_) * 2 - metrics_.gap * 2);
    ::MoveWindow(controls_.status, pad, client.bottom - pad - metrics_.buttonH, statusWidth,
                 metrics_.buttonH, TRUE);
    const int closeW = ScaleForDpi(120, dpi_);
    ::MoveWindow(controls_.close, client.right - pad - closeW,
                 client.bottom - pad - metrics_.buttonH, closeW, metrics_.buttonH, TRUE);
    ::MoveWindow(controls_.save, client.right - pad - closeW * 2 - metrics_.gap,
                 client.bottom - pad - metrics_.buttonH, closeW, metrics_.buttonH, TRUE);

    const RECT page = detail::TabPageRect(controls_.tab);
    const int pageX = page.left + pad;
    const int pageY = page.top + pad;
    const int pageW = std::max(120, static_cast<int>(page.right - page.left) - 2 * pad);
    const int labelW = std::min(ScaleForDpi(150, dpi_), pageW / 3);
    const int controlX = pageX + labelW + metrics_.gap;
    const int spinW = ScaleForDpi(20, dpi_);

    for (int pageIndex = 0; pageIndex < kPageCount; ++pageIndex) {
        int y = pageY;
        for (const RowSpec& row : rows_[pageIndex]) {
            int height = (row.fixedHeight > 0) ? ScaleForDpi(row.fixedHeight, dpi_) : metrics_.controlH;
            if (row.control != nullptr && IsComboBox(row.control)) {
                height = metrics_.controlH + metrics_.listItemH * 8;
            }
            if (row.label != nullptr) {
                ::MoveWindow(row.label, pageX, y + (metrics_.controlH - metrics_.bodyFontPx) / 2, labelW,
                             metrics_.controlH, TRUE);
            }
            if (row.control != nullptr) {
                const bool hasLabel = row.label != nullptr;
                const int x = hasLabel ? controlX : pageX;
                int width = (row.controlWidth > 0) ? ScaleForDpi(row.controlWidth, dpi_)
                                                   : pageW - (hasLabel ? labelW + metrics_.gap : 0);
                if (row.checkRow) {
                    // 勾选框按文字量收缩：深色模式下 v6 视觉样式会给它画系统浅色底，
                    // 整条铺满会变成一条白带；收缩成“标签块”既保留 CheckBox 角色又能读。
                    const std::wstring text = detail::GetWindowTextString(row.control);
                    SIZE extent{};
                    HDC dc = ::GetDC(hwnd_);
                    if (dc != nullptr) {
                        const HGDIOBJ oldFont = ::SelectObject(dc, fontBody_);
                        ::GetTextExtentPoint32W(dc, text.c_str(), static_cast<int>(text.size()), &extent);
                        ::SelectObject(dc, oldFont);
                        ::ReleaseDC(hwnd_, dc);
                    }
                    width = std::min(pageW, static_cast<int>(extent.cx) + metrics_.controlH * 2);
                }
                if (row.second != nullptr) {
                    width = std::max(ScaleForDpi(60, dpi_), width - (hasLabel ? spinW : 0));
                }
                ::MoveWindow(row.control, x, y, width, height, TRUE);
                if (row.second != nullptr) {
                    ::MoveWindow(row.second, x + width, y, hasLabel ? spinW : ScaleForDpi(200, dpi_),
                                 metrics_.controlH, TRUE);
                }
            }
            y += ((row.control != nullptr && IsComboBox(row.control)) ? metrics_.controlH : height) +
                 metrics_.gap;
        }
    }
    ::InvalidateRect(hwnd_, nullptr, TRUE);
}

void SettingsWindow::ShowPage(int page) {
    for (int index = 0; index < kPageCount; ++index) {
        const bool visible = (index == page);
        for (const RowSpec& row : rows_[index]) {
            for (HWND control : {row.label, row.control, row.second}) {
                if (control != nullptr) {
                    ::ShowWindow(control, visible ? SW_SHOW : SW_HIDE);
                }
            }
        }
    }
}

// ---------------------------------------------------------------------------
// 数据装载
// ---------------------------------------------------------------------------

namespace {

const wchar_t* FaceForFamily(const std::string& family) {
    if (family == "yahei") {
        return L"Microsoft YaHei";
    }
    if (family == "youyuan") {
        return L"YouYuan";
    }
    if (family == "kaiti") {
        return L"KaiTi";
    }
    if (family == "simsun") {
        return L"SimSun";
    }
    if (family == "comic") {
        return L"Comic Sans MS";
    }
    if (family == "system") {
        return L"Segoe UI";
    }
    if (family == "unifont") {
        return L"Unifont";
    }
    return L"Microsoft YaHei UI";
}

void SetChecked(HWND control, bool checked) {
    if (control != nullptr) {
        ::SendMessageW(control, BM_SETCHECK, checked ? BST_CHECKED : BST_UNCHECKED, 0);
    }
}

bool IsChecked(HWND control) {
    return control != nullptr && ::SendMessageW(control, BM_GETCHECK, 0, 0) == BST_CHECKED;
}

void SelectComboByData(HWND combo, intptr_t data) {
    const int index = ComboIndexByData(combo, data);
    if (index >= 0) {
        ::SendMessageW(combo, CB_SETCURSEL, static_cast<WPARAM>(index), 0);
    }
}

}  // namespace

void SettingsWindow::ReloadAll() {
    loading_ = true;
    std::string json;
    if (backend_ != nullptr) {
        json = backend_->GetConfigJson();
    }
    SettingsDocument document;
    std::string error;
    if (ParseSettingsJson(json, document, &error)) {
        document_ = std::move(document);
    } else {
        document_ = SettingsDocument{};
        SetStatus(L"读取配置失败：" + WidenOrEmpty(error), 2);
    }

    if (controls_.fontFamily != nullptr) {
        std::size_t count = 0;
        const FontFamilyOption* families = FontFamilies(&count);
        intptr_t selected = 0;
        for (std::size_t i = 0; i < count; ++i) {
            if (document_.font.family == families[i].id) {
                selected = static_cast<intptr_t>(i);
            }
        }
        SelectComboByData(controls_.fontFamily, selected);
    }
    detail::SetWindowTextString(controls_.fontSize, FormatNumber(document_.font.size));
    SetChecked(controls_.followPet, document_.font.followPet);

    detail::SetWindowTextString(controls_.gravity, FormatNumber(document_.physics.gravity));
    detail::SetWindowTextString(controls_.restitution, FormatNumber(document_.physics.restitution));
    detail::SetWindowTextString(controls_.friction, FormatNumber(document_.physics.groundFriction));
    detail::SetWindowTextString(controls_.throwPower, FormatNumber(document_.physics.throwPower));
    SetChecked(controls_.ceilingBounce, document_.physics.ceilingBounce);
    SetChecked(controls_.petCollision, document_.physics.petCollision);

    detail::SetWindowTextString(controls_.memoryRounds, FormatNumber(document_.chatMemoryRounds));
    detail::SetWindowTextString(controls_.imageLimit, FormatNumber(document_.chatImageLimit));
    detail::SetWindowTextString(controls_.sleepAfter, FormatNumber(document_.sleepAfterSec));
    SetChecked(controls_.whisperImage, document_.whisperImageEnabled);
    SetChecked(controls_.chatImage, document_.chatImageEnabled);
    SetChecked(controls_.confine, document_.confineToScreen);
    SetChecked(controls_.autostart, document_.autostart);

    detail::SetWindowTextString(controls_.entryName, L"当前条目：" + WidenOrEmpty(document_.entryName));
    const std::string version = document_.version.empty() ? std::string("unknown") : document_.version;
    detail::SetWindowTextString(controls_.version, L"版本：" + WidenOrEmpty(version));

    ReloadPets(0);
    LoadMeta();
    LoadAiSettings();
    UpdateFontPreview();
    loading_ = false;
}

void SettingsWindow::ReloadPets(std::size_t selectIndex) {
    if (controls_.petList == nullptr) {
        return;
    }
    ::SendMessageW(controls_.petList, LB_RESETCONTENT, 0, 0);
    for (std::size_t i = 0; i < document_.pets.size(); ++i) {
        const PetEntry& pet = document_.pets[i];
        std::wstring label = WidenOrEmpty(pet.name.empty() ? pet.id : pet.name);
        label += L"  ·  ";
        label += WidenOrEmpty(pet.id);
        const LRESULT index = ::SendMessageW(controls_.petList, LB_ADDSTRING, 0,
                                             reinterpret_cast<LPARAM>(label.c_str()));
        if (index >= 0) {
            ::SendMessageW(controls_.petList, LB_SETITEMDATA, static_cast<WPARAM>(index),
                           static_cast<LPARAM>(i));
        }
    }

    const bool hasPets = !document_.pets.empty();
    for (HWND control : {controls_.petName, controls_.petSize, controls_.petSizeSpin, controls_.petDisplay,
                         controls_.petCorner, controls_.marginX, controls_.marginXSpin, controls_.marginY,
                         controls_.marginYSpin, controls_.balance, controls_.whisper, controls_.workStatus,
                         controls_.fixed, controls_.removePet, controls_.addPet}) {
        ::EnableWindow(control, hasPets);
    }
    ::EnableWindow(controls_.addPet, hasPets);

    if (!hasPets) {
        selectedPet_ = 0;
        for (HWND control : {controls_.petName, controls_.petSize, controls_.marginX, controls_.marginY}) {
            detail::SetWindowTextString(control, L"");
        }
        return;
    }

    if (selectIndex >= document_.pets.size()) {
        selectIndex = document_.pets.size() - 1;
    }
    selectedPet_ = selectIndex;
    ::SendMessageW(controls_.petList, LB_SETCURSEL, static_cast<WPARAM>(selectedPet_), 0);
    LoadPetFields();
}

void SettingsWindow::LoadPetFields() {
    if (document_.pets.empty() || selectedPet_ >= document_.pets.size()) {
        return;
    }
    const PetEntry& pet = document_.pets[selectedPet_];
    detail::SetWindowTextString(controls_.petName, WidenOrEmpty(pet.name));
    detail::SetWindowTextString(controls_.petSize, FormatNumber(pet.size));
    SelectComboByData(controls_.petDisplay, static_cast<intptr_t>(pet.display));
    SelectComboByData(controls_.petCorner, static_cast<intptr_t>(pet.corner));
    detail::SetWindowTextString(controls_.marginX, FormatNumber(pet.marginX));
    detail::SetWindowTextString(controls_.marginY, FormatNumber(pet.marginY));
    SetChecked(controls_.balance, pet.balanceEnabled);
    SetChecked(controls_.whisper, pet.whisperEnabled);
    SetChecked(controls_.workStatus, pet.workStatusEnabled);
    SetChecked(controls_.fixed, pet.fixedEnabled);
}

bool SettingsWindow::CommitPetFields(std::string* error) {
    if (document_.pets.empty() || selectedPet_ >= document_.pets.size()) {
        return true;
    }
    PetEntry& pet = document_.pets[selectedPet_];
    pet.name = NarrowOrEmpty(TrimWide(detail::GetWindowTextString(controls_.petName)));
    int size = 0;
    if (!ParseInteger(detail::GetWindowTextString(controls_.petSize), size)) {
        if (error != nullptr) {
            *error = "大小必须是整数（像素）";
        }
        return false;
    }
    pet.size = size;
    double margin = 0.0;
    if (!ParseNumber(detail::GetWindowTextString(controls_.marginX), margin)) {
        if (error != nullptr) {
            *error = "水平边距必须是数字";
        }
        return false;
    }
    pet.marginX = margin;
    if (!ParseNumber(detail::GetWindowTextString(controls_.marginY), margin)) {
        if (error != nullptr) {
            *error = "垂直边距必须是数字";
        }
        return false;
    }
    pet.marginY = margin;
    const intptr_t display = ComboDataOfSelection(controls_.petDisplay);
    if (display >= 0) {
        pet.display = static_cast<DisplayMode>(display);
    }
    const intptr_t corner = ComboDataOfSelection(controls_.petCorner);
    if (corner >= 0) {
        pet.corner = static_cast<Corner>(corner);
    }
    pet.balanceEnabled = IsChecked(controls_.balance);
    pet.whisperEnabled = IsChecked(controls_.whisper);
    pet.workStatusEnabled = IsChecked(controls_.workStatus);
    pet.fixedEnabled = IsChecked(controls_.fixed);
    return true;
}

bool SettingsWindow::CommitGlobalFields(std::string* error) {
    auto fail = [error](const char* message) {
        if (error != nullptr) {
            *error = message;
        }
        return false;
    };

    const intptr_t familyIndex = ComboDataOfSelection(controls_.fontFamily);
    if (familyIndex >= 0) {
        std::size_t count = 0;
        const FontFamilyOption* families = FontFamilies(&count);
        if (static_cast<std::size_t>(familyIndex) < count) {
            document_.font.family = families[familyIndex].id;
        }
    }
    int fontSize = 0;
    if (!ParseInteger(detail::GetWindowTextString(controls_.fontSize), fontSize)) {
        return fail("字号必须是整数");
    }
    document_.font.size = fontSize;
    document_.font.followPet = IsChecked(controls_.followPet);

    double number = 0.0;
    if (!ParseNumber(detail::GetWindowTextString(controls_.gravity), number)) {
        return fail("重力必须是数字");
    }
    document_.physics.gravity = number;
    if (!ParseNumber(detail::GetWindowTextString(controls_.restitution), number)) {
        return fail("弹性系数必须是数字");
    }
    document_.physics.restitution = number;
    if (!ParseNumber(detail::GetWindowTextString(controls_.friction), number)) {
        return fail("地面摩擦必须是数字");
    }
    document_.physics.groundFriction = number;
    if (!ParseNumber(detail::GetWindowTextString(controls_.throwPower), number)) {
        return fail("抛掷力度必须是数字");
    }
    document_.physics.throwPower = number;
    document_.physics.ceilingBounce = IsChecked(controls_.ceilingBounce);
    document_.physics.petCollision = IsChecked(controls_.petCollision);

    int integer = 0;
    if (!ParseInteger(detail::GetWindowTextString(controls_.memoryRounds), integer)) {
        return fail("记忆轮数必须是整数");
    }
    document_.chatMemoryRounds = integer;
    if (!ParseInteger(detail::GetWindowTextString(controls_.imageLimit), integer)) {
        return fail("配图上限必须是整数");
    }
    document_.chatImageLimit = integer;
    if (!ParseInteger(detail::GetWindowTextString(controls_.sleepAfter), integer)) {
        return fail("超时睡觉秒数必须是整数");
    }
    document_.sleepAfterSec = integer;
    document_.whisperImageEnabled = IsChecked(controls_.whisperImage);
    document_.chatImageEnabled = IsChecked(controls_.chatImage);
    document_.confineToScreen = IsChecked(controls_.confine);
    return true;
}

void SettingsWindow::LoadMeta() {
    if (backend_ == nullptr) {
        return;
    }
    metaUser_.clear();
    metaDefault_.clear();
    metaAnimations_.clear();
    metaMemes_.clear();
    const Json root = Json::parse(backend_->GetMetaJson(), nullptr, false);
    if (!root.is_discarded() && root.is_object()) {
        auto read = [&root](const char* key, std::string& target) {
            const auto it = root.find(key);
            if (it != root.end() && it->is_string()) {
                target = it->get<std::string>();
            }
        };
        read("user", metaUser_);
        read("default", metaDefault_);
        read("animations", metaAnimations_);
        read("memes", metaMemes_);
    }
    detail::SetWindowTextString(controls_.metaUser, L"用户配置：" + WidenOrEmpty(metaUser_));
    detail::SetWindowTextString(controls_.metaDefault, L"内置默认：" + WidenOrEmpty(metaDefault_));
    detail::SetWindowTextString(controls_.metaAnimations, L"动画素材：" + WidenOrEmpty(metaAnimations_));
    detail::SetWindowTextString(controls_.metaMemes, L"表情包：" + WidenOrEmpty(metaMemes_));
}

void SettingsWindow::PopulateModelCombo() {
    if (controls_.aiModel == nullptr) {
        return;
    }
    ::SendMessageW(controls_.aiModel, CB_RESETCONTENT, 0, 0);
    const intptr_t providerIndex = ComboDataOfSelection(controls_.aiProvider);
    if (providerIndex < 0 || static_cast<std::size_t>(providerIndex) >= modelsByProvider_.size()) {
        return;
    }
    const auto& models = modelsByProvider_[static_cast<std::size_t>(providerIndex)];
    for (std::size_t i = 0; i < models.size(); ++i) {
        const std::wstring label = WidenOrEmpty(models[i].second.empty() ? models[i].first : models[i].second);
        ComboAdd(controls_.aiModel, label, static_cast<intptr_t>(i));
    }
    intptr_t selected = 0;
    for (std::size_t i = 0; i < models.size(); ++i) {
        if (models[i].first == aiModel_) {
            selected = static_cast<intptr_t>(i);
        }
    }
    if (!models.empty()) {
        SelectComboByData(controls_.aiModel, selected);
    }
}

void SettingsWindow::SetAiHint() {
    if (controls_.aiHint == nullptr) {
        return;
    }
    std::wstring text;
    if (aiHasKey_) {
        text = L"已配置密钥；留空保存 = 保持不变。";
    } else {
        text = L"尚未配置密钥；保存后由宿主落 DPAPI。";
    }
    if (aiProvider_.empty()) {
        text += L" 当前跟随「本地服务」配置的模型。";
    } else {
        text += L" 当前服务商：";
        text += WidenOrEmpty(aiProvider_);
        if (!aiModel_.empty()) {
            text += L" / ";
            text += WidenOrEmpty(aiModel_);
        }
    }
    detail::SetWindowTextString(controls_.aiHint, text);
}

void SettingsWindow::LoadAiSettings() {
    if (controls_.aiProvider == nullptr || backend_ == nullptr) {
        return;
    }
    aiProvider_.clear();
    aiModel_.clear();
    aiBaseUrl_.clear();
    aiHasKey_ = false;
    const Json settings = Json::parse(backend_->GetAiSettingsJson(), nullptr, false);
    if (!settings.is_discarded() && settings.is_object()) {
        auto readString = [&settings](const char* key, std::string& target) {
            const auto it = settings.find(key);
            if (it != settings.end() && it->is_string()) {
                target = it->get<std::string>();
            }
        };
        readString("provider", aiProvider_);
        readString("model", aiModel_);
        readString("baseUrl", aiBaseUrl_);
        const auto hasKey = settings.find("hasKey");
        if (hasKey != settings.end() && hasKey->is_boolean()) {
            aiHasKey_ = hasKey->get<bool>();
        }
    }

    providers_.clear();
    modelsByProvider_.clear();
    const Json models = Json::parse(backend_->GetModelsJson(), nullptr, false);
    if (!models.is_discarded() && models.is_object()) {
        const auto providers = models.find("providers");
        if (providers != models.end() && providers->is_array()) {
            for (const Json& provider : *providers) {
                if (!provider.is_object()) {
                    continue;
                }
                const auto id = provider.find("id");
                if (id == provider.end() || !id->is_string()) {
                    continue;
                }
                std::string name = id->get<std::string>();
                const auto nameValue = provider.find("name");
                if (nameValue != provider.end() && nameValue->is_string()) {
                    name = nameValue->get<std::string>();
                }
                std::vector<std::pair<std::string, std::string>> providerModels;
                const auto modelList = provider.find("models");
                if (modelList != provider.end() && modelList->is_array()) {
                    for (const Json& model : *modelList) {
                        if (!model.is_object()) {
                            continue;
                        }
                        const auto modelId = model.find("id");
                        if (modelId == model.end() || !modelId->is_string()) {
                            continue;
                        }
                        std::string modelName = modelId->get<std::string>();
                        const auto modelNameValue = model.find("name");
                        if (modelNameValue != model.end() && modelNameValue->is_string()) {
                            modelName = modelNameValue->get<std::string>();
                        }
                        providerModels.emplace_back(modelId->get<std::string>(), modelName);
                    }
                }
                providers_.emplace_back(id->get<std::string>(), name);
                modelsByProvider_.push_back(std::move(providerModels));
            }
        }
    }

    ::SendMessageW(controls_.aiProvider, CB_RESETCONTENT, 0, 0);
    intptr_t selected = 0;
    for (std::size_t i = 0; i < providers_.size(); ++i) {
        ComboAdd(controls_.aiProvider, WidenOrEmpty(providers_[i].second), static_cast<intptr_t>(i));
        if (providers_[i].first == aiProvider_) {
            selected = static_cast<intptr_t>(i);
        }
    }
    if (!providers_.empty()) {
        SelectComboByData(controls_.aiProvider, selected);
    }
    PopulateModelCombo();
    detail::SetWindowTextString(controls_.aiBaseUrl, WidenOrEmpty(aiBaseUrl_));
    detail::SetWindowTextString(controls_.aiKey, L"");
    SetAiHint();
}
// ---------------------------------------------------------------------------
// 状态 / 交互
// ---------------------------------------------------------------------------

void SettingsWindow::SetStatus(const std::wstring& text, int kind) {
    statusKind_ = kind;
    detail::SetWindowTextString(controls_.status, text);
    if (controls_.status != nullptr) {
        ::InvalidateRect(controls_.status, nullptr, TRUE);
    }
}

void SettingsWindow::SetBusy(bool busy) {
    busy_ = busy;
    if (controls_.save != nullptr) {
        ::EnableWindow(controls_.save, busy ? FALSE : TRUE);
    }
}

void SettingsWindow::UpdateSpinBuddy() {
    auto setRange = [](HWND spin, int low, int high) {
        if (spin != nullptr) {
            ::SendMessageW(spin, UDM_SETRANGE32, static_cast<WPARAM>(low), static_cast<LPARAM>(high));
        }
    };
    setRange(controls_.petSizeSpin, kPetSizeMin, kPetSizeMax);
    setRange(controls_.marginXSpin, 0, 2000);
    setRange(controls_.marginYSpin, 0, 2000);
    setRange(controls_.fontSizeSpin, kFontSizeMin, kFontSizeMax);
    setRange(controls_.gravitySpin, 0, 1000000);
    setRange(controls_.memoryRoundsSpin, 0, 100);
    setRange(controls_.imageLimitSpin, 0, 1000);
    setRange(controls_.sleepAfterSpin, 0, kSleepAfterSecMax);
}

void SettingsWindow::UpdateFontPreview() {
    if (controls_.fontPreview == nullptr) {
        return;
    }
    int size = document_.font.size;
    int typed = 0;
    if (ParseInteger(detail::GetWindowTextString(controls_.fontSize), typed)) {
        size = typed;
    }
    std::string family = document_.font.family;
    const intptr_t index = ComboDataOfSelection(controls_.fontFamily);
    if (index >= 0) {
        std::size_t count = 0;
        const FontFamilyOption* families = FontFamilies(&count);
        if (static_cast<std::size_t>(index) < count) {
            family = families[index].id;
        }
    }
    LOGFONTW font = detail::QueryMessageLogFont(dpi_);
    font.lfHeight = -ScaleForDpi(ClampInt(size, 8, 72), dpi_);
    font.lfWeight = FW_NORMAL;
    font.lfItalic = FALSE;
    font.lfUnderline = FALSE;
    const std::wstring face = FaceForFamily(family);
    wcscpy_s(font.lfFaceName, LF_FACESIZE, face.c_str());
    if (fontPreview_ != nullptr) {
        ::DeleteObject(fontPreview_);
        fontPreview_ = nullptr;
    }
    fontPreview_ = ::CreateFontIndirectW(&font);
    detail::ApplyWindowFont(controls_.fontPreview, fontPreview_);
}

void SettingsWindow::OnCommand(int id, int notification) {
    switch (id) {
        case IDCANCEL:
            Close();
            break;
        case IDOK:  // 默认按钮：Enter 即保存（对话框标准行为）
        case kIdSave:
            if (notification == BN_CLICKED || id == IDOK) {
                Save(false);
            }
            break;
        case kIdAddPet: {
            std::string error;
            if (!CommitPetFields(&error)) {
                SetStatus(WidenOrEmpty(error), 2);
                break;
            }
            if (document_.pets.empty()) {
                SetStatus(L"没有可复制的模板宠物", 2);
                break;
            }
            const std::string newId = NextPetId(document_.pets);
            document_.pets.push_back(MakePetFromTemplate(document_.pets.front(), newId));
            ReloadPets(document_.pets.size() - 1);
            SetStatus(L"已新增宠物 " + WidenOrEmpty(newId) + L"（保存后生效）", 1);
            break;
        }
        case kIdRemovePet: {
            if (document_.pets.size() <= 1) {
                SetStatus(L"至少保留一只宠物", 2);
                break;
            }
            if (selectedPet_ >= document_.pets.size()) {
                break;
            }
            const std::wstring name = WidenOrEmpty(document_.pets[selectedPet_].name.empty()
                                                        ? document_.pets[selectedPet_].id
                                                        : document_.pets[selectedPet_].name);
            const std::wstring message = L"删除宠物「" + name + L"」？保存后生效。";
            if (::MessageBoxW(hwnd_, message.c_str(), L"删除宠物", MB_YESNO | MB_ICONQUESTION) != IDYES) {
                break;
            }
            document_.pets.erase(document_.pets.begin() + static_cast<std::ptrdiff_t>(selectedPet_));
            ReloadPets(std::min(selectedPet_, document_.pets.size() - 1));
            SetStatus(L"已删除（保存后生效）", 1);
            break;
        }
        case kIdPetList:
            if (notification == LBN_SELCHANGE) {
                const int selection = static_cast<int>(::SendMessageW(controls_.petList, LB_GETCURSEL, 0, 0));
                if (selection < 0 || static_cast<std::size_t>(selection) == selectedPet_) {
                    break;
                }
                std::string error;
                if (!CommitPetFields(&error)) {
                    SetStatus(WidenOrEmpty(error), 2);
                }
                selectedPet_ = static_cast<std::size_t>(selection);
                LoadPetFields();
            }
            break;
        case kIdFontFamily:
            if (notification == CBN_SELCHANGE) {
                UpdateFontPreview();
            }
            break;
        case kIdFontSize:
            if (notification == EN_CHANGE) {
                UpdateFontPreview();
            }
            break;
        case kIdAiProvider:
            if (notification == CBN_SELCHANGE) {
                PopulateModelCombo();
            }
            break;
        case kIdAiSave:
            if (notification == BN_CLICKED) {
                SaveAiAndMaybeTest(false);
            }
            break;
        case kIdAiTest:
            if (notification == BN_CLICKED) {
                SaveAiAndMaybeTest(true);
            }
            break;
        case kIdOpenConfigDir:
            if (notification == BN_CLICKED) {
                OpenDirectoryOf(metaUser_);
            }
            break;
        case kIdOpenAnimDir:
            if (notification == BN_CLICKED) {
                OpenDirectoryOf(metaAnimations_);
            }
            break;
        case kIdReset:
            if (notification == BN_CLICKED) {
                ResetToDefaults();
            }
            break;
        case kIdAutostart:
            if (notification == BN_CLICKED) {
                ToggleAutostart();
            }
            break;
        default:
            break;
    }
}

void SettingsWindow::Save(bool force) {
    if (busy_) {
        return;
    }
    std::string error;
    if (!CommitPetFields(&error) || !CommitGlobalFields(&error)) {
        SetStatus(WidenOrEmpty(error), 2);
        return;
    }
    const std::vector<ValidationIssue> issues = ValidateSettings(document_);
    if (!issues.empty()) {
        const ValidationIssue& issue = issues.front();
        int page = kPagePets;
        if (issue.field.rfind("physics.", 0) == 0) {
            page = kPagePhysics;
        } else if (issue.field.rfind("font.", 0) == 0) {
            page = kPageAppearance;
        } else if (issue.field == "sleepAfterSec" || issue.field == "chatMemoryRounds" ||
                   issue.field == "chatImageLimit") {
            page = kPageBehavior;
        } else if (issue.field.rfind("whisperModel", 0) == 0 || issue.field.rfind("chatModel", 0) == 0) {
            page = kPageAi;
        }
        if (issue.petIndex >= 0 && static_cast<std::size_t>(issue.petIndex) < document_.pets.size()) {
            selectedPet_ = static_cast<std::size_t>(issue.petIndex);
            ::SendMessageW(controls_.petList, LB_SETCURSEL, static_cast<WPARAM>(selectedPet_), 0);
            LoadPetFields();
            page = kPagePets;
        }
        SelectTab(page);
        SetStatus(WidenOrEmpty(issue.message), 2);
        return;
    }

    SetBusy(true);
    SetStatus(L"正在保存…", 0);
    const std::string json = SerializeSaveRequestJson(document_);
    std::string saveError;
    const bool ok = backend_ != nullptr && backend_->SaveConfigJson(json, force, &saveError);
    if (ok) {
        ReloadAll();
        SetStatus(L"已保存，桌面宠物已按新配置重建", 1);
        SetBusy(false);
        return;
    }
    SetBusy(false);
    const std::string prefix = "NEED_CONFIRM: ";
    if (saveError.rfind(prefix, 0) == 0) {
        const std::string path = saveError.substr(prefix.size());
        const std::wstring message = L"用户配置文件无法解析：\n" + WidenOrEmpty(path) +
                                     L"\n\n继续保存会用白名单重建该文件（文件里剩余的内容会丢失）。是否重建？";
        if (::MessageBoxW(hwnd_, message.c_str(), L"配置文件损坏", MB_YESNO | MB_ICONWARNING) == IDYES) {
            Save(true);
        } else {
            SetStatus(L"已取消保存，配置文件未改动", 2);
        }
        return;
    }
    SetStatus(L"保存失败：" + WidenOrEmpty(saveError), 2);
}

void SettingsWindow::ResetToDefaults() {
    if (busy_) {
        return;
    }
    if (::MessageBoxW(hwnd_, L"用内置默认配置整份覆盖用户配置？（手写的精调字段会丢失）", L"恢复默认配置",
                      MB_YESNO | MB_ICONWARNING) != IDYES) {
        return;
    }
    SetBusy(true);
    SetStatus(L"正在恢复默认…", 0);
    std::string error;
    const bool ok = backend_ != nullptr && backend_->ResetToDefaults(&error);
    SetBusy(false);
    if (ok) {
        ReloadAll();
        SetStatus(L"已恢复默认配置", 1);
    } else {
        SetStatus(L"恢复失败：" + WidenOrEmpty(error), 2);
    }
}

void SettingsWindow::SaveAiAndMaybeTest(bool testOnly) {
    if (busy_) {
        return;
    }
    std::string providerId;
    std::string modelId;
    const intptr_t providerIndex = ComboDataOfSelection(controls_.aiProvider);
    if (providerIndex >= 0 && static_cast<std::size_t>(providerIndex) < providers_.size()) {
        providerId = providers_[static_cast<std::size_t>(providerIndex)].first;
        const intptr_t modelIndex = ComboDataOfSelection(controls_.aiModel);
        const auto& models = modelsByProvider_[static_cast<std::size_t>(providerIndex)];
        if (modelIndex >= 0 && static_cast<std::size_t>(modelIndex) < models.size()) {
            modelId = models[static_cast<std::size_t>(modelIndex)].first;
        }
    }
    const std::string baseUrl = NarrowOrEmpty(TrimWide(detail::GetWindowTextString(controls_.aiBaseUrl)));
    const std::string apiKey = NarrowOrEmpty(TrimWide(detail::GetWindowTextString(controls_.aiKey)));

    Json root = Json::object();
    root["provider"] = providerId;
    root["model"] = modelId;
    root["baseUrl"] = baseUrl;
    root["apiKey"] = apiKey;

    std::string error;
    if (backend_ == nullptr || !backend_->SaveAiSettingsJson(root.dump(), &error)) {
        SetStatus(L"AI 设置保存失败：" + WidenOrEmpty(error), 2);
        return;
    }
    aiProvider_ = providerId;
    aiModel_ = modelId;
    aiBaseUrl_ = baseUrl;
    if (!apiKey.empty()) {
        aiHasKey_ = true;
        detail::SetWindowTextString(controls_.aiKey, L"");
    }
    SetAiHint();
    if (testOnly) {
        TestProvider();
    } else {
        SetStatus(L"AI 设置已保存", 1);
    }
}

void SettingsWindow::TestProvider() {
    SetStatus(L"正在测试生成…", 0);
    std::string message;
    const bool ok = backend_ != nullptr && backend_->TestProvider(&message);
    SetStatus((ok ? L"测试成功：" : L"测试失败：") + WidenOrEmpty(message), ok ? 1 : 2);
}

void SettingsWindow::ToggleAutostart() {
    if (loading_) {
        return;
    }
    const bool enabled = IsChecked(controls_.autostart);
    std::string error;
    if (backend_ != nullptr && backend_->SetAutostart(enabled, &error)) {
        SetStatus(enabled ? L"已开启开机自启" : L"已关闭开机自启", 1);
        return;
    }
    SetChecked(controls_.autostart, !enabled);
    SetStatus(L"开机自启设置失败：" + WidenOrEmpty(error), 2);
}

void SettingsWindow::OpenDirectoryOf(const std::string& path) {
    if (path.empty()) {
        SetStatus(L"路径未知，无法打开目录", 2);
        return;
    }
    std::filesystem::path target = std::filesystem::path(WidenOrEmpty(path));
    if (target.has_parent_path() && target.has_extension()) {
        target = target.parent_path();
    }
    std::error_code code;
    if (!std::filesystem::exists(target, code)) {
        SetStatus(L"目录不存在：" + target.wstring(), 2);
        return;
    }
    ::ShellExecuteW(hwnd_, L"open", target.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

// ---------------------------------------------------------------------------
// 消息处理
// ---------------------------------------------------------------------------

LRESULT CALLBACK SettingsWindow::WindowProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
    SettingsWindow* self = reinterpret_cast<SettingsWindow*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        auto* create = reinterpret_cast<CREATESTRUCTW*>(lparam);
        self = static_cast<SettingsWindow*>(create->lpCreateParams);
        if (self != nullptr) {
            self->hwnd_ = hwnd;
            ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
    }
    if (self == nullptr) {
        return ::DefWindowProcW(hwnd, message, wparam, lparam);
    }
    return self->HandleMessage(message, wparam, lparam);
}

LRESULT SettingsWindow::HandleMessage(UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
        case WM_CREATE:
            CreateControls();
            return 0;
        case WM_SIZE:
            LayoutPages();
            return 0;
        case WM_ERASEBKGND: {
            RECT rect{};
            ::GetClientRect(hwnd_, &rect);
            detail::FillRectWithColor(reinterpret_cast<HDC>(wparam), rect, theme_.window);
            return 1;
        }
        case WM_CTLCOLORSTATIC: {
            HDC dc = reinterpret_cast<HDC>(wparam);
            HWND control = reinterpret_cast<HWND>(lparam);
            const int id = control != nullptr ? ::GetDlgCtrlID(control) : 0;
            COLORREF textColor = ColorOf(theme_.text);
            if (id == kIdStatus) {
                if (statusKind_ == 1) {
                    textColor = ColorOf(theme_.ok);
                } else if (statusKind_ == 2) {
                    textColor = ColorOf(theme_.error);
                } else {
                    textColor = ColorOf(theme_.muted);
                }
            } else if (id == kIdAiHint) {
                textColor = ColorOf(theme_.muted);
            }
            ::SetTextColor(dc, textColor);
            ::SetBkColor(dc, ColorOf(theme_.window));
            return reinterpret_cast<LRESULT>(windowBrush_);
        }
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORLISTBOX: {
            HDC dc = reinterpret_cast<HDC>(wparam);
            ::SetTextColor(dc, ColorOf(theme_.editText));
            ::SetBkColor(dc, ColorOf(theme_.editBackground));
            return reinterpret_cast<LRESULT>(editBrush_);
        }
        case WM_CTLCOLORBTN:
            return reinterpret_cast<LRESULT>(windowBrush_);
        case WM_COMMAND:
            OnCommand(LOWORD(wparam), HIWORD(wparam));
            return 0;
        case WM_NOTIFY: {
            const NMHDR* header = reinterpret_cast<const NMHDR*>(lparam);
            if (header != nullptr && header->idFrom == static_cast<UINT_PTR>(kIdTab) &&
                header->code == TCN_SELCHANGE) {
                SelectTab(TabCtrl_GetCurSel(controls_.tab));
            }
            return 0;
        }
        case WM_DPICHANGED: {
            dpi_ = static_cast<int>(HIWORD(wparam));
            const RECT* suggested = reinterpret_cast<const RECT*>(lparam);
            if (suggested != nullptr) {
                ::SetWindowPos(hwnd_, nullptr, suggested->left, suggested->top, suggested->right - suggested->left,
                               suggested->bottom - suggested->top, SWP_NOZORDER | SWP_NOACTIVATE);
            }
            ApplyTheme();
            LayoutPages();
            UpdateFontPreview();
            return 0;
        }
        case WM_SETTINGCHANGE:
        case WM_THEMECHANGED:
            ApplyTheme();
            LayoutPages();
            UpdateFontPreview();
            return 0;
        case WM_GETMINMAXINFO: {
            auto* info = reinterpret_cast<MINMAXINFO*>(lparam);
            if (info != nullptr) {
                info->ptMinTrackSize.x = ScaleForDpi(720, dpi_);
                info->ptMinTrackSize.y = ScaleForDpi(560, dpi_);
            }
            return 0;
        }
        case WM_CLOSE:
            ::ShowWindow(hwnd_, SW_HIDE);
            return 0;
        case WM_DESTROY:
            hwnd_ = nullptr;
            return 0;
        default:
            break;
    }
    return ::DefWindowProcW(hwnd_, message, wparam, lparam);
}

}  // namespace dsh::ui

