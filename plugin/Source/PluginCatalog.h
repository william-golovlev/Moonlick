#pragma once
#include <juce_audio_processors/juce_audio_processors.h>

// The VST3 instruments installed on this computer, so a Moonlick part can be played by one of them.
// One catalog is shared by every Moonlick in the session (juce::SharedResourcePointer). The list is
// cached on disk; the first time it is needed it is built by a scan on a background thread, and the
// UI can ask for a fresh rescan. A plugin that crashes the scan is skipped next time.
class PluginCatalog : public juce::ChangeBroadcaster, private juce::Thread
{
public:
    PluginCatalog();
    ~PluginCatalog() override;

    juce::AudioPluginFormatManager& formats() { return formatManager; }

    void scanIfNeverScanned();
    void rescan();
    bool isScanning() const { return isThreadRunning(); }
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
    std::atomic<bool> scannedOnce { false }, fullRescan { false };
};
