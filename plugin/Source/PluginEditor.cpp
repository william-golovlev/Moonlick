#include "PluginEditor.h"
#include <BinaryData.h>

juce::WebBrowserComponent::Options MoonlickEditor::makeOptions()
{
    auto& p = proc;
    using Opt = juce::WebBrowserComponent::Options;
    return Opt {}
       #if JUCE_WINDOWS
        .withBackend (Opt::Backend::webview2)
        .withWinWebView2Options (Opt::WinWebView2 {}
            .withUserDataFolder (juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("MoonlickWebView")))
       #endif
        .withNativeIntegrationEnabled()
        .withKeepPageLoadedWhenBrowserIsHidden()
        .withEventListener ("riff", [&p] (juce::var v) { p.setRiff (v); })
        .withEventListener ("state", [&p] (juce::var v) { p.setUiState (v.toString()); })
        .withEventListener ("transport", [&p] (juce::var v) { p.setTransport ((bool) v.getProperty ("play", false), v.getProperty ("mode", "loop").toString()); })
        .withEventListener ("plugins", [this] (juce::var) { proc.getCatalog().lookForNew(); sendPluginList(); })
        .withEventListener ("rescan", [this] (juce::var) { proc.getCatalog().rescan(); sendPluginList(); })
        .withEventListener ("ownWindow", [this] (juce::var) { proc.openOwnWindow(); })
        .withEventListener ("hello", [this] (juce::var)
        {
            if (proc.getUiState().isNotEmpty())
                web.emitEventIfBrowserIsVisible ("restore", proc.getUiState());
        })
        .withResourceProvider ([] (const juce::String& url) { return MoonlickEditor::getResource (url); });
}

MoonlickEditor::MoonlickEditor (MoonlickProcessor& p)
    : AudioProcessorEditor (p), proc (p), web (makeOptions())
{
    addAndMakeVisible (web);
    setResizable (true, false);
    setResizeLimits (800, 502, 1770, 1110);
    setSize (1180, 740);
    web.goToURL (juce::WebBrowserComponent::getResourceProviderRoot());
    proc.getCatalog().addChangeListener (this);
    proc.getCatalog().lookForNew();   // quietly, in the background: picks up instruments installed since last time
    startTimerHz (30);
}

MoonlickEditor::~MoonlickEditor() { proc.getCatalog().removeChangeListener (this); }

void MoonlickEditor::sendPluginList()
{
    auto& cat = proc.getCatalog();
    juce::Array<juce::var> list;
    for (auto& e : cat.instruments())
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("id", e.id); o->setProperty ("name", e.name); o->setProperty ("vendor", e.vendor); o->setProperty ("format", e.format);
        list.add (juce::var (o));
    }
    auto* o = new juce::DynamicObject();
    o->setProperty ("scanning", cat.isScanning());
    o->setProperty ("now", cat.nowScanning());
    o->setProperty ("scanned", cat.hasScanned());
    o->setProperty ("list", list);
    web.emitEventIfBrowserIsVisible ("pluginList", juce::var (o));
}

void MoonlickEditor::timerCallback()
{
    const auto pos = proc.getPosition();
    auto* o = new juce::DynamicObject();
    o->setProperty ("playing", pos.playing);
    o->setProperty ("sec", pos.sec);
    o->setProperty ("step", pos.step);
    o->setProperty ("mode", pos.mode);
    o->setProperty ("live", pos.live);
    o->setProperty ("own", pos.own);
    o->setProperty ("ownName", pos.ownName);
    o->setProperty ("ownError", pos.ownError);
    const juce::var v (o);
    const auto json = juce::JSON::toString (v, true);
    if (json == lastSent && ! pos.playing) return;   // nothing new while stopped
    lastSent = json;
    web.emitEventIfBrowserIsVisible ("pos", v);
}

std::optional<juce::WebBrowserComponent::Resource> MoonlickEditor::getResource (const juce::String& url)
{
    const auto path = url.upToFirstOccurrenceOf ("?", false, false);
    const char* data = nullptr; int size = 0; juce::String mime;
    if (path == "/" || path == "/index.html" || path == "/mockup.html") { data = BinaryData::mockup_html; size = BinaryData::mockup_htmlSize; mime = "text/html"; }
    else if (path == "/data/phrasing.json") { data = BinaryData::phrasing_json; size = BinaryData::phrasing_jsonSize; mime = "application/json"; }
    else return std::nullopt;
    juce::WebBrowserComponent::Resource r;
    r.data.resize ((size_t) size);
    std::memcpy (r.data.data(), data, (size_t) size);
    r.mimeType = mime;
    return r;
}
