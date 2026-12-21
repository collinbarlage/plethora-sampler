#pragma once

#include <juce_gui_extra/juce_gui_extra.h>
#include "PluginProcessor.h"

/** WebBrowserComponent that refuses to navigate away from the plugin UI. */
struct SinglePageBrowser final : juce::WebBrowserComponent
{
    using WebBrowserComponent::WebBrowserComponent;
    bool pageAboutToLoad (const juce::String& newURL) override;
};

/**
    Hosts the React UI (ui/) in a WebView2 browser.

    - Automatable parameters (level, attack, release) go through WebSliderRelays;
      the mono/poly switch through a WebToggleButtonRelay.
    - Render controls (load, mode, algorithm, settings, render, purge, open folder,
      keyboard clicks) are native functions the UI calls.
    - The render state is pushed to the UI as a "plethoraState" event whenever it
      changes, and held notes as "activeNotes".
*/
class PlethoraEditor final : public juce::AudioProcessorEditor,
                             private juce::Timer
{
public:
    explicit PlethoraEditor (PlethoraProcessor&);
    ~PlethoraEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    // Design size of the UI panel; must match DESIGN_W/DESIGN_H in ui/src/App.jsx.
    static constexpr int designWidth  = 1120;
    static constexpr int designHeight = 720;

private:
    using Args = juce::Array<juce::var>;
    using Completion = juce::WebBrowserComponent::NativeFunctionCompletion;

    juce::WebBrowserComponent::Options makeBrowserOptions();
    std::optional<juce::WebBrowserComponent::Resource> getResource (const juce::String& url) const;
    juce::var activeNotes() const;
    void chooseSample();
    void timerCallback() override;

    PlethoraProcessor& processor;
    RenderManager& manager;

    // Relays must be constructed before the browser that uses them.
    juce::WebSliderRelay levelRelay   { ParamID::level };
    juce::WebSliderRelay attackRelay  { ParamID::attack };
    juce::WebSliderRelay releaseRelay { ParamID::release };
    juce::WebToggleButtonRelay polyRelay { ParamID::poly };

    SinglePageBrowser browser;

    // Attachments must be constructed after the browser.
    juce::WebSliderParameterAttachment levelAttachment;
    juce::WebSliderParameterAttachment attackAttachment;
    juce::WebSliderParameterAttachment releaseAttachment;
    juce::WebToggleButtonParameterAttachment polyAttachment;

    std::unique_ptr<juce::FileChooser> fileChooser;
    juce::String lastStateJson;
    juce::String lastNotesJson;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PlethoraEditor)
};
