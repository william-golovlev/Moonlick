#pragma once
#include <juce_gui_extra/juce_gui_extra.h>
#include "PluginProcessor.h"

// The editor is a WebView showing the same page as the design mockup. The page generates the riff and
// sends it here; this side reports the playhead and the live chord back about 30 times a second.
class MoonlickEditor : public juce::AudioProcessorEditor, private juce::Timer, private juce::ChangeListener
{
public:
    explicit MoonlickEditor (MoonlickProcessor&);
    ~MoonlickEditor() override;
    void resized() override { web.setBounds (getLocalBounds()); }
    void paint (juce::Graphics& g) override { g.fillAll (juce::Colour (0xffe4ded5)); }

private:
    void timerCallback() override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override { sendPluginList(); }
    void sendPluginList();
    juce::WebBrowserComponent::Options makeOptions();
    static std::optional<juce::WebBrowserComponent::Resource> getResource (const juce::String& url);

    MoonlickProcessor& proc;
    juce::WebBrowserComponent web;
    juce::String lastSent;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MoonlickEditor)
};
