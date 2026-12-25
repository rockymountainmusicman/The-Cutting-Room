#pragma once
// Opening and saving. A song is always held as 32-bit float stereo at the file's own sample rate.
#include <juce_audio_formats/juce_audio_formats.h>
#include "Document.h"

namespace cuttingroom
{

namespace audiofiles
{
    struct Opened
    {
        juce::AudioBuffer<float> audio;
        double rate = 0.0;
        int bits = 0, channels = 0;
        bool isFloat = false;
        std::vector<Marker> markers;
        juce::String error;           // empty = fine
    };

    enum class Format { wav = 0, aiff, flac };
    struct SaveOptions { Format format = Format::wav; int bits = 24; };       // 16, 24, or 32 (float, WAV only)
    inline juce::String extension (Format f) { return f == Format::wav ? ".wav" : f == Format::aiff ? ".aiff" : ".flac"; }

    inline juce::AudioFormatManager& formats()
    {
        static juce::AudioFormatManager m;
        if (m.getNumKnownFormats() == 0) m.registerBasicFormats();            // on Windows and Mac this includes the system's MP3 reader
        return m;
    }
    inline juce::String openPattern() { return formats().getWildcardForAllFormats(); }

    // the format and depth to save this file in again; formats that can't be written become WAV
    inline SaveOptions optionsFor (const juce::File& f, int bits, bool isFloat)
    {
        SaveOptions o;
        if (f.hasFileExtension ("aif;aiff")) o.format = Format::aiff;
        else if (f.hasFileExtension ("flac")) o.format = Format::flac;
        const bool lossy = ! f.hasFileExtension ("wav;bwf;aif;aiff;flac");
        o.bits = lossy ? 24 : isFloat && o.format == Format::wav ? 32 : bits <= 16 ? 16 : 24;
        return o;
    }
    inline bool canSaveOver (const juce::File& f) { return f.hasFileExtension ("wav;bwf;aif;aiff;flac"); }

    inline std::vector<Marker> markersFrom (const juce::StringPairArray& v)
    {
        std::vector<Marker> m;
        for (int i = 0, n = v.getValue ("NumCuePoints", "0").getIntValue(); i < n; ++i)
        {
            const auto cue = "Cue" + juce::String (i);
            const auto id = v.getValue (cue + "Identifier", "");
            Marker k; k.at = v.getValue (cue + "Offset", "0").getLargeIntValue();
            for (int j = 0, c = v.getValue ("NumCueLabels", "0").getIntValue(); j < c; ++j)
                if (v.getValue ("CueLabel" + juce::String (j) + "Identifier", "-") == id) k.name = v.getValue ("CueLabel" + juce::String (j) + "Text", "");
            if (k.name.isEmpty()) k.name = "Marker " + juce::String (i + 1);
            m.push_back (k);
        }
        return m;
    }

    inline Opened open (const juce::File& f)
    {
        Opened o;
        if (! f.existsAsFile()) { o.error = "The file isn't there any more."; return o; }
        std::unique_ptr<juce::AudioFormatReader> r (formats().createReaderFor (f));
        if (r == nullptr) { o.error = "This isn't a sound file The Cutting Room can read."; return o; }
        if (r->lengthInSamples <= 0) { o.error = "The file has no sound in it."; return o; }
        if (r->lengthInSamples > 0x7ffffff0) { o.error = "The file is too long to open."; return o; }
        const int n = (int) r->lengthInSamples;
        o.rate = r->sampleRate; o.bits = (int) r->bitsPerSample; o.channels = (int) r->numChannels; o.isFloat = r->usesFloatingPointData;
        o.audio.setSize (2, n);
        if (! r->read (&o.audio, 0, n, 0, true, true)) { o.error = "Part of the file couldn't be read."; o.audio.setSize (0, 0); return o; }
        if (o.channels == 1) o.audio.copyFrom (1, 0, o.audio, 0, 0, n);
        o.markers = markersFrom (r->metadataValues);
        return o;
    }

    struct Saved { juce::String error; int overs = 0; };       // overs: samples past full scale that had to be held there

    // writes to a temporary file beside the target and swaps it in at the end, so a failed save never harms the old file
    inline Saved save (const Song& song, const juce::File& target, SaveOptions o)
    {
        Saved result;
        if (o.format != Format::wav && o.bits == 32) o.bits = 24;
        juce::WavAudioFormat wav; juce::AiffAudioFormat aiff; juce::FlacAudioFormat flac;
        juce::AudioFormat& format = o.format == Format::wav ? (juce::AudioFormat&) wav : o.format == Format::aiff ? (juce::AudioFormat&) aiff : flac;

        juce::TemporaryFile temp (target);
        {
            std::unique_ptr<juce::OutputStream> out = temp.getFile().createOutputStream();
            if (out == nullptr) { result.error = "The folder can't be written to."; return result; }
            auto options = juce::AudioFormatWriterOptions{}.withSampleRate (song.rate).withNumChannels (2).withBitsPerSample (o.bits)
                               .withSampleFormat (o.bits == 32 ? juce::AudioFormatWriterOptions::SampleFormat::floatingPoint : juce::AudioFormatWriterOptions::SampleFormat::integral);
            if (o.format == Format::wav && ! song.markers.empty())
            {
                std::unordered_map<juce::String, juce::String> meta;
                meta["NumCuePoints"] = juce::String ((int) song.markers.size());
                meta["NumCueLabels"] = juce::String ((int) song.markers.size());
                for (int i = 0; i < (int) song.markers.size(); ++i)
                {
                    const auto cue = "Cue" + juce::String (i), label = "CueLabel" + juce::String (i), at = juce::String (song.markers[(size_t) i].at);
                    meta[cue + "Identifier"] = juce::String (i + 1); meta[cue + "Order"] = at; meta[cue + "ChunkID"] = "1635017060";      // 'data'
                    meta[cue + "ChunkStart"] = "0"; meta[cue + "BlockStart"] = "0"; meta[cue + "Offset"] = at;
                    meta[label + "Identifier"] = juce::String (i + 1); meta[label + "Text"] = song.markers[(size_t) i].name;
                }
                options = options.withMetadataValues (meta);
            }
            auto writer = format.createWriterFor (out, options);
            if (writer == nullptr) { result.error = "This format can't hold " + juce::String (song.rate, 0) + " Hz at " + juce::String (o.bits) + " bits."; return result; }

            juce::AudioBuffer<float> b (2, 65536);
            juce::Random random;
            const float step = 1.0f / 32768.0f;
            for (juce::int64 at = 0; at < song.length; at += b.getNumSamples())
            {
                const int n = (int) juce::jmin ((juce::int64) b.getNumSamples(), song.length - at);
                song.read (at, n, b.getArrayOfWritePointers());
                if (o.bits != 32)
                    for (int c = 0; c < 2; ++c)
                    {
                        float* x = b.getWritePointer (c);
                        for (int i = 0; i < n; ++i)
                        {
                            if (std::abs (x[i]) > 1.0f) ++result.overs;
                            if (o.bits == 16) x[i] += (random.nextFloat() - random.nextFloat()) * step;          // triangular dither
                        }
                    }
                if (! writer->writeFromAudioSampleBuffer (b, 0, n)) { result.error = "Writing stopped partway. Is the disk full?"; return result; }
            }
            if (! writer->flush() && o.format == Format::wav) { result.error = "Writing couldn't be finished. Is the disk full?"; return result; }
        }
        if (! temp.overwriteTargetFileWithTemporary()) result.error = "The old file couldn't be replaced. Is it open in another program?";
        return result;
    }
}
}
