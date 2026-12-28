#pragma once

#include "sks/essentials/IEssentialsService.h"

#include <optional>
#include <string>
#include <string_view>

namespace sks::essentials {

class EssentialsConfigManager;
class EssentialsRepository;
struct NickConfig;

class EssentialsApiProvider final : public IEssentialsService {
public:
    EssentialsApiProvider(EssentialsConfigManager const& config, EssentialsRepository& repository);
    ~EssentialsApiProvider() override = default;

    [[nodiscard]] static std::optional<std::string> sanitizeNick(std::string_view raw, NickConfig const& cfg);

    [[nodiscard]] std::optional<std::string> getPlayerNick(std::string_view xuid) const override;
    bool                                     setPlayerNick(std::string_view xuid, std::string_view nick) override;

private:
    EssentialsConfigManager const& mConfig;
    EssentialsRepository&          mRepository;
};

} // namespace sks::essentials
