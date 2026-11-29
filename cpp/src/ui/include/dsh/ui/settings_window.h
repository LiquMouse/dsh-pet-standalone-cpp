// 设置窗：不透明原生窗口 + 公共控件（Tab 分页 + 编辑框/下拉/复选/列表）。
//
// 只依赖 SettingsBackend（JSON 进出的抽象），不 include host 内部头文件；
// 自己算 DPI 缩放（GetDpiForWindow + 系统 lfMessageFont），跟随系统“文本大小”，
// 高对比度走 SystemParametersInfo + GetSysColor，深色模式走 DwmSetWindowAttribute。
#pragma once

#include <windows.h>

#include <cstddef>
#include <string>
#include <vector>

#include "dsh/ui/backend.h"
#include "dsh/ui/model.h"
#include "dsh/ui/theme.h"

namespace dsh::ui {

class SettingsWindow {
public:
    explicit SettingsWindow(SettingsBackend* backend);
    ~SettingsWindow();

    SettingsWindow(const SettingsWindow&) = delete;
    SettingsWindow& operator=(const SettingsWindow&) = delete;

    // 注册窗口类并创建窗口（创建后隐藏）。失败返回 false。
    bool Create(HINSTANCE instance);
    void Show(int tabIndex = 0);
    void Close();
    void SelectTab(int tab);
    int TabCount() const;
    HWND hwnd() const {
        return hwnd_;
    }

private:
    enum Page {
        kPagePets = 0,
        kPageAppearance,
        kPagePhysics,
        kPageBehavior,
        kPageAi,
        kPageStorage,
        kPageCount
    };

    enum Command : int {
        kIdTab = 100,
        kIdPetList,
        kIdAddPet,
        kIdRemovePet,
        kIdPetName,
        kIdPetSize,
        kIdPetSizeSpin,
        kIdPetDisplay,
        kIdPetCorner,
        kIdMarginX,
        kIdMarginXSpin,
        kIdMarginY,
        kIdMarginYSpin,
        kIdBalance,
        kIdWhisper,
        kIdWorkStatus,
        kIdFixed,
        kIdFontFamily,
        kIdFontSize,
        kIdFontSizeSpin,
        kIdFollowPet,
        kIdFontPreview,
        kIdGravity,
        kIdGravitySpin,
        kIdRestitution,
        kIdThrowPower,
        kIdFriction,
        kIdCeilingBounce,
        kIdPetCollision,
        kIdMemoryRounds,
        kIdMemoryRoundsSpin,
        kIdImageLimit,
        kIdImageLimitSpin,
        kIdSleepAfter,
        kIdSleepAfterSpin,
        kIdWhisperImage,
        kIdChatImage,
        kIdConfine,
        kIdAiProvider,
        kIdAiModel,
        kIdAiBaseUrl,
        kIdAiKey,
        kIdAiHint,
        kIdAiSave,
        kIdAiTest,
        kIdMetaUser,
        kIdMetaDefault,
        kIdMetaAnimations,
        kIdMetaMemes,
        kIdEntryName,
        kIdVersion,
        kIdOpenConfigDir,
        kIdOpenAnimDir,
        kIdReset,
        kIdAutostart,
        kIdSave,
        kIdStatus,
    };

    struct RowSpec {
        HWND label = nullptr;
        HWND control = nullptr;
        HWND second = nullptr;
        int controlWidth = 0;   // 0 = 填满剩余宽度（逻辑像素，按 dpi 缩放）
        int fixedHeight = 0;    // 0 = 用 metrics_.controlH
        bool checkRow = false;  // 勾选框：宽度按文字量收缩，避免整条白底
    };

    struct Handles {
        HWND tab = nullptr;
        HWND petList = nullptr;
        HWND addPet = nullptr;
        HWND removePet = nullptr;
        HWND petName = nullptr;
        HWND petSize = nullptr;
        HWND petSizeSpin = nullptr;
        HWND petDisplay = nullptr;
        HWND petCorner = nullptr;
        HWND marginX = nullptr;
        HWND marginXSpin = nullptr;
        HWND marginY = nullptr;
        HWND marginYSpin = nullptr;
        HWND balance = nullptr;
        HWND whisper = nullptr;
        HWND workStatus = nullptr;
        HWND fixed = nullptr;
        HWND fontFamily = nullptr;
        HWND fontSize = nullptr;
        HWND fontSizeSpin = nullptr;
        HWND followPet = nullptr;
        HWND fontPreview = nullptr;
        HWND gravity = nullptr;
        HWND gravitySpin = nullptr;
        HWND restitution = nullptr;
        HWND throwPower = nullptr;
        HWND friction = nullptr;
        HWND ceilingBounce = nullptr;
        HWND petCollision = nullptr;
        HWND memoryRounds = nullptr;
        HWND memoryRoundsSpin = nullptr;
        HWND imageLimit = nullptr;
        HWND imageLimitSpin = nullptr;
        HWND sleepAfter = nullptr;
        HWND sleepAfterSpin = nullptr;
        HWND whisperImage = nullptr;
        HWND chatImage = nullptr;
        HWND confine = nullptr;
        HWND aiProvider = nullptr;
        HWND aiModel = nullptr;
        HWND aiBaseUrl = nullptr;
        HWND aiKey = nullptr;
        HWND aiHint = nullptr;
        HWND metaUser = nullptr;
        HWND metaDefault = nullptr;
        HWND metaAnimations = nullptr;
        HWND metaMemes = nullptr;
        HWND entryName = nullptr;
        HWND version = nullptr;
        HWND autostart = nullptr;
        HWND status = nullptr;
        HWND save = nullptr;
        HWND close = nullptr;
    };

    static LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam);
    LRESULT HandleMessage(UINT message, WPARAM wparam, LPARAM lparam);

    void CreateControls();
    HWND AddField(int page, const wchar_t* label, const wchar_t* cls, DWORD style, int id,
                  int controlWidth = 0);
    HWND AddStatic(int page, const wchar_t* text, int id = 0);
    HWND AddCheck(int page, const wchar_t* text, int id);
    HWND AddButton(int page, const wchar_t* text, int id);
    HWND AddButtonPair(int page, const wchar_t* leftText, int leftId, const wchar_t* rightText, int rightId);
    HWND AddEdit(int page, const wchar_t* label, int id, bool spinner, int spinId);

    void ApplyTheme();
    void RecreateFonts();
    void LayoutPages();
    void ShowPage(int page);

    void ReloadAll();
    void ReloadPets(std::size_t selectIndex);
    void LoadPetFields();
    bool CommitPetFields(std::string* error);
    bool CommitGlobalFields(std::string* error);
    void LoadAiSettings();
    void LoadMeta();
    void PopulateModelCombo();
    void SetAiHint();

    void SetStatus(const std::wstring& text, int kind);
    void SetBusy(bool busy);
    void OnCommand(int id, int notification);
    void Save(bool force);
    void ResetToDefaults();
    void SaveAiAndMaybeTest(bool testOnly);
    void TestProvider();
    void ToggleAutostart();
    void OpenDirectoryOf(const std::string& path);
    void UpdateFontPreview();
    void UpdateSpinBuddy();

    HWND hwnd_ = nullptr;
    HINSTANCE instance_ = nullptr;
    SettingsBackend* backend_ = nullptr;
    std::wstring className_;

    Handles controls_;
    std::vector<RowSpec> rows_[kPageCount];

    int activeTab_ = 0;
    bool loading_ = false;
    bool busy_ = false;
    bool applyingTheme_ = false;  // SetWindowTheme 会同步发 WM_THEMECHANGED，必须防重入
    std::size_t selectedPet_ = 0;
    SettingsDocument document_;

    Theme theme_;
    UiMetrics metrics_;
    int dpi_ = 96;
    HFONT fontBody_ = nullptr;
    HFONT fontTitle_ = nullptr;
    HFONT fontSmall_ = nullptr;
    HFONT fontPreview_ = nullptr;
    HBRUSH windowBrush_ = nullptr;
    HBRUSH editBrush_ = nullptr;

    int statusKind_ = 0;  // 0 = 普通，1 = 成功，2 = 失败
    std::string aiProvider_;
    std::string aiModel_;
    std::string aiBaseUrl_;
    bool aiHasKey_ = false;
    // 下拉框的数据源（combo item data = 这里的下标）。
    std::vector<std::pair<std::string, std::string>> providers_;
    std::vector<std::vector<std::pair<std::string, std::string>>> modelsByProvider_;
    std::string metaUser_;
    std::string metaDefault_;
    std::string metaAnimations_;
    std::string metaMemes_;
};

}  // namespace dsh::ui
