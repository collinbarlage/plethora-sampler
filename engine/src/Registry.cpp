#include <plethora/Registry.h>

#include "algorithms/cyclic/Cyclic.h"
#include "algorithms/paulstretch/Paulstretch.h"
#include "algorithms/phasevocoder/PhaseVocoder.h"
#include "algorithms/pghi/Pghi.h"
#include "algorithms/rubberband/RubberBandR3.h"
#include "algorithms/sinusoidal/SinusoidalModel.h"
#include "algorithms/soundtouch/SoundTouchAlgorithm.h"
#include "algorithms/wsola/Wsola.h"

namespace plethora
{

const std::vector<std::shared_ptr<const Algorithm>>& allAlgorithms()
{
    // Add new algorithms here. The UI groups them by category(), keeping this order within each group.
    static const std::vector<std::shared_ptr<const Algorithm>> algorithms
    {
        std::make_shared<Wsola>(),
        std::make_shared<SoundTouchAlgorithm>(),
        std::make_shared<Cyclic>(),
        std::make_shared<PhaseVocoder>(),
        std::make_shared<Pghi>(),
        std::make_shared<Paulstretch>(),
        std::make_shared<RubberBandR3>(),
        std::make_shared<SinusoidalModel>(),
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
