#include "secret_store.hpp"

#include <optional>
#include <vector>

#include "jsonc.hpp"

#ifdef _WIN32
#include <windows.h>

#include <wincrypt.h>
#endif

namespace dsh::host {
namespace {

constexpr char kBase64Alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string Base64Encode(const std::vector<unsigned char>& data) {
    std::string out;
    out.reserve((data.size() + 2) / 3 * 4);
    std::size_t i = 0;
    while (i + 2 < data.size()) {
        const unsigned int chunk = (data[i] << 16) | (data[i + 1] << 8) | data[i + 2];
        out.push_back(kBase64Alphabet[(chunk >> 18) & 0x3F]);
        out.push_back(kBase64Alphabet[(chunk >> 12) & 0x3F]);
        out.push_back(kBase64Alphabet[(chunk >> 6) & 0x3F]);
        out.push_back(kBase64Alphabet[chunk & 0x3F]);
        i += 3;
    }
    const std::size_t rest = data.size() - i;
    if (rest == 1) {
        const unsigned int chunk = data[i] << 16;
        out.push_back(kBase64Alphabet[(chunk >> 18) & 0x3F]);
        out.push_back(kBase64Alphabet[(chunk >> 12) & 0x3F]);
        out += "==";
    } else if (rest == 2) {
        const unsigned int chunk = (data[i] << 16) | (data[i + 1] << 8);
        out.push_back(kBase64Alphabet[(chunk >> 18) & 0x3F]);
        out.push_back(kBase64Alphabet[(chunk >> 12) & 0x3F]);
        out.push_back(kBase64Alphabet[(chunk >> 6) & 0x3F]);
        out += '=';
    }
    return out;
}

std::optional<std::vector<unsigned char>> Base64Decode(const std::string& text) {
    int table[256];
    for (int i = 0; i < 256; ++i)
        table[i] = -1;
    for (int i = 0; i < 64; ++i)
        table[static_cast<unsigned char>(kBase64Alphabet[i])] = i;
    std::vector<unsigned char> out;
    int buffer = 0;
    int bits = 0;
    for (char c : text) {
        if (c == '=' || c == '\r' || c == '\n')
            continue;
        const int value = table[static_cast<unsigned char>(c)];
        if (value < 0)
            return std::nullopt;
        buffer = (buffer << 6) | value;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<unsigned char>((buffer >> bits) & 0xFF));
        }
    }
    return out;
}

}  // namespace

SecretStore::SecretStore(std::filesystem::path dataDir, LogFn log)
    : dataDir_(std::move(dataDir)), file_(SecretsFile(dataDir_)), log_(std::move(log)) {}

bool SecretStore::EncryptionAvailable() {
#ifdef _WIN32
    return true;
#else
    return false;
#endif
}

std::string SecretStore::Seal(const std::string& plain) {
    if (plain.empty())
        return plain;
#ifdef _WIN32
    DATA_BLOB input;
    input.pbData = reinterpret_cast<BYTE*>(const_cast<char*>(plain.data()));
    input.cbData = static_cast<DWORD>(plain.size());
    DATA_BLOB output;
    output.pbData = nullptr;
    output.cbData = 0;
    if (!CryptProtectData(&input, L"dsh-petNG", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN,
                          &output)) {
        return plain;  // 加密失败不该让「保存设置」整个失败：退化成明文，下次启动再试
    }
    std::vector<unsigned char> cipher(output.pbData, output.pbData + output.cbData);
    LocalFree(output.pbData);
    return std::string(kEncPrefix) + Base64Encode(cipher);
#else
    return plain;
#endif
}

std::string SecretStore::Open(const std::string& stored) {
    const std::string prefix = kEncPrefix;
    if (stored.compare(0, prefix.size(), prefix) != 0)
        return stored;  // 升级前的明文
    const std::optional<std::vector<unsigned char>> decoded = Base64Decode(stored.substr(prefix.size()));
    if (!decoded.has_value())
        return std::string();
#ifdef _WIN32
    if (decoded->empty())
        return std::string();
    DATA_BLOB input;
    input.pbData = const_cast<BYTE*>(decoded->data());
    input.cbData = static_cast<DWORD>(decoded->size());
    DATA_BLOB output;
    output.pbData = nullptr;
    output.cbData = 0;
    if (!CryptUnprotectData(&input, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &output)) {
        return std::string();  // 解不开 = 视为未配置（不删原文件）
    }
    std::string plain(reinterpret_cast<char*>(output.pbData), output.cbData);
    LocalFree(output.pbData);
    return plain;
#else
    return std::string(decoded->begin(), decoded->end());
#endif
}

Json SecretStore::ReadSecrets() {
    std::string raw;
    if (!ReadTextFile(file_, &raw))
        return Json::object();
    const std::optional<Json> parsed = ParseJson(raw);
    if (!parsed.has_value() || !parsed->is_object()) {
        if (log_)
            log_(LogLevel::kWarn, "dsh-petNG: 密钥文件解析失败，已按未配置处理：" + PathToUtf8(file_));
        return Json::object();
    }
    Json out = Json::object();
    for (auto it = parsed->begin(); it != parsed->end(); ++it) {
        if (!it.value().is_string())
            continue;
        const std::string value = Open(it.value().get<std::string>());
        if (!value.empty())
            out[it.key()] = value;
    }
    return out;
}

bool SecretStore::WriteSecrets(const Json& secrets) {
    Json sealed = Json::object();
    if (secrets.is_object()) {
        for (auto it = secrets.begin(); it != secrets.end(); ++it) {
            if (!it.value().is_string())
                continue;
            sealed[it.key()] = Seal(it.value().get<std::string>());
        }
    }
    std::error_code ec;
    std::filesystem::create_directories(dataDir_, ec);
    return WriteTextFile(file_, DumpPretty(sealed));
}

std::string SecretStore::Get(const std::string& name) {
    const Json secrets = ReadSecrets();
    if (!secrets.contains(name))
        return std::string();
    const Json& value = secrets.at(name);
    return value.is_string() ? value.get<std::string>() : std::string();
}

}  // namespace dsh::host
