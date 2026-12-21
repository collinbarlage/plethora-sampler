#pragma once

#include "Algorithm.h"

namespace plethora
{

/** Every algorithm the engine knows about, in display order. */
const std::vector<std::shared_ptr<const Algorithm>>& allAlgorithms();

/** Looks up an algorithm by id; nullptr if unknown. */
std::shared_ptr<const Algorithm> findAlgorithm (const std::string& id);

} // namespace plethora
