// 聊天窗：不透明原生窗口 + RichEdit 历史区 + 多行输入框。
//
// 中文输入法：输入框在 WM_IME_STARTCOMPOSITION 时用 ImmSetCompositionWindow 把组合串
// 定位到光标处（否则微软拼音的候选窗会飘到屏幕左上角）。Ctrl+Enter 发送、Esc 关闭。
// 历史来自 ChatBackend::GetMemoryJson（宿主已按 chatMemoryRounds 截好），
// 回复来自 say 叶子（宿主经 SetReplySink 推过来）。
#pragma once

#include <windows.h>

#include <string>

#include "dsh/ui/backend.h"
#include "dsh/ui/model.h"
#include "dsh/ui/theme.h"

namespace dsh::ui {

class ChatWindow {
public:
    static constexpr UINT kReplyMessage = WM_APP + 0x120;

    ChatWindow(ChatBackend* backend, std::string petId, std::string petName);
    ~ChatWindow();

    ChatWindow(const ChatWindow&) = delete;
    ChatWindow& operator=(const ChatWindow&) = delete;

    bool Create(HINSTANCE instance);
    void Show();
    void Hide();
    void Close();
    void LoadHistory();
    void AppendAssistant(std::string_view text);
    HWND hwnd() const {
        return hwnd_;
    }
    const std::string& pet_id() const {
        return petId_;
    }

private:
    enum Command : int {
        kIdHistory = 300,
        kIdInput,
        kIdSend,
        kIdStatus,
    };

    static LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam);
    static LRESULT CALLBACK InputProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam);
    LRESULT HandleMessage(UINT message, WPARAM wparam, LPARAM lparam);

    void CreateControls();
    void ApplyTheme();
    void RecreateFonts();
    void Layout();
    void Send();
    void AppendLine(bool fromUser, const std::wstring& text, bool error);
    void SetStatus(const std::wstring& text, int kind);
    void SetBusy(bool busy);
    void PositionComposition();
    void RegisterReplySink();

    HWND hwnd_ = nullptr;
    HINSTANCE instance_ = nullptr;
    ChatBackend* backend_ = nullptr;
    std::string petId_ = "main";
    std::string petName_;
    std::wstring className_;

    HWND history_ = nullptr;
    HWND input_ = nullptr;
    HWND send_ = nullptr;
    HWND status_ = nullptr;

    WNDPROC inputProc_ = nullptr;
    bool historyLoaded_ = false;
    bool busy_ = false;
    bool applyingTheme_ = false;  // SetWindowTheme 会同步发 WM_THEMECHANGED，必须防重入
    int statusKind_ = 0;

    Theme theme_;
    UiMetrics metrics_;
    int dpi_ = 96;
    HFONT fontBody_ = nullptr;
    HFONT fontTitle_ = nullptr;
    HFONT fontSmall_ = nullptr;
    HBRUSH windowBrush_ = nullptr;
    HBRUSH editBrush_ = nullptr;
    bool richEditLoaded_ = false;
};

}  // namespace dsh::ui
