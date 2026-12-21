#include "PluginEditor.h"
#include "PlethoraUIData.h"

namespace
{
    const juce::String devServerAddress { "http://localhost:5173/" };

    const char* mimeForExtension (const juce::String& extension)
    {
        static const std::unordered_map<juce::String, const char*> mimeMap
        {
            { "html",  "text/html" },
            { "js",    "text/javascript" },
            { "css",   "text/css" },
            { "json",  "application/json" },
            { "map",   "application/json" },
            { "svg",   "image/svg+xml" },
            { "png",   "image/png" },
            { "jpg",   "image/jpeg" },
            { "ico",   "image/vnd.microsoft.icon" },
            { "woff2", "font/woff2" },
            { "ttf",   "font/ttf" },
        };

        if (const auto it = mimeMap.find (extension.toLowerCase()); it != mimeMap.end())
            return it->second;

        return "application/octet-stream";
    }
}

bool SinglePageBrowser::pageAboutToLoad (const juce::String& newURL)
{
   #if PLETHORA_UI_DEV_SERVER
    if (newURL.startsWith (devServerAddress))
        return true;
   #endif

    return newURL.startsWith (getResourceProviderRoot());
}

//==============================================================================
PlethoraEditor::PlethoraEditor (PlethoraProcessor& p)
    : AudioProcessorEditor (&p),
      processor (p),
      manager (p.getRenderManager()),
      browser (makeBrowserOptions()),
      levelAttachment   (*processor.state.getParameter (ParamID::level),   levelRelay,   nullptr),
      attackAttachment  (*processor.state.getParameter (ParamID::attack),  attackRelay,  nullptr),
      releaseAttachment (*processor.state.getParameter (ParamID::release), releaseRelay, nullptr),
      polyAttachment    (*processor.state.getParameter (ParamID::poly),    polyRelay,    nullptr)
{
    addAndMakeVisible (browser);

   #if PLETHORA_UI_DEV_SERVER
    browser.goToURL (devServerAddress);
   #else
    browser.goToURL (juce::WebBrowserComponent::getResourceProviderRoot());
   #endif

    setResizable (true, true);
    setResizeLimits (designWidth / 2, designHeight / 2, designWidth * 2, designHeight * 2);
    getConstrainer()->setFixedAspectRatio ((double) designWidth / (double) designHeight);
    setSize (designWidth, designHeight);

    startTimerHz (15);
}

PlethoraEditor::~PlethoraEditor()
{
    stopTimer();
}

juce::WebBrowserComponent::Options PlethoraEditor::makeBrowserOptions()
{
    using Options = juce::WebBrowserComponent::Options;

    // Wraps a void action so every native function resolves its JS promise.
    auto action = [] (std::function<void (const Args&)> fn)
    {
        return [fn = std::move (fn)] (const Args& args, Completion complete)
        {
            fn (args);
            complete (true);
        };
    };

    return Options{}
        .withBackend (Options::Backend::webview2)
        .withWinWebView2Options (Options::WinWebView2{}
                                     .withUserDataFolder (juce::File::getSpecialLocation (juce::File::tempDirectory)
                                                              .getChildFile ("PlethoraSamplerWebView")))
        .withNativeIntegrationEnabled()
        .withKeepPageLoadedWhenBrowserIsHidden()
        .withOptionsFrom (levelRelay)
        .withOptionsFrom (attackRelay)
        .withOptionsFrom (releaseRelay)
        .withOptionsFrom (polyRelay)
        .withNativeFunction ("getState", [this] (const Args&, Completion complete)
        {
            complete (manager.getState());
        })
        .withNativeFunction ("loadSample",   action ([this] (const Args&) { chooseSample(); }))
        .withNativeFunction ("setMode",      action ([this] (const Args& a)
        {
            manager.setMode (a[0].toString() == "stretch" ? plethora::Mode::timeStretch : plethora::Mode::pitchShift);
        }))
        .withNativeFunction ("setAlgorithm", action ([this] (const Args& a) { manager.setAlgorithm (a[0].toString()); }))
        .withNativeFunction ("setSetting",   action ([this] (const Args& a) { manager.setSetting (a[0].toString(), (float) a[1]); }))
        .withNativeFunction ("setNoteCount", action ([this] (const Args& a) { manager.setNoteCount (juce::roundToInt ((double) a[0])); }))
        .withNativeFunction ("render",       action ([this] (const Args&) { manager.startRender(); }))
        .withNativeFunction ("cancelRender", action ([this] (const Args&) { manager.cancelRender(); }))
        .withNativeFunction ("purge",        action ([this] (const Args&) { manager.purge(); }))
        .withNativeFunction ("openFolder",   action ([this] (const Args&) { manager.openFolder(); }))
        .withNativeFunction ("noteOn",       action ([this] (const Args& a) { processor.keyboardState.noteOn (1, (int) a[0], 0.8f); }))
        .withNativeFunction ("noteOff",      action ([this] (const Args& a) { processor.keyboardState.noteOff (1, (int) a[0], 0.0f); }))
        .withResourceProvider ([this] (const auto& url) { return getResource (url); }
                              #if PLETHORA_UI_DEV_SERVER
                               // Only dev builds let the Vite dev server's page talk to the plugin.
                               , juce::URL { devServerAddress }.getOrigin()
                              #endif
                               );
}

void PlethoraEditor::chooseSample()
{
    fileChooser = std::make_unique<juce::FileChooser> ("Load a sample", juce::File(),
                                                       "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3");

    fileChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [this] (const juce::FileChooser& chooser)
                              {
                                  const auto file = chooser.getResult();
                                  if (file.existsAsFile())
                                      manager.loadSample (file);
                              });
}

juce::var PlethoraEditor::activeNotes() const
{
    juce::Array<juce::var> notes;

    for (int note = 0; note < 128; ++note)
        if (processor.keyboardState.isNoteOnForChannels (0xffff, note))
            notes.add (note);

    return notes;
}

void PlethoraEditor::timerCallback()
{
    const auto state = manager.getState();
    const auto stateJson = juce::JSON::toString (state, true);

    if (stateJson != lastStateJson)
    {
        lastStateJson = stateJson;
        browser.emitEventIfBrowserIsVisible ("plethoraState", state);
    }

    const auto notes = activeNotes();
    const auto notesJson = juce::JSON::toString (notes, true);

    if (notesJson != lastNotesJson)
    {
        lastNotesJson = notesJson;
        browser.emitEventIfBrowserIsVisible ("activeNotes", notes);
    }
}

void PlethoraEditor::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour (0xff17181b));
}

void PlethoraEditor::resized()
{
    browser.setBounds (getLocalBounds());
}

std::optional<juce::WebBrowserComponent::Resource> PlethoraEditor::getResource (const juce::String& url) const
{
    // url is the path part, e.g. "/" or "/assets/index.js".
    // Binary data is looked up by the file's original name (Vite emits fixed names).
    auto path = url.upToFirstOccurrenceOf ("?", false, false).trimCharactersAtStart ("/");
    if (path.isEmpty())
        path = "index.html";

    const auto filename = path.fromLastOccurrenceOf ("/", false, false);

    for (int i = 0; i < PlethoraUIData::namedResourceListSize; ++i)
    {
        if (filename != PlethoraUIData::originalFilenames[i])
            continue;

        int size = 0;
        const auto* data = PlethoraUIData::getNamedResource (PlethoraUIData::namedResourceList[i], size);

        if (data == nullptr)
            return std::nullopt;

        std::vector<std::byte> bytes ((size_t) size);
        std::memcpy (bytes.data(), data, (size_t) size);

        return juce::WebBrowserComponent::Resource { std::move (bytes),
                                                     mimeForExtension (filename.fromLastOccurrenceOf (".", false, false)) };
    }

    return std::nullopt;
}
