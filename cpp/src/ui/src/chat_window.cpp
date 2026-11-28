#include "dsh/ui/chat_window.h"

#include <imm.h>
#include <richedit.h>
#include <shellapi.h>
#include <uxtheme.h>
#include <windowsx.h>

#include <algorithm>
#include <memory>
#include <string>
#include <utility>

#include "win_util.h"

#pragma comment(lib, "imm32.lib")

namespace dsh::ui {
namespace {

const COLORREF ColorOf(Rgb color) {
    return static_cast<COLORREF>(ToColorRef(color));
}

bool LoadRichEditLibrary() {
    static const bool loaded = []() {
        const HMODULE module = ::LoadLibraryW(L"Msftedit.dll");
        return module != nullptr;
    }();
    return loaded;
}

struct ReplyPayload {
    std::string petId;
    std::string text;
};

}  // namespace

ChatWindow::ChatWindow(ChatBackend* backend, std::string petId, std::string petName)
    : backend_(backend), petId_(std::move(petId)), petName_(std::move(petName)) {
    richEditLoaded_ = LoadRichEditLibrary();
}

ChatWindow::~ChatWindow() {
    if (backend_ != nullptr) {
        backend_->SetReplySink(std::function<void(std::string_view, std::string_view)>());
    }
    if (hwnd_ != nullptr) {
        ::SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
        ::DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    for (HFONT* font : {&fontBody_, &fontTitle_, &fontSmall_}) {
        if (*font != nullptr) {
            ::DeleteObject(*font);
            *font = nullptr;
        }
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

bool ChatWindow::Create(HINSTANCE instance) {
    instance_ = instance;
    className_ = L"DshPetNgChatWindowClass";

    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.style = CS_HREDRAW | CS_VREDRAW;
    windowClass.lpfnWndProc = &ChatWindow::WindowProc;
    windowClass.hInstance = instance;
    windowClass.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
    windowClass.hIcon = ::LoadIconW(nullptr, IDI_APPLICATION);
    windowClass.hbrBackground = nullptr;
    windowClass.lpszClassName = className_.c_str();
    if (::RegisterClassExW(&windowClass) == 0 && ::GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return false;
    }

    const std::wstring title = L"与「" + WidenOrEmpty(petName_.empty() ? petId_ : petName_) + L"」对话";
    HWND hwnd = ::CreateWindowExW(0, className_.c_str(), title.c_str(), WS_OVERLAPPEDWINDOW, CW_USEDEFAULT,
                                  CW_USEDEFAULT, 620, 640, nullptr, nullptr, instance, this);
    if (hwnd == nullptr) {
        return false;
    }
    hwnd_ = hwnd;
    dpi_ = detail::QueryDpi(hwnd_);
    ApplyTheme();
    Layout();
    RegisterReplySink();

    const int width = ScaleForDpi(620, dpi_);
    const int height = ScaleForDpi(640, dpi_);
    ::SetWindowPos(hwnd_, nullptr, 0, 0, width, height, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    return true;
}

void ChatWindow::CreateControls() {
    history_ = ::CreateWindowExW(WS_EX_CLIENTEDGE, richEditLoaded_ ? MSFTEDIT_CLASS : L"EDIT", L"",
                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_READONLY |
                                     ES_AUTOVSCROLL,
                                 0, 0, 10, 10, hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdHistory)),
                                 instance_, nullptr);
    if (history_ != nullptr && richEditLoaded_) {
        ::SendMessageW(history_, EM_SETREADONLY, TRUE, 0);
    }

    input_ = ::CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                               WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL |
                                   ES_WANTRETURN,
                               0, 0, 10, 10, hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdInput)),
                               instance_, nullptr);
    if (input_ != nullptr) {
        ::SetWindowLongPtrW(input_, GWLP_USERDATA, 0);
        inputProc_ = reinterpret_cast<WNDPROC>(::SetWindowLongPtrW(
            input_, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&ChatWindow::InputProc)));
    }

    send_ = ::CreateWindowExW(0, L"BUTTON", L"发送", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 0, 0,
                              10, 10, hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdSend)),
                              instance_, nullptr);
    status_ = ::CreateWindowExW(0, L"STATIC", L"历史来自 memory（宿主按 chatMemoryRounds 截取）。",
                                WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX, 0, 0, 10, 10, hwnd_,
                                reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdStatus)), instance_, nullptr);
}

void ChatWindow::ApplyTheme() {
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
        detail::ApplyControlTheme(hwnd_, dark, highContrast);
        detail::ApplyControlTheme(input_, dark, highContrast);
        detail::ApplyControlTheme(history_, dark, highContrast);
        detail::ApplyControlTheme(send_, dark, highContrast);
        if (history_ != nullptr) {
            ::SendMessageW(history_, EM_SETBKGNDCOLOR, 0, static_cast<LPARAM>(ColorOf(theme_.editBackground)));
        }
        ::RedrawWindow(hwnd_, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
    }
    Layout();
    applyingTheme_ = false;
}

void ChatWindow::RecreateFonts() {
    for (HFONT* font : {&fontBody_, &fontTitle_, &fontSmall_}) {
        if (*font != nullptr) {
            ::DeleteObject(*font);
            *font = nullptr;
        }
    }
    const LOGFONTW base = detail::QueryMessageLogFont(dpi_);
    fontBody_ = detail::CreateUiFont(base, metrics_.bodyFontPx, FW_NORMAL);
    fontTitle_ = detail::CreateUiFont(base, metrics_.titleFontPx, FW_SEMIBOLD);
    fontSmall_ = detail::CreateUiFont(base, metrics_.smallFontPx, FW_NORMAL);
    detail::ApplyWindowFont(history_, fontBody_);
    detail::ApplyWindowFont(input_, fontBody_);
    detail::ApplyWindowFont(send_, fontBody_);
    detail::ApplyWindowFont(status_, fontSmall_);
}

void ChatWindow::Layout() {
    if (hwnd_ == nullptr || history_ == nullptr) {
        return;
    }
    RECT client{};
    ::GetClientRect(hwnd_, &client);
    const int pad = metrics_.pad;
    const int gap = metrics_.gap;
    const int width = std::max(80, static_cast<int>(client.right) - 2 * pad);
    const int sendW = ScaleForDpi(96, dpi_);
    const int inputH = std::max(metrics_.controlH * 2, metrics_.bodyFontPx * 3);
    const int statusH = metrics_.bodyFontPx + 4;
    const int inputY = static_cast<int>(client.bottom) - pad - inputH;
    const int sendY = static_cast<int>(client.bottom) - pad - metrics_.buttonH;
    const int statusY = inputY - gap - statusH;
    const int historyH = std::max(40, statusY - gap - pad);

    ::MoveWindow(history_, pad, pad, width, historyH, TRUE);
    ::MoveWindow(status_, pad, statusY, width, statusH, TRUE);
    ::MoveWindow(input_, pad, inputY, std::max(60, width - sendW - gap), inputH, TRUE);
    ::MoveWindow(send_, pad + width - sendW, sendY, sendW, metrics_.buttonH, TRUE);
}

void ChatWindow::Show() {
    if (hwnd_ == nullptr) {
        return;
    }
    LoadHistory();
    ::ShowWindow(hwnd_, SW_SHOWNORMAL);
    ::SetForegroundWindow(hwnd_);
    ::SetFocus(input_);
}

void ChatWindow::Hide() {
    if (hwnd_ != nullptr) {
        ::ShowWindow(hwnd_, SW_HIDE);
    }
}

void ChatWindow::Close() {
    Hide();
}

void ChatWindow::LoadHistory() {
    if (history_ == nullptr || historyLoaded_ || backend_ == nullptr) {
        return;
    }
    historyLoaded_ = true;
    ChatMemory memory;
    std::string error;
    if (!ParseChatMemoryJson(backend_->GetMemoryJson(petId_), memory, &error)) {
        SetStatus(L"读取历史失败：" + WidenOrEmpty(error), 2);
        return;
    }
    const std::vector<ChatMessage> rows =
        TruncateChatHistory(memory.messages, kChatHistoryRows, kChatHistoryCodepoints);
    ::SendMessageW(history_, WM_SETREDRAW, FALSE, 0);
    ::SetWindowTextW(history_, L"");
    for (const ChatMessage& row : rows) {
        AppendLine(row.fromUser, WidenOrEmpty(row.text), false);
    }
    ::SendMessageW(history_, WM_SETREDRAW, TRUE, 0);
    ::InvalidateRect(history_, nullptr, TRUE);
    if (rows.empty()) {
        SetStatus(L"这是第一次对话，说点什么吧（Ctrl+Enter 发送，Esc 关闭）。", 0);
    }
}

void ChatWindow::AppendAssistant(std::string_view text) {
    AppendLine(false, WidenOrEmpty(text), false);
    SetStatus(L"收到新回复。", 1);
}

void ChatWindow::AppendLine(bool fromUser, const std::wstring& text, bool error) {
    if (history_ == nullptr) {
        return;
    }
    std::wstring line = error ? std::wstring() : ChatRowPrefix(fromUser);
    line += text;
    line += L"\r\n";
    ::SendMessageW(history_, EM_SETSEL, static_cast<WPARAM>(-1), static_cast<LPARAM>(-1));
    if (richEditLoaded_) {
        CHARFORMAT2W format{};
        format.cbSize = sizeof(format);
        format.dwMask = CFM_COLOR | CFM_SIZE | CFM_FACE | CFM_BOLD;
        format.crTextColor = ColorOf(error ? theme_.error : (fromUser ? theme_.muted : theme_.text));
        format.yHeight = MulDiv(metrics_.bodyFontPx, 20 * 72, dpi_);
        format.dwEffects = fromUser ? 0 : CFE_BOLD;
        wcscpy_s(format.szFaceName, L"Microsoft YaHei UI");
        ::SendMessageW(history_, EM_SETCHARFORMAT, SCF_SELECTION, reinterpret_cast<LPARAM>(&format));
    }
    ::SendMessageW(history_, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(line.c_str()));
    ::SendMessageW(history_, EM_SCROLLCARET, 0, 0);
}

void ChatWindow::SetStatus(const std::wstring& text, int kind) {
    statusKind_ = kind;
    detail::SetWindowTextString(status_, text);
    if (status_ != nullptr) {
        ::InvalidateRect(status_, nullptr, TRUE);
    }
}

void ChatWindow::SetBusy(bool busy) {
    busy_ = busy;
    ::EnableWindow(input_, busy ? FALSE : TRUE);
    ::EnableWindow(send_, busy ? FALSE : TRUE);
}

void ChatWindow::Send() {
    if (busy_ || backend_ == nullptr || input_ == nullptr) {
        return;
    }
    std::wstring text = detail::GetWindowTextString(input_);
    while (!text.empty() && (text.back() == L'\r' || text.back() == L'\n' || text.back() == L' ')) {
        text.pop_back();
    }
    if (text.empty()) {
        SetStatus(L"先说点什么吧。", 2);
        return;
    }
    const std::string utf8 = NarrowOrEmpty(text);
    if (utf8.size() > 2000) {
        SetStatus(L"消息超过 2000 字，宿主会拒收。", 2);
        return;
    }
    SetBusy(true);
    SetStatus(L"正在发送…", 0);
    std::string error;
    const bool ok = backend_->SendChat(petId_, utf8, &error);
    SetBusy(false);
    if (!ok) {
        SetStatus(L"发送失败：" + WidenOrEmpty(error), 2);
        return;
    }
    AppendLine(true, text, false);
    detail::SetWindowTextString(input_, L"");
    SetStatus(L"已发送；回复会同时出现在气泡与这里。", 1);
    ::SetFocus(input_);
}

void ChatWindow::PositionComposition() {
    if (input_ == nullptr) {
        return;
    }
    const HIMC context = ::ImmGetContext(input_);
    if (context == nullptr) {
        return;
    }
    const DWORD selection = static_cast<DWORD>(::SendMessageW(input_, EM_GETSEL, 0, 0));
    const int length = ::GetWindowTextLengthW(input_);
    int caret = static_cast<int>(LOWORD(selection));
    if (caret > length) {
        caret = length;
    }
    if (caret < 0) {
        caret = 0;
    }
    const LRESULT packed = ::SendMessageW(input_, EM_POSFROMCHAR, static_cast<WPARAM>(caret), 0);
    COMPOSITIONFORM form{};
    form.dwStyle = CFS_POINT;
    form.ptCurrentPos.x = static_cast<LONG>(static_cast<short>(LOWORD(packed)));
    form.ptCurrentPos.y = static_cast<LONG>(static_cast<short>(HIWORD(packed)));
    ::ImmSetCompositionWindow(context, &form);
    LOGFONTW font = detail::QueryMessageLogFont(dpi_);
    font.lfHeight = -metrics_.bodyFontPx;
    font.lfWeight = FW_NORMAL;
    ::ImmSetCompositionFontW(context, &font);
    ::ImmReleaseContext(input_, context);
}

void ChatWindow::RegisterReplySink() {
    if (backend_ == nullptr || hwnd_ == nullptr) {
        return;
    }
    const HWND hwnd = hwnd_;
    const std::string pet = petId_;
    backend_->SetReplySink([hwnd, pet](std::string_view petId, std::string_view text) {
        if (petId != pet) {
            return;
        }
        auto* payload = new ReplyPayload{std::string(petId), std::string(text)};
        if (::PostMessageW(hwnd, ChatWindow::kReplyMessage, 0, reinterpret_cast<LPARAM>(payload)) == 0) {
            delete payload;
        }
    });
}

LRESULT CALLBACK ChatWindow::WindowProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
    ChatWindow* self = reinterpret_cast<ChatWindow*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        auto* create = reinterpret_cast<CREATESTRUCTW*>(lparam);
        self = static_cast<ChatWindow*>(create->lpCreateParams);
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

LRESULT CALLBACK ChatWindow::InputProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
    HWND parent = ::GetParent(hwnd);
    ChatWindow* self = parent != nullptr
                            ? reinterpret_cast<ChatWindow*>(::GetWindowLongPtrW(parent, GWLP_USERDATA))
                            : nullptr;
    if (self != nullptr) {
        if (message == WM_KEYDOWN) {
            if (wparam == VK_RETURN && (::GetKeyState(VK_CONTROL) & 0x8000) != 0) {
                self->Send();
                return 0;
            }
            if (wparam == VK_ESCAPE) {
                self->Hide();
                return 0;
            }
        } else if (message == WM_IME_STARTCOMPOSITION) {
            // 关键：把组合串定位到光标处，否则微软拼音候选窗会飘到屏幕左上角。
            self->PositionComposition();
        }
    }
    WNDPROC previous = (self != nullptr && self->inputProc_ != nullptr) ? self->inputProc_ : ::DefWindowProcW;
    return ::CallWindowProcW(previous, hwnd, message, wparam, lparam);
}

LRESULT ChatWindow::HandleMessage(UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
        case WM_CREATE:
            CreateControls();
            return 0;
        case WM_SIZE:
            Layout();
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
            COLORREF textColor = ColorOf(theme_.text);
            if (control != nullptr && ::GetDlgCtrlID(control) == kIdStatus) {
                if (statusKind_ == 1) {
                    textColor = ColorOf(theme_.ok);
                } else if (statusKind_ == 2) {
                    textColor = ColorOf(theme_.error);
                } else {
                    textColor = ColorOf(theme_.muted);
                }
            }
            ::SetTextColor(dc, textColor);
            ::SetBkColor(dc, ColorOf(theme_.window));
            return reinterpret_cast<LRESULT>(windowBrush_);
        }
        case WM_CTLCOLOREDIT: {
            HDC dc = reinterpret_cast<HDC>(wparam);
            ::SetTextColor(dc, ColorOf(theme_.editText));
            ::SetBkColor(dc, ColorOf(theme_.editBackground));
            return reinterpret_cast<LRESULT>(editBrush_);
        }
        case WM_CTLCOLORBTN:
            return reinterpret_cast<LRESULT>(windowBrush_);
        case WM_COMMAND:
            if (LOWORD(wparam) == kIdSend && HIWORD(wparam) == BN_CLICKED) {
                Send();
                return 0;
            }
            if (LOWORD(wparam) == IDCANCEL) {
                Hide();
                return 0;
            }
            return 0;
        case kReplyMessage: {
            std::unique_ptr<ReplyPayload> payload(reinterpret_cast<ReplyPayload*>(lparam));
            if (payload && payload->petId == petId_) {
                AppendAssistant(payload->text);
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
            return 0;
        }
        case WM_SETTINGCHANGE:
        case WM_THEMECHANGED:
            ApplyTheme();
            return 0;
        case WM_GETMINMAXINFO: {
            auto* info = reinterpret_cast<MINMAXINFO*>(lparam);
            if (info != nullptr) {
                info->ptMinTrackSize.x = ScaleForDpi(420, dpi_);
                info->ptMinTrackSize.y = ScaleForDpi(360, dpi_);
            }
            return 0;
        }
        case WM_CLOSE:
            Hide();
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
