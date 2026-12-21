// End-to-end check of the render pipeline without a DAW or UI:
// load -> render pitch -> verify -> render stretch -> verify -> same with the phase vocoder
// -> restore state -> purge.
//
//   plethora-selftest [work folder]
//
// Uses its own renders folder (default: %TEMP%/plethora-selftest), never Documents.
// Note: the purge step moves that test folder's renders to the Recycle Bin.

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_events/juce_events.h>

#include "../../plugin/src/RenderManager.h"

using namespace plethora;

namespace
{
    int failures = 0;

    void check (bool ok, const juce::String& what)
    {
        std::cout << (ok ? "  ok    " : "  FAIL  ") << what << std::endl;
        if (! ok) ++failures;
    }

    juce::File writeTestSample (const juce::File& folder, double sr, double seconds, double frequency)
    {
        const auto file = folder.getChildFile ("test_sine.wav");
        file.deleteFile();

        juce::AudioBuffer<float> buffer (1, (int) (sr * seconds));
        for (int i = 0; i < buffer.getNumSamples(); ++i)
            buffer.setSample (0, i, 0.5f * (float) std::sin (juce::MathConstants<double>::twoPi * frequency * i / sr));

        std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);
        juce::WavAudioFormat wav;
        auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions{}.withSampleRate (sr).withNumChannels (1).withBitsPerSample (24));
        writer->writeFromAudioSampleBuffer (buffer, 0, buffer.getNumSamples());
        return file;
    }

    // Dominant frequency estimate from zero crossings, over the middle half of the file.
    double estimateFrequency (juce::AudioFormatReader& reader)
    {
        const auto length = (int) reader.lengthInSamples;
        juce::AudioBuffer<float> buffer (1, length);
        reader.read (&buffer, 0, length, 0, true, false);

        int crossings = 0;
        const auto* s = buffer.getReadPointer (0);
        for (int i = length / 4 + 1; i < length * 3 / 4; ++i)
            if ((s[i - 1] < 0.0f) != (s[i] < 0.0f))
                ++crossings;

        return crossings / 2.0 / ((length / 2.0) / reader.sampleRate);
    }

    // RMS over the middle half of the file (the test sine has RMS 0.5 / sqrt 2).
    double middleRms (juce::AudioFormatReader& reader)
    {
        const auto length = (int) reader.lengthInSamples;
        juce::AudioBuffer<float> buffer (1, length);
        reader.read (&buffer, 0, length, 0, true, false);
        return buffer.getRMSLevel (0, length / 4, length / 2);
    }

    bool waitFor (RenderManager& manager, const juce::String& status, int timeoutMs)
    {
        const auto end = juce::Time::getMillisecondCounter() + (juce::uint32) timeoutMs;
        while (juce::Time::getMillisecondCounter() < end)
        {
            if (manager.getState()["status"].toString() == status)
                return true;
            juce::MessageManager::getInstance()->runDispatchLoopUntil (50);
        }
        return false;
    }
}

int main (int argc, char* argv[])
{
    juce::ScopedJuceInitialiser_GUI juce;

    const auto work = argc > 1 ? juce::File (argv[1])
                               : juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("plethora-selftest");
    work.deleteRecursively();
    work.createDirectory();
    RenderManager::setRendersRootForTesting (work.getChildFile ("Renders"));

    constexpr double sr = 44100.0, seconds = 1.0, freq = 220.0;
    const auto sample = writeTestSample (work, sr, seconds, freq);

    std::unique_ptr<RenderSet> installed;
    int installs = 0;
    auto manager = std::make_unique<RenderManager> ([&] (std::unique_ptr<RenderSet> set) { installed = std::move (set); ++installs; });

    std::cout << "Load" << std::endl;
    manager->loadSample (sample);
    check (manager->getState()["status"].toString() == "needsRender", "status is needsRender after load");

    // --- pitch -------------------------------------------------------------
    std::cout << "Pitch render" << std::endl;
    manager->setMode (Mode::pitchShift);
    const auto t0 = juce::Time::getMillisecondCounterHiRes();
    manager->startRender();
    check (waitFor (*manager, "ready", 120000), "pitch render finishes");
    std::cout << "        (" << juce::String ((juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0, 2) << " s)" << std::endl;
    check (installed != nullptr && installed->mode == Mode::pitchShift, "pitch render set installed for playback");

    if (installed != nullptr)
    {
        bool lengthsOk = true;
        for (auto& r : installed->readers)
            lengthsOk &= r != nullptr && r->lengthInSamples == (juce::int64) (sr * seconds);
        check (lengthsOk && (int) installed->readers.size() == defaultNoteCount, "all pitch notes have the source length");

        const auto f60 = estimateFrequency (*installed->readers[(size_t) (60 - installed->range.lowest)]);
        const auto f72 = estimateFrequency (*installed->readers[(size_t) (72 - installed->range.lowest)]);
        const auto f48 = estimateFrequency (*installed->readers[(size_t) (48 - installed->range.lowest)]);
        std::cout << "        C3 " << f60 << " Hz, C4 " << f72 << " Hz, C2 " << f48 << " Hz" << std::endl;
        check (std::abs (f60 - freq) < 3.0, "C3 keeps the original pitch");
        check (std::abs (f72 - 2 * freq) < 6.0, "C4 is an octave up");
        check (std::abs (f48 - freq / 2) < 3.0, "C2 is an octave down");
    }

    // --- stretch -----------------------------------------------------------
    std::cout << "Stretch render" << std::endl;
    manager->setMode (Mode::timeStretch);
    check (installed == nullptr, "switching to an unrendered mode unloads playback");
    check (manager->getState()["status"].toString() == "needsRender", "stretch needs a render");
    manager->setSetting ("max_stretch", 4.0f);
    manager->startRender();
    check (waitFor (*manager, "ready", 120000), "stretch render finishes");

    if (installed != nullptr)
    {
        const auto longest  = installed->readers.front()->lengthInSamples;
        const auto shortest = installed->readers.back()->lengthInSamples;
        std::cout << "        lowest " << longest / sr << " s, highest " << shortest / sr << " s" << std::endl;
        check (std::abs ((double) longest - 4.0 * sr * seconds) < 2.0, "lowest key is 4x long");
        check (std::abs ((double) shortest - 1.0 * sr * seconds) < 2.0, "highest key is 1x long");

        const auto fLow = estimateFrequency (*installed->readers.front());
        std::cout << "        lowest key pitch " << fLow << " Hz" << std::endl;
        check (std::abs (fLow - freq) < 3.0, "stretched note keeps the original pitch");
    }

    // --- phase vocoder -----------------------------------------------------
    std::cout << "Phase vocoder" << std::endl;
    const auto sineRms = 0.5 / std::sqrt (2.0);
    manager->setAlgorithm ("phase_vocoder");
    check (manager->getState()["algorithm"].toString() == "phase_vocoder", "algorithm selected");
    check (manager->getState()["status"].toString() == "needsRender", "a new algorithm needs a render");

    manager->setMode (Mode::pitchShift);
    const auto t1 = juce::Time::getMillisecondCounterHiRes();
    manager->startRender();
    check (waitFor (*manager, "ready", 120000), "pitch render finishes");
    std::cout << "        (" << juce::String ((juce::Time::getMillisecondCounterHiRes() - t1) / 1000.0, 2) << " s)" << std::endl;

    if (installed != nullptr)
    {
        bool lengthsOk = true;
        for (auto& r : installed->readers)
            lengthsOk &= r != nullptr && r->lengthInSamples == (juce::int64) (sr * seconds);
        check (lengthsOk, "all pitch notes have the source length");

        const auto f72 = estimateFrequency (*installed->readers[(size_t) (72 - installed->range.lowest)]);
        const auto f48 = estimateFrequency (*installed->readers[(size_t) (48 - installed->range.lowest)]);
        const auto level = middleRms (*installed->readers[(size_t) (67 - installed->range.lowest)]);
        std::cout << "        C4 " << f72 << " Hz, C2 " << f48 << " Hz, G3 RMS " << level << std::endl;
        check (std::abs (f72 - 2 * freq) < 6.0, "C4 is an octave up");
        check (std::abs (f48 - freq / 2) < 3.0, "C2 is an octave down");
        check (std::abs (level - sineRms) < 0.15 * sineRms, "pitched note keeps its level");
    }

    // Lock 0 = the classic, unlocked vocoder; check it too, then go back to the default.
    manager->setMode (Mode::timeStretch);
    for (const auto lock : { 0.0f, 100.0f })
    {
        manager->setSetting ("phase_lock", lock);
        manager->startRender();
        check (waitFor (*manager, "ready", 120000), "stretch render finishes, lock " + juce::String (lock) + " %");

        if (installed != nullptr)
        {
            const auto longest = installed->readers.front()->lengthInSamples;
            const auto fLow = estimateFrequency (*installed->readers.front());
            const auto level = middleRms (*installed->readers.front());
            std::cout << "        lowest " << longest / sr << " s, " << fLow << " Hz, RMS " << level << std::endl;
            check (std::abs ((double) longest - 4.0 * sr * seconds) < 2.0, "lowest key is 4x long");
            check (std::abs (fLow - freq) < 3.0, "stretched note keeps the original pitch");
            check (std::abs (level - sineRms) < 0.15 * sineRms, "stretched note keeps its level");
        }
    }

    // --- state restore (cache hit) -----------------------------------------
    std::cout << "Restore" << std::endl;
    juce::ValueTree saved ("PlethoraState");
    manager->saveState (saved);
    manager.reset();
    installed.reset();

    manager = std::make_unique<RenderManager> ([&] (std::unique_ptr<RenderSet> set) { installed = std::move (set); });
    manager->restoreState (saved);
    check (manager->getState()["status"].toString() == "ready", "restored session is ready without re-rendering");
    check (manager->getState()["mode"].toString() == "stretch", "mode restored");
    check (manager->getState()["algorithm"].toString() == "phase_vocoder", "algorithm restored");
    check (installed != nullptr, "restored render set installed");

    // --- purge ---------------------------------------------------------------
    std::cout << "Purge" << std::endl;
    const auto folder = manager->currentFolder();
    manager->purge();
    check (! folder.exists(), "render folder removed");
    check (installed == nullptr, "playback unloaded");
    check (manager->getState()["status"].toString() == "needsRender", "status back to needsRender");
    check (manager->getState()["error"].toString().isEmpty(), "no error reported");

    manager.reset();
    std::cout << (failures == 0 ? "\nALL PASSED" : "\nFAILURES: " + juce::String (failures)) << std::endl;
    return failures == 0 ? 0 : 1;
}
