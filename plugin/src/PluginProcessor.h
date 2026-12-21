#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_basics/juce_audio_basics.h>

#include "RenderManager.h"

namespace ParamID
{
    inline constexpr const char* level   = "level";
    inline constexpr const char* attack  = "attack";
    inline constexpr const char* release = "release";
    inline constexpr const char* poly    = "poly";
}

/**
    Plethora Sampler.

    Renders a sample into 37..88 notes (default 49) with the chosen algorithm, then plays
    those renders as an instrument. Pitch mode: each key is a semitone, every note
    the same length. Stretch mode: every key the same pitch, each a different length.

    The audio thread never computes a stretch; it only reads memory-mapped WAV files.
*/
class PlethoraProcessor final : public juce::AudioProcessor,
                                private juce::AsyncUpdater
{
public:
    PlethoraProcessor();
    ~PlethoraProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override                     { return true; }

    const juce::String getName() const override         { return JucePlugin_Name; }
    bool acceptsMidi() const override                   { return true; }
    bool producesMidi() const override                  { return false; }
    bool isMidiEffect() const override                  { return false; }
    double getTailLengthSeconds() const override        { return 0.0; }

    int getNumPrograms() override                       { return 1; }
    int getCurrentProgram() override                    { return 0; }
    void setCurrentProgram (int) override               {}
    const juce::String getProgramName (int) override    { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    RenderManager& getRenderManager() noexcept          { return renderManager; }

    juce::AudioProcessorValueTreeState state;

    /** Notes played from the host and from the on-screen keyboard; read by the UI. */
    juce::MidiKeyboardState keyboardState;

private:
    struct Voice
    {
        bool active = false;
        int note = -1;
        size_t index = 0;          // into RenderSet::readers
        double position = 0.0;     // in file samples
        double increment = 1.0;    // file sample rate / host sample rate
        float velocity = 0.0f;
        juce::uint32 startedAt = 0;
        juce::ADSR envelope;
        float cutGain = 1.0f;      // fades to 0 when a mono note-on cuts this voice
        float cutStep = 0.0f;      // per-sample fade; 0 = not being cut
    };

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void handleAsyncUpdate() override;
    void installRenderSet (std::unique_ptr<RenderSet> newSet);

    void handleMidi (const juce::MidiMessage& message);
    void startVoice (int note, float velocity);
    void releaseNote (int note);
    void cutAllVoices();
    void renderVoices (juce::AudioBuffer<float>& buffer, int startSample, int numSamples);
    void renderVoice (Voice& voice, juce::AudioBuffer<float>& buffer, int startSample, int numSamples);

    std::atomic<float>* levelParam   = nullptr;
    std::atomic<float>* attackParam  = nullptr;
    std::atomic<float>* releaseParam = nullptr;
    std::atomic<float>* polyParam    = nullptr;

    double hostSampleRate = 44100.0;
    juce::SmoothedValue<float> levelGain;

    std::array<Voice, 32> voices;
    juce::uint32 voiceCounter = 0;

    static constexpr int maxChunk = 256;
    static constexpr double maxIncrement = 8.0;
    static constexpr double cutFadeSeconds = 0.004;   // mono cut: short enough to sound instant, long enough not to click
    juce::AudioBuffer<float> scratch;

    // The audio thread holds this for the whole block; the message thread takes it
    // only to swap the pointer, so playback never sees a half-installed set.
    juce::SpinLock renderSetLock;
    std::unique_ptr<RenderSet> renderSet;
    bool renderSetChanged = false;

    juce::CriticalSection pendingStateLock;
    juce::ValueTree pendingState;

    // Declared last: its destructor stops render jobs before anything above goes away.
    RenderManager renderManager;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PlethoraProcessor)
};
