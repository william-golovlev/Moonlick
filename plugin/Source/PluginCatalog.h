#pragma once
#include <juce_audio_processors/juce_audio_processors.h>

// The VST3 instruments installed on this computer, so a Moonlick part can be played by one of them.
// One catalog is shared by every Moonlick in the session (juce::SharedResourcePointer). The list is
// cached on disk and never rebuilt from scratch: once per session Moonlick quietly looks for plugins that
// are new (or updated, or uninstalled) since the list was saved, on a background thread. Rescan does the
// same and also gives plugins that failed before another try. A plugin that crashes the scan is skipped.
class PluginCatalog : public juce::ChangeBroadcaster, private juce::Thread
{
public:
    PluginCatalog();
    ~PluginCatalog() override;

    juce::AudioPluginFormatManager& formats() { return formatManager; }

    void lookForNew();                    // once per session; only new or changed plugin files are opened
    void rescan();                        // the same, now, and failed plugins are tried again
    bool isScanning() const { return busy; }
    bool checkedThisSession() const { return checked; }
    juce::String nowScanning() const { const juce::ScopedLock l (lock); return scanningName; }
    bool hasScanned() const { return scannedOnce; }

    struct Entry { juce::String id, name, vendor, format; };
    std::vector<Entry> instruments() const;
    std::optional<juce::PluginDescription> find (const juce::String& id) const;

private:
    void run() override;
    void save();

    juce::AudioPluginFormatManager formatManager;
    juce::KnownPluginList known;
    juce::File folder, cacheFile, pedalFile;
    mutable juce::CriticalSection lock;
    juce::String scanningName, searchPath;
    std::atomic<bool> scannedOnce { false }, retryFailed { false }, checked { false }, busy { false };
};
