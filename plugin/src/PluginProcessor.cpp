#include "PluginProcessor.h"
#include "PluginEditor.h"

using namespace plethora;

namespace
{
    inline float hermite (float x0, float x1, float x2, float x3, float t) noexcept
    {
        const auto c1 = 0.5f * (x2 - x0);
        const auto c2 = x0 - 2.5f * x1 + 2.0f * x2 - 0.5f * x3;
        const auto c3 = 0.5f * (x3 - x0) + 1.5f * (x1 - x2);
        return ((c3 * t + c2) * t + c1) * t + x1;
    }
}

PlethoraProcessor::PlethoraProcessor()
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      state (*this, nullptr, "PlethoraState", createParameterLayout()),
      renderManager ([this] (std::unique_ptr<RenderSet> set) { installRenderSet (std::move (set)); })
{
    levelParam   = state.getRawParameterValue (ParamID::level);
    attackParam  = state.getRawParameterValue (ParamID::attack);
    releaseParam = state.getRawParameterValue (ParamID::release);
    polyParam    = state.getRawParameterValue (ParamID::poly);
}

PlethoraProcessor::~PlethoraProcessor()
{
    cancelPendingUpdate();
}

juce::AudioProcessorValueTreeState::ParameterLayout PlethoraProcessor::createParameterLayout()
{
    using namespace juce;

    AudioProcessorValueTreeState::ParameterLayout layout;

    layout.add (std::make_unique<AudioParameterFloat> (
        ParameterID { ParamID::level, 1 }, "Level",
        NormalisableRange<float> { -60.0f, 6.0f, 0.1f, 2.0f }, -6.0f,
        AudioParameterFloatAttributes().withLabel ("dB")));

    layout.add (std::make_unique<AudioParameterFloat> (
        ParameterID { ParamID::attack, 1 }, "Attack",
        NormalisableRange<float> { 0.0f, 2000.0f, 0.1f, 0.3f }, 2.0f,
        AudioParameterFloatAttributes().withLabel ("ms")));

    layout.add (std::make_unique<AudioParameterFloat> (
        ParameterID { ParamID::release, 1 }, "Release",
        NormalisableRange<float> { 5.0f, 5000.0f, 0.1f, 0.3f }, 150.0f,
        AudioParameterFloatAttributes().withLabel ("ms")));

    // On: every note rings out. Off (mono): each new note cuts whatever is sounding.
    layout.add (std::make_unique<AudioParameterBool> (
        ParameterID { ParamID::poly, 1 }, "Poly", true,
        AudioParameterBoolAttributes().withStringFromValueFunction ([] (bool on, int) { return on ? "Poly" : "Mono"; })));

    return layout;
}

bool PlethoraProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& out = layouts.getMainOutputChannelSet();
    return out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo();
}

void PlethoraProcessor::prepareToPlay (double newSampleRate, int)
{
    hostSampleRate = newSampleRate;

    levelGain.reset (hostSampleRate, 0.05);
    levelGain.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (levelParam->load(), -60.0f));

    scratch.setSize (2, (int) (maxChunk * maxIncrement) + 8);

    for (auto& v : voices)
    {
        v.active = false;
        v.envelope.setSampleRate (hostSampleRate);
    }

    keyboardState.reset();
}

//==============================================================================
void PlethoraProcessor::installRenderSet (std::unique_ptr<RenderSet> newSet)
{
    {
        const juce::SpinLock::ScopedLockType lock (renderSetLock);
        std::swap (renderSet, newSet);
        renderSetChanged = true;
    }

    // newSet now holds the old set; it is unmapped here, outside the lock.
}

void PlethoraProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    buffer.clear();

    // Merges notes clicked on the UI keyboard into `midi`, and tracks host notes for the UI.
    keyboardState.processNextMidiBuffer (midi, 0, buffer.getNumSamples(), true);

    const juce::SpinLock::ScopedTryLockType lock (renderSetLock);

    if (! lock.isLocked())
        return;   // a new set is being installed right now; skip one block

    if (renderSetChanged)
    {
        for (auto& v : voices)
            v.active = false;
        renderSetChanged = false;
    }

    if (renderSet == nullptr)
        return;   // nothing rendered yet: the instrument stays silent

    levelGain.setTargetValue (juce::Decibels::decibelsToGain (levelParam->load(), -60.0f));

    int position = 0;

    for (const auto metadata : midi)
    {
        const auto eventPosition = juce::jlimit (0, buffer.getNumSamples(), metadata.samplePosition);
        renderVoices (buffer, position, eventPosition - position);
        handleMidi (metadata.getMessage());
        position = eventPosition;
    }

    renderVoices (buffer, position, buffer.getNumSamples() - position);

    for (int i = 0; i < buffer.getNumSamples(); ++i)
    {
        const auto gain = levelGain.getNextValue();
        for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
            buffer.getWritePointer (ch)[i] *= gain;
    }
}

void PlethoraProcessor::handleMidi (const juce::MidiMessage& message)
{
    if (message.isNoteOn())
        startVoice (message.getNoteNumber(), message.getFloatVelocity());
    else if (message.isNoteOff())
        releaseNote (message.getNoteNumber());
    else if (message.isAllSoundOff())
        for (auto& v : voices) v.active = false;
    else if (message.isAllNotesOff())
        for (auto& v : voices) v.envelope.noteOff();
}

void PlethoraProcessor::startVoice (int note, float velocity)
{
    if (renderSet == nullptr || ! renderSet->range.contains (note))
        return;

    const auto index = (size_t) (note - renderSet->range.lowest);
    if (index >= renderSet->readers.size())
        return;

    auto* reader = renderSet->readers[index].get();
    if (reader == nullptr)
        return;

    if (polyParam->load() < 0.5f)
        cutAllVoices();      // mono: the new note replaces whatever is sounding
    else
        releaseNote (note);  // re-triggering a held note releases the previous one so they can overlap briefly

    // Free voice, or steal the oldest.
    auto* voice = &voices[0];
    for (auto& v : voices)
    {
        if (! v.active) { voice = &v; break; }
        if (v.startedAt < voice->startedAt) voice = &v;
    }

    voice->active = true;
    voice->note = note;
    voice->index = index;
    voice->position = 0.0;
    voice->increment = juce::jlimit (1.0 / maxIncrement, maxIncrement, reader->sampleRate / hostSampleRate);
    voice->velocity = velocity;
    voice->startedAt = ++voiceCounter;
    voice->cutGain = 1.0f;
    voice->cutStep = 0.0f;

    voice->envelope.setSampleRate (hostSampleRate);
    voice->envelope.setParameters ({ attackParam->load() / 1000.0f, 0.0f, 1.0f, releaseParam->load() / 1000.0f });
    voice->envelope.reset();
    voice->envelope.noteOn();
}

void PlethoraProcessor::releaseNote (int note)
{
    for (auto& v : voices)
        if (v.active && v.note == note)
        {
            v.envelope.noteOff();
            v.note = -1;   // so a later note-off for the same key doesn't release the new voice
        }
}

void PlethoraProcessor::cutAllVoices()
{
    const auto step = (float) (1.0 / (cutFadeSeconds * hostSampleRate));

    for (auto& v : voices)
        if (v.active)
        {
            v.cutStep = juce::jmax (v.cutStep, step);
            v.note = -1;   // its note-off must not touch the voice that replaces it
        }
}

void PlethoraProcessor::renderVoices (juce::AudioBuffer<float>& buffer, int startSample, int numSamples)
{
    if (numSamples <= 0)
        return;

    for (auto& v : voices)
        if (v.active)
            renderVoice (v, buffer, startSample, numSamples);
}

void PlethoraProcessor::renderVoice (Voice& voice, juce::AudioBuffer<float>& buffer, int startSample, int numSamples)
{
    auto* reader = renderSet->readers[voice.index].get();
    const auto length = (double) reader->lengthInSamples;
    const auto fileChannels = (int) juce::jmin (2u, reader->numChannels);
    float* scratchPtrs[2] = { scratch.getWritePointer (0), scratch.getWritePointer (1) };

    while (numSamples > 0 && voice.active)
    {
        const auto chunk = juce::jmin (numSamples, maxChunk);

        // Source frames covering this chunk, plus one before and two after for interpolation.
        const auto first = (juce::int64) std::floor (voice.position) - 1;
        const auto last  = (juce::int64) std::floor (voice.position + (chunk - 1) * voice.increment) + 2;
        const auto count = (int) (last - first + 1);

        reader->read (scratchPtrs, fileChannels, first, count);

        for (int i = 0; i < chunk; ++i)
        {
            if (voice.position >= length || ! voice.envelope.isActive())
            {
                voice.active = false;
                break;
            }

            const auto local = voice.position - (double) first;
            const auto i0 = (int) local;
            const auto t = (float) (local - i0);
            if (voice.cutStep > 0.0f)
            {
                voice.cutGain -= voice.cutStep;
                if (voice.cutGain <= 0.0f)
                {
                    voice.active = false;
                    break;
                }
            }

            const auto gain = voice.envelope.getNextSample() * voice.velocity * voice.cutGain;

            for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
            {
                const auto* s = scratchPtrs[juce::jmin (ch, fileChannels - 1)];
                buffer.getWritePointer (ch)[startSample + i] += gain * hermite (s[i0 - 1], s[i0], s[i0 + 1], s[i0 + 2], t);
            }

            voice.position += voice.increment;
        }

        startSample += chunk;
        numSamples -= chunk;
    }
}

//==============================================================================
juce::AudioProcessorEditor* PlethoraProcessor::createEditor()
{
    return new PlethoraEditor (*this);
}

void PlethoraProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto tree = state.copyState();
    renderManager.saveState (tree);

    if (auto xml = tree.createXml())
        copyXmlToBinary (*xml, destData);
}

void PlethoraProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    auto xml = getXmlFromBinary (data, sizeInBytes);
    if (xml == nullptr || ! xml->hasTagName (state.state.getType()))
        return;

    auto tree = juce::ValueTree::fromXml (*xml);
    state.replaceState (tree);

    // The render manager lives on the message thread; hosts may call this from elsewhere.
    {
        const juce::ScopedLock lock (pendingStateLock);
        pendingState = tree;
    }

    if (juce::MessageManager::existsAndIsCurrentThread())
    {
        cancelPendingUpdate();
        handleAsyncUpdate();
    }
    else
    {
        triggerAsyncUpdate();
    }
}

void PlethoraProcessor::handleAsyncUpdate()
{
    juce::ValueTree tree;
    {
        const juce::ScopedLock lock (pendingStateLock);
        std::swap (tree, pendingState);
    }

    if (tree.isValid())
        renderManager.restoreState (tree);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new PlethoraProcessor();
}
