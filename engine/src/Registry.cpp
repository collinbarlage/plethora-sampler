#include <plethora/Registry.h>

#include "algorithms/wsola/Wsola.h"

namespace plethora
{

const std::vector<std::shared_ptr<const Algorithm>>& allAlgorithms()
{
    // Add new algorithms here. Order = order shown in the UI.
    static const std::vector<std::shared_ptr<const Algorithm>> algorithms
    {
        std::make_shared<Wsola>(),
    };

    return algorithms;
}

std::shared_ptr<const Algorithm> findAlgorithm (const std::string& id)
{
    for (const auto& algorithm : allAlgorithms())
        if (algorithm->id() == id)
            return algorithm;

    return nullptr;
}

} // namespace plethora
