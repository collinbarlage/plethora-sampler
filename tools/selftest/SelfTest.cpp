// End-to-end check of the render pipeline without a DAW or UI:
// load -> render pitch -> verify -> render stretch -> verify -> same with Cyclic, PGHI, Paulstretch and the
// phase vocoder -> restore state -> purge.
//
//   plethora-selftest [work folder]
//
// Uses its own renders folder (default: %TEMP%/plethora-selftest), never Documents.
// Note: the purge step moves that test folder's renders to the Recycle Bin.

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_events/juce_events.h>

#include "../../plugin/src/RenderManager.h"
#include "../../engine/src/algorithms/pghi/Pghi.h"
#include "../../engine/src/algorithms/phasevocoder/PhaseVocoder.h"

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

    // Largest sample difference between two files of the same length (infinity if lengths differ).
    double maxDifference (juce::AudioFormatReader& a, juce::AudioFormatReader& b)
    {
        if (a.lengthInSamples != b.lengthInSamples)
            return std::numeric_limits<double>::infinity();

        const auto length = (int) a.lengthInSamples;
        juce::AudioBuffer<float> x (1, length), y (1, length);
        a.read (&x, 0, length, 0, true, false);
        b.read (&y, 0, length, 0, true, false);

        double worst = 0.0;
        for (int i = 0; i < length; ++i)
            worst = std::max (worst, (double) std::abs (x.getSample (0, i) - y.getSample (0, i)));
        return worst;
    }

    // Peak over RMS of a whole signal: a click track that gets smeared out scores lower.
    double crestFactor (const std::vector<float>& signal)
    {
        double peak = 0.0, energy = 0.0;
        for (const auto v : signal)
        {
            peak = std::max (peak, (double) std::abs (v));
            energy += (double) v * v;
        }
        return energy > 0.0 ? peak / std::sqrt (energy / (double) signal.size()) : 0.0;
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

    const auto sineRms = 0.5 / std::sqrt (2.0);

    // --- cyclic ------------------------------------------------------------
    // Splices at arbitrary phases, so pitch and level are only roughly kept (that is the sound).
    std::cout << "Cyclic" << std::endl;
    manager->setAlgorithm ("cyclic");
    check (manager->getState()["algorithm"].toString() == "cyclic", "algorithm selected");
    manager->startRender();   // still in stretch mode, longest 4x
    check (waitFor (*manager, "ready", 120000), "stretch render finishes");

    if (installed != nullptr)
    {
        const auto longest = installed->readers.front()->lengthInSamples;
        const auto fLow = estimateFrequency (*installed->readers.front());
        const auto level = middleRms (*installed->readers.front());
        std::cout << "        lowest " << longest / sr << " s, " << fLow << " Hz, RMS " << level << std::endl;
        check (std::abs ((double) longest - 4.0 * sr * seconds) < 2.0, "lowest key is 4x long");
        check (std::abs (fLow - freq) < 0.05 * freq, "stretched note keeps roughly the original pitch");
        check (std::abs (level - sineRms) < 0.25 * sineRms, "stretched note keeps roughly its level");

        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> source (formats.createReaderFor (sample));
        const auto difference = maxDifference (*source, *installed->readers.back());
        std::cout << "        1x key max difference from source " << difference << std::endl;
        check (difference < 1.0e-5, "1x key reproduces the source exactly");
    }

    manager->setMode (Mode::pitchShift);
    manager->startRender();
    check (waitFor (*manager, "ready", 120000), "pitch render finishes");

    if (installed != nullptr)
    {
        const auto f72 = estimateFrequency (*installed->readers[(size_t) (72 - installed->range.lowest)]);
        const auto f48 = estimateFrequency (*installed->readers[(size_t) (48 - installed->range.lowest)]);
        std::cout << "        C4 " << f72 << " Hz, C2 " << f48 << " Hz" << std::endl;
        check (std::abs (f72 - 2 * freq) < 0.05 * 2 * freq, "C4 is roughly an octave up");
        check (std::abs (f48 - freq / 2) < 0.05 * freq / 2, "C2 is roughly an octave down");
    }

    // --- PGHI ----------------------------------------------------------------
    std::cout << "PGHI" << std::endl;
    manager->setAlgorithm ("pghi");
    check (manager->getState()["algorithm"].toString() == "pghi", "algorithm selected");

    manager->setMode (Mode::pitchShift);
    const auto tPghi = juce::Time::getMillisecondCounterHiRes();
    manager->startRender();
    check (waitFor (*manager, "ready", 120000), "pitch render finishes");
    std::cout << "        (" << juce::String ((juce::Time::getMillisecondCounterHiRes() - tPghi) / 1000.0, 2) << " s)" << std::endl;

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

    manager->setMode (Mode::timeStretch);   // longest 4x
    manager->startRender();
    check (waitFor (*manager, "ready", 120000), "stretch render finishes");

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

    {
        // Transients: four single-sample clicks, stretched 4x. PGHI rebuilds each click's phase
        // pattern across frequency, so it should keep them sharper than the phase vocoder does.
        AudioData clicks;
        clicks.sampleRate = sr;
        clicks.channels.assign (1, std::vector<float> ((size_t) sr, 0.0f));
        for (const auto at : { 0.125, 0.375, 0.625, 0.875 })
            clicks.channels[0][(size_t) (at * sr)] = 0.9f;

        const auto pghi = Pghi::stretch (clicks, 4.0, 80.0, -100.0, {});
        const auto vocoder = PhaseVocoder::stretch (clicks, 4.0, 80.0, 1.0, {});
        const auto pghiCrest = crestFactor (pghi.channels[0]);
        const auto vocoderCrest = crestFactor (vocoder.channels[0]);
        std::cout << "        click crest factor: PGHI " << pghiCrest << ", phase vocoder " << vocoderCrest << std::endl;
        check (pghiCrest > 1.5 * vocoderCrest, "clicks stay sharper than with the phase vocoder");
    }

    // --- Paulstretch ------------------------------------------------------
    // Random phases turn the sine into narrowband noise around its pitch, so the
    // frequency and level checks are looser than for the other algorithms.
    std::cout << "Paulstretch" << std::endl;
    {
        const auto longestLimit = [&manager] { return (double) manager->getState()["modeParams"][0]["max"]; };
        const auto longestValue = [&manager] { return (double) manager->getState()["modeSettings"]["max_stretch"]; };

        manager->setMode (Mode::timeStretch);
        manager->setAlgorithm ("paulstretch");
        check (std::abs (longestLimit() - 128.0) < 1.0e-6, "Longest goes up to x128");

        manager->setMode (Mode::pitchShift);
        const auto tPaul = juce::Time::getMillisecondCounterHiRes();
        manager->startRender();
        check (waitFor (*manager, "ready", 300000), "pitch render finishes");
        std::cout << "        (" << juce::String ((juce::Time::getMillisecondCounterHiRes() - tPaul) / 1000.0, 2) << " s)" << std::endl;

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
            check (std::abs (f72 - 2 * freq) < 0.04 * 2 * freq, "C4 is an octave up");
            check (std::abs (f48 - freq / 2) < 0.04 * freq / 2, "C2 is an octave down");
            check (std::abs (level - sineRms) < 0.3 * sineRms, "pitched note keeps roughly its level");
        }

        manager->setMode (Mode::timeStretch);
        manager->setSetting ("max_stretch", 64.0f);
        check (std::abs (longestValue() - 64.0) < 1.0e-6, "Longest accepts x64");

        const auto tStretch = juce::Time::getMillisecondCounterHiRes();
        manager->startRender();
        check (waitFor (*manager, "ready", 600000), "x64 stretch render finishes");
        std::cout << "        (" << juce::String ((juce::Time::getMillisecondCounterHiRes() - tStretch) / 1000.0, 2) << " s)" << std::endl;

        if (installed != nullptr)
        {
            const auto longest = installed->readers.front()->lengthInSamples;
            const auto fLow = estimateFrequency (*installed->readers.front());
            const auto level = middleRms (*installed->readers.front());
            std::cout << "        lowest " << longest / sr << " s, " << fLow << " Hz, RMS " << level << std::endl;
            check (std::abs ((double) longest - 64.0 * sr * seconds) < 2.0, "lowest key is 64x long");
            check (std::abs (fLow - freq) < 0.04 * freq, "stretched note keeps the original pitch");
            check (std::abs (level - sineRms) < 0.3 * sineRms, "stretched note keeps roughly its level");
        }

        // Other algorithms keep the x32 limit; the stored x64 is clamped, not lost.
        manager->setAlgorithm ("wsola");
        check (std::abs (longestLimit() - 32.0) < 1.0e-6 && std::abs (longestValue() - 32.0) < 1.0e-6,
               "other algorithms clamp Longest to x32");
        manager->setAlgorithm ("paulstretch");
        check (std::abs (longestValue() - 64.0) < 1.0e-6, "switching back restores x64");

        manager->setSetting ("max_stretch", 4.0f);   // what the sections below expect
    }

    // --- SoundTouch ----------------------------------------------------------
    std::cout << "SoundTouch" << std::endl;
    {
        manager->setAlgorithm ("soundtouch");
        check (manager->getState()["algorithm"].toString() == "soundtouch", "algorithm selected");

        juce::String category;
        const auto state = manager->getState();   // keep it alive: the loop walks its array
        for (const auto& a : *state["algorithms"].getArray())
            if (a["id"].toString() == "soundtouch")
                category = a["category"].toString();
        check (category == "Time-domain", "listed under Time-domain");

        // RMS of the first 20 ms: SoundTouch has internal latency, so check nothing is lost at the start.
        const auto startRms = [] (juce::AudioFormatReader& reader)
        {
            const auto length = (int) (0.02 * reader.sampleRate);
            juce::AudioBuffer<float> buffer (1, length);
            reader.read (&buffer, 0, length, 0, true, false);
            return (double) buffer.getRMSLevel (0, 0, length);
        };

        const auto stSineRms = 0.5 / std::sqrt (2.0);

        manager->setMode (Mode::pitchShift);
        const auto t = juce::Time::getMillisecondCounterHiRes();
        manager->startRender();
        check (waitFor (*manager, "ready", 120000), "pitch render finishes");
        std::cout << "        (" << juce::String ((juce::Time::getMillisecondCounterHiRes() - t) / 1000.0, 2) << " s)" << std::endl;

        if (installed != nullptr)
        {
            bool lengthsOk = true;
            for (auto& r : installed->readers)
                lengthsOk &= r != nullptr && r->lengthInSamples == (juce::int64) (sr * seconds);
            check (lengthsOk, "all pitch notes have the source length");

            auto& c4 = *installed->readers[(size_t) (72 - installed->range.lowest)];
            auto& c2 = *installed->readers[(size_t) (48 - installed->range.lowest)];
            const auto f72 = estimateFrequency (c4);
            const auto f48 = estimateFrequency (c2);
            const auto level = middleRms (c4);
            const auto start = startRms (c4);
            std::cout << "        C4 " << f72 << " Hz, C2 " << f48 << " Hz, C4 RMS " << level << ", first 20 ms " << start << std::endl;
            check (std::abs (f72 - 2 * freq) < 6.0, "C4 is an octave up");
            check (std::abs (f48 - freq / 2) < 3.0, "C2 is an octave down");
            check (std::abs (level - stSineRms) < 0.15 * stSineRms, "pitched note keeps its level");
            check (start > 0.5 * stSineRms, "pitched note starts without a gap");
        }

        manager->setMode (Mode::timeStretch);
        manager->setSetting ("max_stretch", 4.0f);
        manager->startRender();
        check (waitFor (*manager, "ready", 120000), "stretch render finishes");

        if (installed != nullptr)
        {
            auto& lowest = *installed->readers.front();
            const auto fLow = estimateFrequency (lowest);
            const auto level = middleRms (lowest);
            const auto start = startRms (lowest);
            std::cout << "        lowest " << lowest.lengthInSamples / sr << " s, " << fLow << " Hz, RMS " << level << ", first 20 ms " << start << std::endl;
            check (std::abs ((double) lowest.lengthInSamples - 4.0 * sr * seconds) < 2.0, "lowest key is 4x long");
            check (std::abs (fLow - freq) < 3.0, "stretched note keeps the original pitch");
            check (std::abs (level - stSineRms) < 0.15 * stSineRms, "stretched note keeps its level");
            check (start > 0.5 * stSineRms, "stretched note starts without a gap");
        }
    }

    // --- sinusoidal model --------------------------------------------------
    // Resynthesises the sine as one tracked partial (plus a near-silent noise layer),
    // so pitch, length and level should all come back almost exactly.
    std::cout << "Sinusoidal model" << std::endl;
    {
        manager->setAlgorithm ("sinusoidal");
        check (manager->getState()["algorithm"].toString() == "sinusoidal", "algorithm selected");

        manager->setMode (Mode::pitchShift);
        const auto tSms = juce::Time::getMillisecondCounterHiRes();
        manager->startRender();
        check (waitFor (*manager, "ready", 300000), "pitch render finishes");
        std::cout << "        (" << juce::String ((juce::Time::getMillisecondCounterHiRes() - tSms) / 1000.0, 2) << " s)" << std::endl;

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
            check (std::abs (level - sineRms) < 0.05 * sineRms, "pitched note keeps its level");
        }

        manager->setMode (Mode::timeStretch);
        manager->setSetting ("max_stretch", 4.0f);
        manager->startRender();
        check (waitFor (*manager, "ready", 300000), "stretch render finishes");

        if (installed != nullptr)
        {
            const auto longest = installed->readers.front()->lengthInSamples;
            const auto fLow = estimateFrequency (*installed->readers.front());
            const auto level = middleRms (*installed->readers.front());
            std::cout << "        lowest " << longest / sr << " s, " << fLow << " Hz, RMS " << level << std::endl;
            check (std::abs ((double) longest - 4.0 * sr * seconds) < 2.0, "lowest key is 4x long");
            check (std::abs (fLow - freq) < 3.0, "stretched note keeps the original pitch");
            check (std::abs (level - sineRms) < 0.05 * sineRms, "stretched note keeps its level");
        }
    }

    // --- Rubber Band R3 ----------------------------------------------------
    // Pitch-shifts natively, so check both positions of every switch: defaults first,
    // then Short window + Preserved formants + Together stereo.
    std::cout << "Rubber Band R3" << std::endl;
    {
        manager->setAlgorithm ("rubberband_r3");
        check (manager->getState()["algorithm"].toString() == "rubberband_r3", "algorithm selected");

        juce::String category;
        int switches = 0;
        const auto state = manager->getState();   // keep it alive: the loop walks its array
        for (const auto& a : *state["algorithms"].getArray())
            if (a["id"].toString() == "rubberband_r3")
            {
                category = a["category"].toString();
                for (const auto& p : *a["params"].getArray())
                    if (p["choices"].isArray() && p["choices"].size() == 2)
                        ++switches;
            }
        check (category == "Frequency-domain", "listed under Frequency-domain");
        check (switches == 3, "its three switches reach the UI with their labels");

        const auto rbSineRms = 0.5 / std::sqrt (2.0);

        // Peak of the first 5 ms. R3 output is time-aligned (offline mode removes its latency),
        // but its level settles over the first few tens of ms on this hard-starting sine,
        // so check that sound starts at once rather than for a full level there.
        const auto firstMsPeak = [] (juce::AudioFormatReader& reader)
        {
            const auto length = (int) (0.005 * reader.sampleRate);
            juce::AudioBuffer<float> buffer (1, length);
            reader.read (&buffer, 0, length, 0, true, false);
            return (double) buffer.getMagnitude (0, 0, length);
        };

        for (const auto alternate : { false, true })
        {
            const auto label = juce::String (alternate ? "Short / Preserved / Together" : "defaults");
            const auto position = alternate ? 1.0f : 0.0f;
            manager->setSetting ("window", position);
            manager->setSetting ("formants", position);
            manager->setSetting ("stereo", position);

            manager->setMode (Mode::pitchShift);
            const auto tRb = juce::Time::getMillisecondCounterHiRes();
            manager->startRender();
            check (waitFor (*manager, "ready", 300000), "pitch render finishes, " + label);
            std::cout << "        (" << juce::String ((juce::Time::getMillisecondCounterHiRes() - tRb) / 1000.0, 2) << " s)" << std::endl;

            if (installed != nullptr)
            {
                bool lengthsOk = true;
                for (auto& r : installed->readers)
                    lengthsOk &= r != nullptr && r->lengthInSamples == (juce::int64) (sr * seconds);
                check (lengthsOk, "all pitch notes have the source length");

                auto& c4 = *installed->readers[(size_t) (72 - installed->range.lowest)];
                const auto f72 = estimateFrequency (c4);
                const auto f48 = estimateFrequency (*installed->readers[(size_t) (48 - installed->range.lowest)]);
                const auto level = middleRms (*installed->readers[(size_t) (67 - installed->range.lowest)]);
                const auto start = firstMsPeak (c4);
                std::cout << "        C4 " << f72 << " Hz, C2 " << f48 << " Hz, G3 RMS " << level << ", C4 first 5 ms peak " << start << std::endl;
                check (std::abs (f72 - 2 * freq) < 6.0, "C4 is an octave up");
                check (std::abs (f48 - freq / 2) < 3.0, "C2 is an octave down");
                check (start > 0.05, "pitched note starts at once");

                // Preserved formants keep the source's spectral envelope, which for a lone
                // 220 Hz sine is one narrow peak, so shifted notes rightly come out quieter.
                if (! alternate)
                    check (std::abs (level - rbSineRms) < 0.15 * rbSineRms, "pitched note keeps its level");
            }

            manager->setMode (Mode::timeStretch);
            manager->setSetting ("max_stretch", 4.0f);
            manager->startRender();
            check (waitFor (*manager, "ready", 300000), "stretch render finishes, " + label);

            if (installed != nullptr)
            {
                auto& lowest = *installed->readers.front();
                const auto fLow = estimateFrequency (lowest);
                const auto level = middleRms (lowest);
                const auto start = firstMsPeak (lowest);
                std::cout << "        lowest " << lowest.lengthInSamples / sr << " s, " << fLow << " Hz, RMS " << level << ", first 5 ms peak " << start << std::endl;
                check (std::abs ((double) lowest.lengthInSamples - 4.0 * sr * seconds) < 2.0, "lowest key is 4x long");
                check (std::abs (fLow - freq) < 3.0, "stretched note keeps the original pitch");
                check (std::abs (level - rbSineRms) < 0.15 * rbSineRms, "stretched note keeps its level");
                check (start > 0.05, "stretched note starts at once");
            }
        }
    }

    // --- phase vocoder -----------------------------------------------------
    std::cout << "Phase vocoder" << std::endl;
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
