#pragma once

#include "ll/api/service/Service.h"

#include <optional>
#include <string>
#include <string_view>

namespace sks::essentials {

class IEssentialsService : public ll::service::ServiceImpl<IEssentialsService, 1> {
public:
    ~IEssentialsService() override = default;

    [[nodiscard]] virtual std::optional<std::string> getPlayerNick(std::string_view xuid) const        = 0;
    virtual bool                                     setPlayerNick(std::string_view xuid, std::string_view nick) = 0;
};

} // namespace sks::essentials
