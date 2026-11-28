// ui 模块的纯逻辑层：设置文档 <-> JSON、字段校验、聊天历史截断、托盘菜单生成。
//
// 这里**不碰任何 Win32 类型**（除了标签用的 std::wstring），所以可以脱离桌面会话在单测里跑。
// 窗口层（settings_window / chat_window / tray_icon）只做“把这里的值搬到控件上，
// 再把控件上的值搬回来”。
#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace dsh::ui {

// ---------------------------------------------------------------------------
// 枚举：显示位置 / 停靠角 / 字体族
// ---------------------------------------------------------------------------

// 与 openapi `PetEntry.display` 同一枚举。本应用只有桌面窗口：both 等价 desktop、web 等价 none。
enum class DisplayMode { kWeb, kDesktop, kBoth, kNone };

const char* DisplayModeId(DisplayMode mode);
bool ParseDisplayMode(std::string_view id, DisplayMode& out);
std::wstring DisplayModeLabel(DisplayMode mode);

// 与 openapi `Position.corner` 同一枚举。
enum class Corner { kTopLeft, kTopRight, kBottomLeft, kBottomRight };

const char* CornerId(Corner corner);
bool ParseCorner(std::string_view id, Corner& out);
std::wstring CornerLabel(Corner corner);

// 字体预设清单（与 legacy src/shared/fonts.ts 的 FONT_PRESETS 同一份 id 与顺序，
// 外加旧实现白名单里的 unifont）。顺序 = 设置页下拉框顺序。
struct FontFamilyOption {
    const char* id;
    const wchar_t* label;
};
const FontFamilyOption* FontFamilies(std::size_t* count);
bool IsValidFontFamily(std::string_view id);

inline constexpr int kFontSizeMin = 4;
inline constexpr int kFontSizeMax = 200;
inline constexpr int kPetSizeMin = 120;
inline constexpr int kPetSizeMax = 800;
inline constexpr int kPetIdMaxLength = 64;
inline constexpr int kSleepAfterSecMax = 86400;

// ---------------------------------------------------------------------------
// 设置文档（字段白名单：assets/config.jsonc + openapi SaveConfigRequest + 旧实现白名单）
// ---------------------------------------------------------------------------

struct PhysicsSettings {
    double gravity = 1400.0;
    double restitution = 0.78;
    double groundFriction = 2.5;
    bool ceilingBounce = true;
    double throwPower = 1.0;
    bool petCollision = false;
};

struct FontSettings {
    std::string family = "candy";
    int size = 21;
    bool followPet = true;
};

struct ModelSelection {
    std::string provider;
    std::string model;
};

// 与 openapi `PetEntry` 同形（只保留设置页会写的字段）。
struct PetEntry {
    std::string id = "main";
    std::string name;
    int size = 462;
    bool balanceEnabled = true;
    bool whisperEnabled = true;
    bool workStatusEnabled = true;
    bool fixedEnabled = false;
    DisplayMode display = DisplayMode::kBoth;
    Corner corner = Corner::kTopRight;
    double marginX = 24.0;
    double marginY = 100.0;
};

struct SettingsDocument {
    std::vector<PetEntry> pets;
    PhysicsSettings physics;
    FontSettings font;
    bool whisperImageEnabled = true;
    bool chatImageEnabled = true;
    bool confineToScreen = false;
    int sleepAfterSec = 30;
    int chatMemoryRounds = 5;
    int chatImageLimit = 10;
    ModelSelection whisperModel;
    ModelSelection chatModel;
    // 只读展示/系统状态（保存时不回传）。
    bool autostart = false;
    std::string version;
    // 成品聚合里实际读到的条目名（"main" 或种类条目名），仅用于界面提示。
    std::string entryName = "main";
};

// 解析设置视图 JSON（两种形态都接受，见 dsh/ui/backend.h 文件头）。
// 解析失败（不是 JSON 对象）返回 false 并填 *error；缺字段一律取上面的默认值
// （宿主契约是“填满的成品”，这里兜底只为 NullBackend / 演示 / 手改体）。
bool ParseSettingsJson(std::string_view json, SettingsDocument& out, std::string* error);

// 纯函数：从 JSON 里选出“设置页要编辑的那个条目”。
//   - 扁平设置视图（顶层有 pets）       -> ""（表示直接用顶层）
//   - 成品聚合（顶层条目名 -> 条目）    -> 有 "main" 取 main；否则取第一个带 pets 的条目名
//   - 其它                              -> ""（ParseSettingsJson 会报错）
std::string SettingsEntryNameFromJson(std::string_view json);

// 保存请求体：SaveConfigRequest 形状（PUT /config 的 body，按旧实现字段集）。
std::string SerializeSaveRequestJson(const SettingsDocument& document);

// ---------------------------------------------------------------------------
// 字段校验
// ---------------------------------------------------------------------------

struct ValidationIssue {
    int petIndex = -1;   // -1 = 全局字段
    std::string field;   // 字段路径（"pets[0].id"、"physics.restitution"…）
    std::string message; // 给用户看的中文提示
};

// 逐字段校验；返回空 = 可以保存。
std::vector<ValidationIssue> ValidateSettings(const SettingsDocument& document);

// 单只宠物 id 是否合法（文件名非法字符 + 控制字符 + Windows 保留名）。
bool IsValidPetId(std::string_view id, std::string* reason);

// 生成一个未占用的宠物 id（pet-2、pet-3…，与 legacy nextId 一致）。
std::string NextPetId(const std::vector<PetEntry>& pets);

// 新增宠物的模板：沿用模板宠物的字段，id/name 换成新 id（与 legacy 一致）。
PetEntry MakePetFromTemplate(const PetEntry& templatePet, std::string_view id);

// ---------------------------------------------------------------------------
// 聊天
// ---------------------------------------------------------------------------

struct ChatMessage {
    bool fromUser = true;
    std::string text;
};

struct ChatMemory {
    int rounds = 5;
    std::vector<ChatMessage> messages;
};

// 解析 GET /chat?pet= 的响应体：{ ok, messages:[{role,content}], rounds }。
// 只认 role=user/assistant 且正文非空的条目（手改坏的数据直接丢弃，不猜）。
bool ParseChatMemoryJson(std::string_view json, ChatMemory& out, std::string* error);

// 历史截断：取**尾部** maxRows 行，每行按码点截断到 maxCodepoints（截断处加 …）。
std::vector<ChatMessage> TruncateChatHistory(const std::vector<ChatMessage>& messages,
                                             int maxRows,
                                             int maxCodepoints);

inline constexpr int kChatHistoryRows = 12;
inline constexpr int kChatHistoryCodepoints = 400;

// 「你：」/「TA：」前缀（聊天窗 RichEdit 与单测共用同一份口径）。
std::wstring ChatRowPrefix(bool fromUser);

// ---------------------------------------------------------------------------
// 托盘菜单
// ---------------------------------------------------------------------------

enum class TrayCommand {
    kNone = 0,
    kSettings = 1,
    kChat = 2,
    kReload = 3,
    kQuit = 4,
    // 动作子菜单项：command = kAnimationBase + 索引（见 TrayMenuItem::animationName）
    kAnimationBase = 1000,
};

struct TrayMenuItem {
    std::wstring label;
    TrayCommand command = TrayCommand::kNone;
    std::string animationName;          // 仅动作子菜单项
    std::vector<TrayMenuItem> children; // 仅「动作」分支
};

struct TrayState {
    std::string activePet = "main";
    std::vector<std::pair<std::string, std::string>> pets; // (id, name)
    std::vector<std::string> animations;                   // 去重后的动画名（首次出现顺序）
};

// 解析托盘数据（见 backend.h 文件头）；animations 段缺字段不算错误。
bool ParseTrayStateJson(std::string_view json, TrayState& out, std::string* error);

// 从 animations 段收集动画名：idle/turn/drag/clicks、moves.actions[].name、
// categories[].actions[]、events.*（字符串或候选数组展平），**按首次出现顺序去重**。
// 这是「动作子菜单」的唯一来源：同一个名字在多个池里出现只列一次。
std::vector<std::string> CollectAnimationNamesFromJson(std::string_view animationsJson);

// 托盘菜单项：设置 / 对话 / 动作 ▸ [动画…] / 重载配置 / 退出。
std::vector<TrayMenuItem> BuildTrayMenu(const TrayState& state);

// ---------------------------------------------------------------------------
// 小工具
// ---------------------------------------------------------------------------

// UTF-8 码点截断（不把 emoji 截成半个）；超出时追加 "…"。
std::string TruncateUtf8ByCodepoints(std::string_view text, int maxCodepoints);

// UTF-8 <-> 宽字符（失败回落空串，不抛异常）。
std::wstring WidenOrEmpty(std::string_view utf8);
std::string NarrowOrEmpty(std::wstring_view wide);

// 数字 <-> 文本（编辑框口径：允许前后空白，整串必须是数字）。
std::wstring FormatNumber(double value);
bool ParseNumber(std::wstring_view text, double& out);
bool ParseInteger(std::wstring_view text, int& out);

}  // namespace dsh::ui
