#pragma once

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_data_structures/juce_data_structures.h>
#include <juce_events/juce_events.h>

#include <plethora/Algorithm.h>
#include <plethora/KeyMap.h>

#include <array>
#include <atomic>

/** The rendered notes for one mode, memory-mapped for playback. */
struct RenderSet
{
    plethora::Mode mode = plethora::Mode::pitchShift;
    plethora::NoteRange range;
    std::vector<std::unique_ptr<juce::MemoryMappedAudioFormatReader>> readers;   // one per note, range.lowest first
};

/**
    Owns the loaded sample, the render cache on disk and the background render jobs.

    Cache layout (under Documents/Plethora Sampler/Renders):

        <sample name>-<hash>/
            source.wav                      copy of the loaded sample
            pitch/<algorithm>-v<version>-<settings hash>/
                manifest.json
                048_C2.wav ... 084_C5.wav       (one file per note of the range)
            stretch/<algorithm>-v<version>-<settings hash>/
                ...

    A folder is "ready" when every note of the current range has a file. Changing any
    setting points at a different folder, so earlier renders stay usable when you switch
    back. The note range is part of a stretch folder's settings (each key's stretch
    depends on the range), but not a pitch folder's: a wider pitch range only adds notes.

    Everything here runs on the message thread, except the render jobs, which only
    touch their own Batch.
*/
class RenderManager final : private juce::Timer
{
public:
    /** Called (on the message thread) to hand a new RenderSet to the audio side; nullptr = unload. */
    using InstallCallback = std::function<void (std::unique_ptr<RenderSet>)>;

    explicit RenderManager (InstallCallback installRenderSet);
    ~RenderManager() override;

    void loadSample (const juce::File& file);
    void setMode (plethora::Mode newMode);
    void setAlgorithm (const juce::String& algorithmId);
    void setSetting (const juce::String& settingId, float value);
    void setNoteCount (int newCount);
    void startRender();
    void cancelRender();
    void purge();
    void openFolder() const;

    plethora::Mode getMode() const noexcept { return mode; }
    plethora::NoteRange getNoteRange() const noexcept { return plethora::noteRange (noteCount); }

    /** Full UI state as a JSON-able var. */
    juce::var getState() const;

    void saveState (juce::ValueTree& parent) const;
    void restoreState (const juce::ValueTree& parent);

    static juce::File rendersRoot();

    /** Tests only: render somewhere other than Documents. */
    static void setRendersRootForTesting (const juce::File& folder);

    /** Folder of the current mode's render (exists only once something was rendered). */
    juce::File currentFolder() const { return folderFor (mode); }

private:
    enum NoteStatus { missing = 0, queued, rendering, ready, failed };

    struct Batch
    {
        juce::File folder;
        std::atomic<bool> cancelled { false };
        std::atomic<bool> anyFailed { false };
        std::atomic<int> remaining { 0 };
        std::array<std::atomic<int>, plethora::maxNoteCount> status {};
        std::array<std::atomic<float>, plethora::maxNoteCount> progress {};
    };

    void timerCallback() override;

    void refresh();
    void loadRenderSet (const juce::File& folder);
    void unloadRenderSet();
    void setError (const juce::String& message);

    std::shared_ptr<const plethora::Algorithm> currentAlgorithm() const;
    plethora::Settings& algorithmSettingsFor (const juce::String& algorithmId);
    const plethora::Settings& modeSettingsFor (plethora::Mode m) const;
    juce::String settingsSignature (plethora::Mode m) const;
    juce::File folderFor (plethora::Mode m) const;
    static juce::File noteFile (const juce::File& folder, int note);
    int countReadyNotes (const juce::File& folder) const;
    juce::int64 estimateBytes (plethora::Mode m) const;
    void writeManifest (const juce::File& folder) const;

    InstallCallback install;
    juce::AudioFormatManager formats;
    juce::ThreadPool pool;

    // Sample
    std::shared_ptr<const plethora::AudioData> source;
    juce::String sampleName;
    juce::File sampleFolder;
    juce::File sourceCopy;
    std::vector<float> peaks;

    // Settings
    plethora::Mode mode = plethora::Mode::pitchShift;
    juce::String algorithmId;
    std::map<juce::String, plethora::Settings> algorithmSettings;   // by algorithm id
    std::map<juce::String, plethora::Settings> modeSettings;        // by mode id
    int noteCount = plethora::defaultNoteCount;

    // Status
    std::shared_ptr<Batch> batch;
    std::array<int, plethora::maxNoteCount> noteStatus {};
    std::map<juce::String, int> readyCountByMode;
    juce::String loadedFolder;
    juce::int64 diskBytes = 0;
    juce::String error;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RenderManager)
};
