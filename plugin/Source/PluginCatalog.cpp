#include "PluginCatalog.h"

namespace
{
// MoonlickScanner ships inside the plugin (next to it, or in the bundle's Resources folder).
juce::File findScannerHelper()
{
   #if JUCE_WINDOWS
    const juce::String name ("MoonlickScanner.exe");
   #else
    const juce::String name ("MoonlickScanner");
   #endif
    const auto me = juce::File::getSpecialLocation (juce::File::currentExecutableFile);   // the plugin binary itself
    for (auto f : { me.getParentDirectory().getChildFile (name),
                    me.getParentDirectory().getParentDirectory().getChildFile ("Resources").getChildFile (name) })
        if (f.existsAsFile()) return f;
    return {};
}

// Looks inside each plugin file in a separate process. Plugins that crash, hang or leave threads and windows
// behind when they are unloaded can then never take the DAW down; such a plugin is skipped from then on.
struct OutOfProcessScanner : juce::KnownPluginList::CustomScanner
{
    OutOfProcessScanner (juce::File helperExe, juce::File work) : helper (std::move (helperExe)), folder (std::move (work)) {}

    bool findPluginTypesFor (juce::AudioPluginFormat& format, juce::OwnedArray<juce::PluginDescription>& result,
                             const juce::String& file) override
    {
        const auto out = folder.getNonexistentChildFile ("scan-result", ".xml");
        juce::ChildProcess child;
        if (! child.start (juce::StringArray { helper.getFullPathName(), format.getName(), file, out.getFullPathName() }, 0))
            return true;   // the helper won't start: leave this file out of the list rather than risk the DAW
        const auto deadline = juce::Time::getMillisecondCounter() + 60000;   // first-run licence checks can be slow
        while (child.isRunning())
        {
            if (shouldExit()) { child.kill(); out.deleteFile(); return true; }
            if (juce::Time::getMillisecondCounter() > deadline) { child.kill(); out.deleteFile(); return false; }   // hung
            juce::Thread::sleep (15);
        }
        const auto code = child.getExitCode();
        auto xml = juce::parseXML (out);
        out.deleteFile();
        if (code != 0 || xml == nullptr) return false;   // it crashed: skip it from now on
        for (auto* e : xml->getChildIterator())
        {
            juce::PluginDescription d;
            if (d.loadFromXml (*e)) result.add (new juce::PluginDescription (d));
        }
        return true;
    }

    juce::File helper, folder;
};
}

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

    if (auto helper = findScannerHelper(); helper.existsAsFile())
        known.setCustomScanner (std::make_unique<OutOfProcessScanner> (helper, folder));

    if (auto xml = juce::parseXML (cacheFile))
    {
        known.recreateFromXml (*xml);
        scannedOnce = true;
    }
}

PluginCatalog::~PluginCatalog() { stopThread (8000); }

void PluginCatalog::lookForNew()
{
    if (checked || isThreadRunning()) return;
    checked = true; retryFailed = false; busy = true;
    startThread();
}

void PluginCatalog::rescan()
{
    if (isThreadRunning()) return;
    checked = true; retryFailed = true; busy = true;
    startThread();
}

void PluginCatalog::run()
{
    busy = true;
    sendChangeMessage();
    if (retryFailed.exchange (false)) known.clearBlacklistedFiles();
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
            if (! scanner.scanNextFile (true, name)) break;   // files already in the list (and unchanged) aren't opened again
        }
    }
    { const juce::ScopedLock l (lock); scanningName = {}; }
    if (! threadShouldExit()) { scannedOnce = true; save(); }
    busy = false;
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
