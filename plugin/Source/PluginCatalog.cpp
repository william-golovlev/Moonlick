#include "PluginCatalog.h"

PluginCatalog::PluginCatalog() : juce::Thread ("Moonlick plugin scan")
{
    formatManager.addFormat (std::make_unique<juce::VST3PluginFormat>());
    folder = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
               #if JUCE_MAC
                .getChildFile ("Application Support")
               #endif
                .getChildFile ("Moonlick");
    // for the automated tests only: a private list, and a folder of test plugins instead of yours
    if (const auto d = juce::SystemStats::getEnvironmentVariable ("MOONLICK_DATA_DIR", {}); d.isNotEmpty()) folder = juce::File (d);
    searchPath = juce::SystemStats::getEnvironmentVariable ("MOONLICK_VST3_PATH", {});
    folder.createDirectory();
    cacheFile = folder.getChildFile ("plugins.xml");
    pedalFile = folder.getChildFile ("scanning.txt");   // names the plugin being scanned, in case it crashes us

    if (auto xml = juce::parseXML (cacheFile))
    {
        known.recreateFromXml (*xml);
        scannedOnce = true;
    }
}

PluginCatalog::~PluginCatalog() { stopThread (8000); }

void PluginCatalog::scanIfNeverScanned()
{
    if (! scannedOnce && ! isThreadRunning()) { fullRescan = false; startThread(); }
}

void PluginCatalog::rescan()
{
    if (isThreadRunning()) return;
    fullRescan = true;
    startThread();
}

void PluginCatalog::run()
{
    sendChangeMessage();
    for (auto* format : formatManager.getFormats())
    {
        // forget plugins that were uninstalled
        for (auto& d : known.getTypesForFormat (*format))
            if (! format->doesPluginStillExist (d)) known.removeType (d);

        const auto where = searchPath.isNotEmpty() ? juce::FileSearchPath (searchPath) : format->getDefaultLocationsToSearch();
        juce::PluginDirectoryScanner scanner (known, *format, where, true, pedalFile, false);
        juce::String name;
        while (! threadShouldExit())
        {
            { const juce::ScopedLock l (lock); scanningName = juce::File (scanner.getNextPluginFileThatWillBeScanned()).getFileNameWithoutExtension(); }
            sendChangeMessage();
            if (! scanner.scanNextFile (! fullRescan.load(), name)) break;
        }
    }
    { const juce::ScopedLock l (lock); scanningName = {}; }
    if (! threadShouldExit()) { scannedOnce = true; save(); }
    sendChangeMessage();
}

void PluginCatalog::save()
{
    if (auto xml = known.createXml()) xml->writeTo (cacheFile);
}

std::vector<PluginCatalog::Entry> PluginCatalog::instruments() const
{
    std::vector<Entry> out;
    for (auto& d : known.getTypes())
    {
        if (! d.isInstrument) continue;
        if (d.manufacturerName == "Moonlick" || d.name == "Moonlick") continue;   // not ourselves
        out.push_back ({ d.createIdentifierString(), d.name, d.manufacturerName, d.pluginFormatName });
    }
    std::sort (out.begin(), out.end(), [] (const Entry& a, const Entry& b) { return a.name.compareIgnoreCase (b.name) < 0; });
    return out;
}

std::optional<juce::PluginDescription> PluginCatalog::find (const juce::String& id) const
{
    const auto types = known.getTypes();
    for (auto& d : types)
        if (d.createIdentifierString() == id) return d;
    // the same plugin installed in another folder (or another computer): same format, name and plugin id
    for (auto& d : types)
        if (id.startsWith (d.pluginFormatName + "-" + d.name + "-") && id.endsWithIgnoreCase ("-" + juce::String::toHexString (d.uniqueId != 0 ? d.uniqueId : d.deprecatedUid)))
            return d;
    return std::nullopt;
}
