// MoonlickScanner: looks inside one plugin file in its own process and writes what it finds to an XML file.
// Moonlick runs it once per plugin while it builds the list of your instruments, so a plugin that crashes
// while being looked at takes down only this little program, never your DAW.
// usage: MoonlickScanner <format name> <plugin file> <output xml>
#include <juce_audio_processors/juce_audio_processors.h>

static int scan (const juce::StringArray& args)
{
    if (args.size() < 3) return 2;
    juce::ScopedJuceInitialiser_GUI init;   // some plugins need a message thread while they are opened
    juce::AudioPluginFormatManager formats;
    formats.addFormat (std::make_unique<juce::VST3PluginFormat>());
    juce::OwnedArray<juce::PluginDescription> found;
    for (auto* f : formats.getFormats())
        if (f->getName() == args[0]) f->findAllTypesForFile (found, args[1]);
    juce::XmlElement xml ("PLUGINS");
    for (auto* d : found) xml.addChildElement (d->createXml().release());
    return xml.writeTo (juce::File (args[2])) ? 0 : 1;
}

#if JUCE_WINDOWS
int wmain (int argc, wchar_t** argv)   // wide arguments, so paths with any characters arrive intact
{
    juce::StringArray args;
    for (int i = 1; i < argc; ++i) args.add (juce::String (argv[i]));
    return scan (args);
}
#else
int main (int argc, char** argv)
{
    juce::StringArray args;
    for (int i = 1; i < argc; ++i) args.add (juce::String::fromUTF8 (argv[i]));
    return scan (args);
}
#endif
