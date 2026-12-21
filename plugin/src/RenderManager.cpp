#include "RenderManager.h"

#include <juce_cryptography/juce_cryptography.h>
#include <plethora/Registry.h>

using namespace plethora;

namespace
{
    constexpr int numPeaks = 560;               // waveform overview resolution
    constexpr double maxSampleSeconds = 600.0;  // refuse anything longer than 10 minutes

    juce::var specToVar (const ParamSpec& spec)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("id", juce::String (spec.id));
        o->setProperty ("name", juce::String (spec.name));
        o->setProperty ("unit", juce::String (spec.unit));
        o->setProperty ("min", spec.minValue);
        o->setProperty ("max", spec.maxValue);
        o->setProperty ("default", spec.defaultValue);
        o->setProperty ("step", spec.step);
        o->setProperty ("log", spec.logarithmic);

        if (! spec.choices.empty())
        {
            juce::Array<juce::var> labels;
            for (const auto& label : spec.choices)
                labels.add (juce::String (label));
            o->setProperty ("choices", labels);
        }

        return juce::var (o);
    }

    juce::var settingsToVar (const std::vector<ParamSpec>& specs, const Settings& settings)
    {
        auto* o = new juce::DynamicObject();
        for (const auto& spec : specs)
            o->setProperty (juce::Identifier (spec.id), settingValue (settings, spec));
        return juce::var (o);
    }

    juce::var settingsMapToVar (const std::map<juce::String, Settings>& map)
    {
        auto* o = new juce::DynamicObject();

        for (const auto& [key, settings] : map)
        {
            auto* inner = new juce::DynamicObject();
            for (const auto& [id, value] : settings)
                inner->setProperty (juce::Identifier (juce::String (id)), value);
            o->setProperty (juce::Identifier (key), juce::var (inner));
        }

        return juce::var (o);
    }

    std::map<juce::String, Settings> settingsMapFromVar (const juce::var& v)
    {
        std::map<juce::String, Settings> map;

        if (auto* o = v.getDynamicObject())
            for (const auto& entry : o->getProperties())
                if (auto* inner = entry.value.getDynamicObject())
                    for (const auto& setting : inner->getProperties())
                        map[entry.name.toString()][setting.name.toString().toStdString()] = (float) setting.value;

        return map;
    }

    bool writeWav (const juce::File& file, const AudioData& audio)
    {
        // Write to a temporary name first so a half-written file never counts as rendered.
        const auto temp = file.getSiblingFile (file.getFileNameWithoutExtension() + ".tmp");
        temp.deleteFile();

        std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (temp);
        if (static_cast<juce::FileOutputStream*> (stream.get())->failedToOpen())
            return false;

        juce::WavAudioFormat wav;
        auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions{}
                                                       .withSampleRate (audio.sampleRate)
                                                       .withNumChannels ((int) audio.numChannels())
                                                       .withBitsPerSample (32)
                                                       .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
        if (writer == nullptr)
            return false;

        std::vector<const float*> channels;
        for (const auto& ch : audio.channels)
            channels.push_back (ch.data());

        constexpr size_t chunk = 1 << 16;
        const auto total = audio.numFrames();

        for (size_t done = 0; done < total; done += chunk)
        {
            std::vector<const float*> offset;
            for (auto* p : channels)
                offset.push_back (p + done);

            if (! writer->writeFromFloatArrays (offset.data(), (int) offset.size(), (int) std::min (chunk, total - done)))
                return false;
        }

        writer.reset();   // flush and close before renaming
        return temp.moveFileTo (file);
    }

    const char* statusName (int status)
    {
        switch (status)
        {
            case 1:  return "queued";
            case 2:  return "rendering";
            case 3:  return "ready";
            case 4:  return "failed";
            default: return "missing";
        }
    }
}

//==============================================================================
RenderManager::RenderManager (InstallCallback installRenderSet)
    : install (std::move (installRenderSet)),
      // Low priority so rendering never competes with the audio thread; capped because
      // each job holds its whole output in memory while rendering.
      pool (juce::jlimit (1, 4, juce::SystemStats::getNumCpus() - 1),
            juce::Thread::osDefaultStackSize,
            juce::Thread::Priority::low)
{
    formats.registerBasicFormats();
    algorithmId = juce::String (allAlgorithms().front()->id());
    noteStatus.fill (missing);
}

RenderManager::~RenderManager()
{
    stopTimer();
    if (batch != nullptr)
        batch->cancelled = true;
    pool.removeAllJobs (true, 10000);
}

static juce::File& rootOverride()
{
    static juce::File folder;
    return folder;
}

void RenderManager::setRendersRootForTesting (const juce::File& folder)
{
    rootOverride() = folder;
}

juce::File RenderManager::rendersRoot()
{
    if (rootOverride() != juce::File())
        return rootOverride();

    return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
               .getChildFile ("Plethora Sampler")
               .getChildFile ("Renders");
}

//==============================================================================
void RenderManager::loadSample (const juce::File& file)
{
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));

    if (reader == nullptr)
    {
        setError ("Can't read " + file.getFileName() + " (unsupported format?)");
        return;
    }

    if ((double) reader->lengthInSamples > reader->sampleRate * maxSampleSeconds)
    {
        setError ("Sample is longer than 10 minutes.");
        return;
    }

    // The file is usable: drop the current sample's renders from playback.
    cancelRender();
    unloadRenderSet();
    error.clear();

    const auto hash = juce::MD5 (file).toHexString().substring (0, 10);

    // A file that is already a cache copy keeps its original name (the folder's).
    const auto isCacheCopy = file.getFileNameWithoutExtension() == "source"
                          && file.getParentDirectory().getParentDirectory() == rendersRoot();
    const auto name = isCacheCopy ? file.getParentDirectory().getFileName().upToLastOccurrenceOf ("-", false, false)
                                  : file.getFileNameWithoutExtension();

    sampleFolder = rendersRoot().getChildFile (juce::File::createLegalFileName (name) + "-" + hash);
    sampleFolder.createDirectory();

    sourceCopy = sampleFolder.getChildFile ("source" + file.getFileExtension());
    if (! sourceCopy.existsAsFile())
        file.copyFileTo (sourceCopy);

    const auto numChannels = (int) juce::jmin (2u, reader->numChannels);
    const auto length = (int) reader->lengthInSamples;

    juce::AudioBuffer<float> buffer (numChannels, length);
    reader->read (&buffer, 0, length, 0, true, numChannels > 1);

    auto audio = std::make_shared<AudioData>();
    audio->sampleRate = reader->sampleRate;
    for (int ch = 0; ch < numChannels; ++ch)
        audio->channels.emplace_back (buffer.getReadPointer (ch), buffer.getReadPointer (ch) + length);

    // Waveform overview: peak level per bin, all channels combined.
    peaks.assign (numPeaks, 0.0f);
    for (int i = 0; i < length; ++i)
    {
        const auto bin = (size_t) ((juce::int64) i * numPeaks / juce::jmax (1, length));
        for (int ch = 0; ch < numChannels; ++ch)
            peaks[bin] = juce::jmax (peaks[bin], std::abs (buffer.getSample (ch, i)));
    }

    source = std::move (audio);
    sampleName = name;

    refresh();
}

void RenderManager::setMode (Mode newMode)
{
    if (newMode == mode)
        return;

    cancelRender();
    mode = newMode;
    refresh();
}

void RenderManager::setAlgorithm (const juce::String& newId)
{
    if (newId == algorithmId || findAlgorithm (newId.toStdString()) == nullptr)
        return;

    cancelRender();
    algorithmId = newId;
    refresh();
}

void RenderManager::setSetting (const juce::String& settingId, float value)
{
    const auto key = settingId.toStdString();

    for (const auto& spec : currentAlgorithm()->parameters())
    {
        if (spec.id == key)
        {
            cancelRender();
            algorithmSettingsFor (algorithmId)[key] = value;
            refresh();
            return;
        }
    }

    for (const auto& spec : modeParameters (mode, currentAlgorithm()->maxStretch()))
    {
        if (spec.id == key)
        {
            cancelRender();
            modeSettings[modeId (mode)][key] = value;
            refresh();
            return;
        }
    }
}

void RenderManager::setNoteCount (int newCount)
{
    newCount = juce::jlimit (minNoteCount, maxNoteCount, newCount);

    if (newCount == noteCount)
        return;

    cancelRender();
    noteCount = newCount;
    refresh();
}

//==============================================================================
void RenderManager::startRender()
{
    if (source == nullptr || batch != nullptr)
        return;

    error.clear();

    const auto folder = folderFor (mode);
    folder.createDirectory();
    writeManifest (folder);

    auto newBatch = std::make_shared<Batch>();
    newBatch->folder = folder;

    const auto algorithm = currentAlgorithm();
    const auto targets = noteTargets (mode, modeSettingsFor (mode), getNoteRange(), algorithm->maxStretch());
    const auto settings = algorithmSettingsFor (algorithmId);

    // Count first so `remaining` is right before any job can finish.
    std::vector<size_t> toRender;
    for (size_t i = 0; i < targets.size(); ++i)
    {
        const auto done = noteFile (folder, targets[i].note).existsAsFile();
        newBatch->status[i] = done ? ready : queued;
        if (! done)
            toRender.push_back (i);
    }

    if (toRender.empty())
    {
        refresh();
        return;
    }

    newBatch->remaining = (int) toRender.size();
    batch = newBatch;

    for (const auto i : toRender)
    {
        RenderRequest request;
        request.mode = mode;
        request.semitones = targets[i].semitones;
        request.stretchFactor = targets[i].stretch;
        request.settings = settings;

        const auto file = noteFile (folder, targets[i].note);

        pool.addJob ([b = newBatch, src = source, algorithm, request, file, i]
        {
            if (! b->cancelled)
            {
                b->status[i] = rendering;

                const auto result = algorithm->render (*src, request, [&b, i] (double p)
                {
                    b->progress[i] = (float) p;
                    return ! b->cancelled.load();
                });

                if (b->cancelled || result.channels.empty())
                    b->status[i] = missing;
                else if (writeWav (file, result))
                    b->status[i] = ready;
                else
                {
                    b->status[i] = failed;
                    b->anyFailed = true;
                }
            }
            else
            {
                b->status[i] = missing;
            }

            --b->remaining;
        });
    }

    startTimerHz (10);
}

void RenderManager::cancelRender()
{
    if (batch == nullptr)
        return;

    batch->cancelled = true;
    pool.removeAllJobs (true, 10000);

    // Clean up half-written files.
    for (const auto& temp : batch->folder.findChildFiles (juce::File::findFiles, false, "*.tmp"))
        temp.deleteFile();

    batch.reset();
    stopTimer();
    refresh();
}

void RenderManager::timerCallback()
{
    if (batch == nullptr)
    {
        stopTimer();
        return;
    }

    if (batch->remaining.load() > 0)
        return;

    if (batch->anyFailed)
        setError ("Some notes failed to render (disk full or folder not writable?)");

    batch.reset();
    stopTimer();
    refresh();
}

void RenderManager::purge()
{
    if (! sampleFolder.isDirectory())
        return;

    cancelRender();
    unloadRenderSet();   // files must be unmapped before Windows lets them move

    for (const auto& name : { "pitch", "stretch" })
    {
        const auto dir = sampleFolder.getChildFile (name);
        if (dir.isDirectory() && ! dir.moveToTrash())
            setError ("Couldn't move " + dir.getFullPathName() + " to the Recycle Bin.");
    }

    refresh();
}

void RenderManager::openFolder() const
{
    auto folder = folderFor (mode);

    if (! folder.isDirectory())
        folder = sampleFolder.isDirectory() ? sampleFolder : rendersRoot();

    folder.createDirectory();
    folder.startAsProcess();
}

//==============================================================================
void RenderManager::refresh()
{
    noteStatus.fill (missing);
    readyCountByMode.clear();
    diskBytes = 0;

    if (source == nullptr)
    {
        unloadRenderSet();
        return;
    }

    const auto folder = folderFor (mode);
    const auto range = getNoteRange();

    for (int i = 0; i < range.count(); ++i)
        noteStatus[(size_t) i] = noteFile (folder, range.lowest + i).existsAsFile() ? ready : missing;

    for (const auto m : { Mode::pitchShift, Mode::timeStretch })
        readyCountByMode[modeId (m)] = countReadyNotes (folderFor (m));

    for (const auto& name : { "pitch", "stretch" })
        for (const auto& f : sampleFolder.getChildFile (name).findChildFiles (juce::File::findFiles, true, "*.wav"))
            diskBytes += f.getSize();

    const auto complete = readyCountByMode[modeId (mode)] == range.count();

    if (complete && loadedFolder != folder.getFullPathName())
        loadRenderSet (folder);
    else if (! complete)
        unloadRenderSet();
}

void RenderManager::loadRenderSet (const juce::File& folder)
{
    auto set = std::make_unique<RenderSet>();
    set->mode = mode;
    set->range = getNoteRange();

    juce::WavAudioFormat wav;

    for (int note = set->range.lowest; note <= set->range.highest; ++note)
    {
        std::unique_ptr<juce::MemoryMappedAudioFormatReader> reader (wav.createMemoryMappedReader (noteFile (folder, note)));

        if (reader == nullptr || ! reader->mapEntireFile())
        {
            setError ("Couldn't open rendered note " + juce::String (note));
            unloadRenderSet();
            return;
        }

        set->readers.push_back (std::move (reader));
    }

    install (std::move (set));
    loadedFolder = folder.getFullPathName();
}

void RenderManager::unloadRenderSet()
{
    if (loadedFolder.isEmpty())
        return;

    install (nullptr);
    loadedFolder.clear();
}

void RenderManager::setError (const juce::String& message)
{
    error = message;
}

//==============================================================================
std::shared_ptr<const Algorithm> RenderManager::currentAlgorithm() const
{
    if (auto a = findAlgorithm (algorithmId.toStdString()))
        return a;

    return allAlgorithms().front();
}

Settings& RenderManager::algorithmSettingsFor (const juce::String& id)
{
    return algorithmSettings[id];
}

const Settings& RenderManager::modeSettingsFor (Mode m) const
{
    static const Settings empty;
    const auto it = modeSettings.find (modeId (m));
    return it != modeSettings.end() ? it->second : empty;
}

juce::String RenderManager::settingsSignature (Mode m) const
{
    // Clamped values with fixed precision, so equal settings always map to the same folder.
    const auto algorithm = currentAlgorithm();
    const auto algoIt = algorithmSettings.find (algorithmId);
    const auto& algoValues = algoIt != algorithmSettings.end() ? algoIt->second : Settings{};

    juce::String signature;

    for (const auto& spec : algorithm->parameters())
        signature << spec.id << '=' << juce::String (settingValue (algoValues, spec), 3) << ';';

    for (const auto& spec : modeParameters (m, currentAlgorithm()->maxStretch()))
        signature << spec.id << '=' << juce::String (settingValue (modeSettingsFor (m), spec), 3) << ';';

    // A stretch key's length depends on its place in the range; a pitch key's doesn't.
    if (m == Mode::timeStretch)
        signature << "notes=" << noteCount << ';';

    return signature;
}

juce::File RenderManager::folderFor (Mode m) const
{
    if (sampleFolder == juce::File())
        return {};

    const auto algorithm = currentAlgorithm();
    const auto hash = juce::String::toHexString (settingsSignature (m).hashCode64()).paddedLeft ('0', 16).substring (0, 8);

    return sampleFolder.getChildFile (modeId (m))
                       .getChildFile (juce::String (algorithm->id()) + "-v" + juce::String (algorithm->version()) + "-" + hash);
}

juce::File RenderManager::noteFile (const juce::File& folder, int note)
{
    return folder.getChildFile (juce::String (note).paddedLeft ('0', 3) + "_"
                                + juce::MidiMessage::getMidiNoteName (note, true, true, 3) + ".wav");
}

int RenderManager::countReadyNotes (const juce::File& folder) const
{
    if (! folder.isDirectory())
        return 0;

    const auto range = getNoteRange();
    int count = 0;
    for (int note = range.lowest; note <= range.highest; ++note)
        count += noteFile (folder, note).existsAsFile() ? 1 : 0;
    return count;
}

juce::int64 RenderManager::estimateBytes (Mode m) const
{
    if (source == nullptr)
        return 0;

    double frames = 0.0;
    for (const auto& t : noteTargets (m, modeSettingsFor (m), getNoteRange(), currentAlgorithm()->maxStretch()))
        frames += (double) source->numFrames() * (m == Mode::timeStretch ? t.stretch : 1.0);

    return (juce::int64) (frames * (double) source->numChannels() * 4.0);
}

void RenderManager::writeManifest (const juce::File& folder) const
{
    const auto algorithm = currentAlgorithm();
    auto* o = new juce::DynamicObject();
    o->setProperty ("sample", sampleName);
    o->setProperty ("mode", modeId (mode));
    o->setProperty ("algorithm", juce::String (algorithm->id()));
    o->setProperty ("algorithmVersion", algorithm->version());
    o->setProperty ("algorithmSettings", settingsToVar (algorithm->parameters(), algorithmSettings.count (algorithmId) ? algorithmSettings.at (algorithmId) : Settings{}));
    o->setProperty ("modeSettings", settingsToVar (modeParameters (mode, currentAlgorithm()->maxStretch()), modeSettingsFor (mode)));
    o->setProperty ("rootNote", rootNote);
    o->setProperty ("lowestNote", getNoteRange().lowest);
    o->setProperty ("highestNote", getNoteRange().highest);
    o->setProperty ("signature", settingsSignature (mode));

    folder.getChildFile ("manifest.json").replaceWithText (juce::JSON::toString (juce::var (o)));
}

//==============================================================================
juce::var RenderManager::getState() const
{
    auto* state = new juce::DynamicObject();
    const auto algorithm = currentAlgorithm();
    const auto range = getNoteRange();
    const auto targets = noteTargets (mode, modeSettingsFor (mode), range, algorithm->maxStretch());
    const auto isRendering = batch != nullptr;

    // Sample
    if (source != nullptr)
    {
        auto* s = new juce::DynamicObject();
        s->setProperty ("name", sampleName);
        s->setProperty ("durationSec", (double) source->numFrames() / source->sampleRate);
        s->setProperty ("sampleRate", source->sampleRate);
        s->setProperty ("channels", (int) source->numChannels());

        juce::Array<juce::var> peakArray;
        for (auto p : peaks)
            peakArray.add (juce::roundToInt (p * 1000.0f) / 1000.0);
        s->setProperty ("peaks", peakArray);

        state->setProperty ("sample", juce::var (s));
    }
    else
    {
        state->setProperty ("sample", juce::var());
    }

    // Algorithms
    juce::Array<juce::var> algorithms;
    for (const auto& a : allAlgorithms())
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("id", juce::String (a->id()));
        o->setProperty ("name", juce::String (a->name()));
        o->setProperty ("category", juce::String (a->category()));
        o->setProperty ("description", juce::String (a->description()));
        o->setProperty ("licence", juce::String (a->licence()));
        o->setProperty ("version", a->version());

        juce::Array<juce::var> params;
        for (const auto& spec : a->parameters())
            params.add (specToVar (spec));
        o->setProperty ("params", params);

        algorithms.add (juce::var (o));
    }

    juce::Array<juce::var> modeParams;
    for (const auto& spec : modeParameters (mode, currentAlgorithm()->maxStretch()))
        modeParams.add (specToVar (spec));

    const auto algoIt = algorithmSettings.find (algorithmId);

    state->setProperty ("mode", modeId (mode));
    state->setProperty ("algorithm", juce::String (algorithm->id()));
    state->setProperty ("algorithms", algorithms);
    state->setProperty ("algorithmSettings", settingsToVar (algorithm->parameters(), algoIt != algorithmSettings.end() ? algoIt->second : Settings{}));
    state->setProperty ("modeParams", modeParams);
    state->setProperty ("modeSettings", settingsToVar (modeParameters (mode, currentAlgorithm()->maxStretch()), modeSettingsFor (mode)));

    // Notes
    juce::Array<juce::var> notes;
    double progressSum = 0.0;
    int readyCount = 0;

    for (size_t i = 0; i < targets.size(); ++i)
    {
        const auto status = isRendering ? batch->status[i].load() : noteStatus[i];
        const auto progress = status == ready ? 1.0f : (status == rendering ? batch->progress[i].load() : 0.0f);
        progressSum += progress;
        readyCount += status == ready ? 1 : 0;

        auto* n = new juce::DynamicObject();
        n->setProperty ("note", targets[i].note);
        n->setProperty ("name", juce::MidiMessage::getMidiNoteName (targets[i].note, true, true, 3));
        n->setProperty ("semitones", targets[i].semitones);
        n->setProperty ("stretch", targets[i].stretch);
        n->setProperty ("durationSec", source != nullptr ? (double) source->numFrames() / source->sampleRate
                                                              * (mode == Mode::timeStretch ? targets[i].stretch : 1.0)
                                                          : 0.0);
        n->setProperty ("status", statusName (status));
        n->setProperty ("progress", progress);
        notes.add (juce::var (n));
    }

    state->setProperty ("notes", notes);

    // Per-mode readiness (for the mode buttons)
    auto* modes = new juce::DynamicObject();
    for (const auto m : { Mode::pitchShift, Mode::timeStretch })
    {
        const auto it = readyCountByMode.find (modeId (m));
        auto count = it != readyCountByMode.end() ? it->second : 0;
        if (isRendering && m == mode)
            count = readyCount;
        modes->setProperty (modeId (m), count);
    }
    state->setProperty ("modeReady", juce::var (modes));

    // Overall status
    juce::String status;
    if (source == nullptr)              status = "empty";
    else if (isRendering)               status = "rendering";
    else if (readyCount == range.count() && loadedFolder.isNotEmpty()) status = "ready";
    else                                status = "needsRender";

    state->setProperty ("status", status);
    state->setProperty ("progress", progressSum / (double) range.count());
    state->setProperty ("readyCount", readyCount);
    state->setProperty ("totalNotes", range.count());
    state->setProperty ("rootNote", rootNote);

    auto* noteCountSpec = new juce::DynamicObject();
    noteCountSpec->setProperty ("id", "note_count");
    noteCountSpec->setProperty ("name", "Range");
    noteCountSpec->setProperty ("unit", "keys");
    noteCountSpec->setProperty ("min", minNoteCount);
    noteCountSpec->setProperty ("max", maxNoteCount);
    noteCountSpec->setProperty ("default", defaultNoteCount);
    noteCountSpec->setProperty ("step", 1);
    noteCountSpec->setProperty ("log", false);
    state->setProperty ("noteCountSpec", juce::var (noteCountSpec));
    state->setProperty ("noteCount", noteCount);
    state->setProperty ("estimateBytes", estimateBytes (mode));
    state->setProperty ("diskBytes", diskBytes);
    state->setProperty ("folder", folderFor (mode).getFullPathName());
    state->setProperty ("error", error);

    return juce::var (state);
}

void RenderManager::saveState (juce::ValueTree& parent) const
{
    juce::ValueTree tree ("Renderer");
    tree.setProperty ("sourceFile", sourceCopy.getFullPathName(), nullptr);
    tree.setProperty ("mode", modeId (mode), nullptr);
    tree.setProperty ("algorithm", algorithmId, nullptr);
    tree.setProperty ("algorithmSettings", juce::JSON::toString (settingsMapToVar (algorithmSettings), true), nullptr);
    tree.setProperty ("modeSettings", juce::JSON::toString (settingsMapToVar (modeSettings), true), nullptr);
    tree.setProperty ("noteCount", noteCount, nullptr);

    parent.removeChild (parent.getChildWithName ("Renderer"), nullptr);
    parent.appendChild (tree, nullptr);
}

void RenderManager::restoreState (const juce::ValueTree& parent)
{
    const auto tree = parent.getChildWithName ("Renderer");
    if (! tree.isValid())
        return;

    cancelRender();

    mode = tree["mode"].toString() == "stretch" ? Mode::timeStretch : Mode::pitchShift;

    if (const auto id = tree["algorithm"].toString(); findAlgorithm (id.toStdString()) != nullptr)
        algorithmId = id;

    algorithmSettings = settingsMapFromVar (juce::JSON::parse (tree["algorithmSettings"].toString()));
    modeSettings = settingsMapFromVar (juce::JSON::parse (tree["modeSettings"].toString()));
    noteCount = juce::jlimit (minNoteCount, maxNoteCount, (int) tree.getProperty ("noteCount", defaultNoteCount));

    const juce::File file (tree["sourceFile"].toString());

    if (file.existsAsFile())
        loadSample (file);
    else if (file != juce::File())
        setError ("The saved sample is missing: " + file.getFullPathName());

    refresh();
}
