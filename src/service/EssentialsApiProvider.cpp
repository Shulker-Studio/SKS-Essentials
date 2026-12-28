#include "service/EssentialsApiProvider.h"

#include "config/EssentialsConfig.h"
#include "storage/EssentialsRepository.h"

#include <cctype>
#include <cstddef>
#include <string>

namespace sks::essentials {

namespace {

bool isFormatCodeChar(unsigned char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'g') || (c >= 'A' && c <= 'G') || c == 'k' || c == 'K'
        || c == 'l' || c == 'L' || c == 'm' || c == 'M' || c == 'n' || c == 'N' || c == 'o' || c == 'O' || c == 'r'
        || c == 'R' || c == 's' || c == 'S' || c == 't' || c == 'T' || c == 'u' || c == 'U' || c == 'v' || c == 'V';
}

bool isObfuscatedCodeChar(unsigned char c) { return c == 'k' || c == 'K'; }

std::string trimAsciiWhitespace(std::string_view s) {
    size_t start = 0;
    while (start < s.size() && (s[start] == ' ' || s[start] == '\t')) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && (s[end - 1] == ' ' || s[end - 1] == '\t')) {
        --end;
    }
    return std::string{s.substr(start, end - start)};
}

} // namespace

EssentialsApiProvider::EssentialsApiProvider(EssentialsConfigManager const& config, EssentialsRepository& repository)
: mConfig(config),
  mRepository(repository) {}

std::optional<std::string> EssentialsApiProvider::sanitizeNick(std::string_view raw, NickConfig const& cfg) {
    std::string cleaned;
    cleaned.reserve(raw.size() + 4);

    // First pass: strip \r, \n, ASCII control chars, obfuscated §k/&k; normalize valid &<code> -> §<code>.
    for (size_t i = 0; i < raw.size(); ++i) {
        auto const c = static_cast<unsigned char>(raw[i]);
        if (c < 0x20 || c == 0x7F) {
            continue;
        }
        // UTF-8 section sign § = 0xC2 0xA7
        if (c == 0xC2 && i + 1 < raw.size() && static_cast<unsigned char>(raw[i + 1]) == 0xA7) {
            if (i + 2 < raw.size()) {
                auto const code = static_cast<unsigned char>(raw[i + 2]);
                if (isObfuscatedCodeChar(code)) {
                    i += 2;
                    continue;
                }
                if (isFormatCodeChar(code)) {
                    cleaned.push_back(static_cast<char>(0xC2));
                    cleaned.push_back(static_cast<char>(0xA7));
                    cleaned.push_back(static_cast<char>(std::tolower(code)));
                    i += 2;
                    continue;
                }
            }
            // Drop dangling/invalid §
            i += 1;
            continue;
        }
        if (c == '&' && i + 1 < raw.size()) {
            auto const code = static_cast<unsigned char>(raw[i + 1]);
            if (isObfuscatedCodeChar(code)) {
                i += 1;
                continue;
            }
            if (isFormatCodeChar(code)) {
                cleaned.push_back(static_cast<char>(0xC2));
                cleaned.push_back(static_cast<char>(0xA7));
                cleaned.push_back(static_cast<char>(std::tolower(code)));
                i += 1;
                continue;
            }
        }
        cleaned.push_back(static_cast<char>(c));
    }

    cleaned = trimAsciiWhitespace(cleaned);
    if (cleaned.empty()) {
        return std::nullopt;
    }

    // Count visible UTF-8 codepoints (excluding § + single code char).
    size_t visibleCodepoints = 0;
    for (size_t i = 0; i < cleaned.size(); ++i) {
        auto const c = static_cast<unsigned char>(cleaned[i]);
        if (c == 0xC2 && i + 2 < cleaned.size() && static_cast<unsigned char>(cleaned[i + 1]) == 0xA7) {
            i += 2;
            continue;
        }
        if ((c & 0xC0) != 0x80) {
            ++visibleCodepoints;
        }
    }

    size_t const maxLen   = static_cast<size_t>(cfg.maxLength > 0 ? cfg.maxLength : 16);
    size_t const maxBytes = static_cast<size_t>(cfg.maxBytes > 0 ? cfg.maxBytes : 64);

    if (visibleCodepoints == 0 || visibleCodepoints > maxLen) {
        return std::nullopt;
    }

    static constexpr std::string_view kReset = "\xC2\xA7r";
    if (!cleaned.ends_with(kReset)) {
        cleaned.append(kReset);
    }

    if (cleaned.size() > maxBytes) {
        return std::nullopt;
    }

    return cleaned;
}

std::optional<std::string> EssentialsApiProvider::getPlayerNick(std::string_view xuid) const {
    try {
        if (xuid.empty()) {
            return std::nullopt;
        }
        return mRepository.getNick(xuid);
    } catch (...) {
        return std::nullopt;
    }
}

bool EssentialsApiProvider::setPlayerNick(std::string_view xuid, std::string_view nick) {
    try {
        if (xuid.empty()) {
            return false;
        }
        if (nick.empty()) {
            static_cast<void>(mRepository.deleteNick(xuid));
            return true;
        }
        auto const sanitized = sanitizeNick(nick, mConfig.get().nick);
        if (!sanitized.has_value()) {
            return false;
        }
        mRepository.upsertNick(xuid, *sanitized);
        return true;
    } catch (...) {
        return false;
    }
}

} // namespace sks::essentials
