// 聊天记忆解析与历史截断（尾部窗口 + 码点安全截断）。
#include <dsh/ui/model.h>

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

using dsh::ui::ChatMemory;
using dsh::ui::ChatMessage;
using dsh::ui::ChatRowPrefix;
using dsh::ui::ParseChatMemoryJson;
using dsh::ui::TruncateChatHistory;
using dsh::ui::TruncateUtf8ByCodepoints;

namespace {

const char* const kMemory = R"JSON({
  "ok": true,
  "rounds": 4,
  "messages": [
    { "role": "user", "content": "  hello  " },
    { "role": "assistant", "content": "hi" },
    { "role": "system", "content": "ignored" },
    { "role": "user", "content": "   " },
    { "role": "user", "content": "last" },
    { "role": "assistant", "content": 42 }
  ]
})JSON";

const char kEmoji[] = "\xF0\x9F\x98\x80";  // U+1F600

}  // namespace

TEST_CASE("chat memory drops invalid rows", "[chat]") {
    ChatMemory memory;
    std::string error;
    REQUIRE(ParseChatMemoryJson(kMemory, memory, &error));
    REQUIRE(memory.rounds == 4);
    REQUIRE(memory.messages.size() == 3);
    REQUIRE(memory.messages[0].fromUser);
    REQUIRE(memory.messages[0].text == "hello");
    REQUIRE_FALSE(memory.messages[1].fromUser);
    REQUIRE(memory.messages[1].text == "hi");
    REQUIRE(memory.messages[2].text == "last");
}

TEST_CASE("chat memory rejects non object payloads", "[chat]") {
    ChatMemory memory;
    std::string error;
    REQUIRE_FALSE(ParseChatMemoryJson("[]", memory, &error));
    REQUIRE_FALSE(error.empty());
    REQUIRE_FALSE(ParseChatMemoryJson("not json", memory, &error));
}

TEST_CASE("history keeps only the tail rows", "[chat]") {
    std::vector<ChatMessage> messages;
    for (int i = 0; i < 6; ++i) {
        messages.push_back(ChatMessage{i % 2 == 0, "row-" + std::to_string(i)});
    }
    const auto rows = TruncateChatHistory(messages, 3, 100);
    REQUIRE(rows.size() == 3);
    REQUIRE(rows[0].text == "row-3");
    REQUIRE(rows[2].text == "row-5");

    REQUIRE(TruncateChatHistory(messages, 0, 100).empty());
    REQUIRE(TruncateChatHistory(messages, -1, 100).empty());

    std::vector<ChatMessage> withBlank{ChatMessage{true, "   "}, ChatMessage{false, "ok"}};
    const auto trimmed = TruncateChatHistory(withBlank, 5, 100);
    REQUIRE(trimmed.size() == 1);
    REQUIRE(trimmed[0].text == "ok");
}

TEST_CASE("history truncates by codepoints not bytes", "[chat]") {
    const std::string five = std::string(kEmoji) + kEmoji + kEmoji + kEmoji + kEmoji;
    const std::string cut = TruncateUtf8ByCodepoints(five, 3);
    REQUIRE(cut.size() == 3 * 4 + 3);  // 3 个 emoji + U+2026
    REQUIRE(cut.substr(0, 4) == std::string(kEmoji));
    REQUIRE(cut.substr(cut.size() - 3) == "\xE2\x80\xA6");

    REQUIRE(TruncateUtf8ByCodepoints(kEmoji, 1) == std::string(kEmoji));
    REQUIRE(TruncateUtf8ByCodepoints("hello", 5) == "hello");
    REQUIRE(TruncateUtf8ByCodepoints("hello", 0).empty());

    std::vector<ChatMessage> one{ChatMessage{true, five}};
    const auto rows = TruncateChatHistory(one, 2, 4);
    REQUIRE(rows.size() == 1);
    REQUIRE(rows[0].text.size() == 4 * 4 + 3);
}

TEST_CASE("chat row prefixes are stable", "[chat]") {
    REQUIRE(ChatRowPrefix(true) == L"\u4F60\uFF1A");
    REQUIRE(ChatRowPrefix(false) == L"TA\uFF1A");
}

TEST_CASE("chat history row limits keep rich edit bounded", "[chat]") {
    REQUIRE(dsh::ui::kChatHistoryRows > 0);
    REQUIRE(dsh::ui::kChatHistoryCodepoints > 0);
}
