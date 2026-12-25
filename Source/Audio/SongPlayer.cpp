#include "Audio/SongPlayer.h"

namespace gl
{
    SongPlayer::SongPlayer() { disk.startThread(); }

    SongPlayer::~SongPlayer()
    {
        job = nullptr;
        close();
        disk.stopThread (2000);
    }

    std::unique_ptr<juce::AudioFormatReader> SongPlayer::readerFor (const juce::File& file)
    {
        // JUCE's own readers only. Not registerBasicFormats(): that adds the Windows Media one, whose DLL is missing on
        // some Windows editions.
        juce::AudioFormatManager formats;
        formats.registerFormat (new juce::WavAudioFormat(), true);
        formats.registerFormat (new juce::AiffAudioFormat(), false);
        formats.registerFormat (new juce::FlacAudioFormat(), false);
        formats.registerFormat (new juce::OggVorbisAudioFormat(), false);
        formats.registerFormat (new juce::MP3AudioFormat(), false);
        return std::unique_ptr<juce::AudioFormatReader> (formats.createReaderFor (file));
    }

    juce::String SongPlayer::open (const juce::File& file)
    {
        close();
        if (! file.existsAsFile()) return "The song file was not found: " + file.getFileName();
        auto reader = readerFor (file);
        if (reader == nullptr || reader->sampleRate <= 0.0 || reader->lengthInSamples <= 0)
            return file.getFileName() + " could not be read. Use a WAV, MP3, FLAC, OGG or AIFF file.";
        if ((double) reader->lengthInSamples / reader->sampleRate > kMaxSeconds)
            return file.getFileName() + " is too long: at most 20 minutes.";
        const double rate = reader->sampleRate;
        const int channels = juce::jlimit (1, 2, (int) reader->numChannels);
        source = std::make_unique<juce::AudioFormatReaderSource> (reader.release(), true);
        transport.setSource (source.get(), 65536, &disk, rate, channels);
        current = file;
        return {};
    }

    void SongPlayer::close()
    {
        transport.setSource (nullptr);
        source = nullptr;
        current = juce::File();
    }

    void SongPlayer::play (bool on)
    {
        if (on == transport.isPlaying() || (on && ! isOpen())) return;
        if (! on) { transport.stop(); return; }
        if (transport.getCurrentPosition() >= transport.getLengthInSeconds() - 0.05) transport.setPosition (0.0);
        transport.start();
    }

    void SongPlayer::prepare (double sampleRate, int maxBlock)
    {
        mix.setSize (2, maxBlock);
        transport.prepareToPlay (maxBlock, sampleRate);
    }

    void SongPlayer::render (juce::AudioBuffer<float>& out)
    {
        const int n = std::min (out.getNumSamples(), mix.getNumSamples());
        if (n <= 0) return;
        transport.getNextAudioBlock (juce::AudioSourceChannelInfo (&mix, 0, n));     // silence when it does not play
        for (int ch = 0; ch < out.getNumChannels(); ++ch)
        {
            if (out.getNumChannels() == 1)
                for (int c = 0; c < 2; ++c) out.addFrom (0, 0, mix, c, 0, n, 0.5f);
            else if (ch < 2)
                out.addFrom (ch, 0, mix, ch, 0, n);
        }
    }

    void SongPlayer::startJob (const juce::File& file, bool chords, const SongOptions& options)
    {
        job = nullptr;        // stops the one before
        job = std::make_unique<Job>();
        job->file = file;
        job->chords = chords;
        auto* j = job.get();
        j->worker = std::thread ([j, options] { work (*j, options); j->done = true; });
    }

    void SongPlayer::work (Job& job, SongOptions options)
    {
        try
        {
            const auto reader = readerFor (job.file);
            if (reader == nullptr) { job.error = "The file could not be read."; return; }
            const double rate = reader->sampleRate;
            const auto total = std::min (reader->lengthInSamples, (juce::int64) (kMaxSeconds * rate));
            const int channels = juce::jlimit (1, 2, (int) reader->numChannels);
            constexpr int block = 65536;
            juce::AudioBuffer<float> buffer (2, block);
            std::vector<float> mono;
            if (job.chords) mono.reserve ((size_t) total);
            job.peaks.assign ((size_t) ((double) total / rate * kPeaksPerSecond) + 1, 0.0f);
            const float reading = job.chords ? 0.25f : 1.0f;
            for (juce::int64 at = 0; at < total; at += block)
            {
                if (job.cancel.load()) return;
                const int n = (int) std::min ((juce::int64) block, total - at);
                buffer.clear();
                reader->read (&buffer, 0, n, at, true, channels > 1);
                for (int i = 0; i < n; ++i)
                {
                    const float v = channels > 1 ? 0.5f * (buffer.getSample (0, i) + buffer.getSample (1, i)) : buffer.getSample (0, i);
                    if (job.chords) mono.push_back (v);
                    auto& peak = job.peaks[std::min (job.peaks.size() - 1, (size_t) ((double) (at + i) / rate * kPeaksPerSecond))];
                    peak = std::max (peak, std::abs (v));
                }
                job.progress = reading * (float) (at + n) / (float) total;
            }
            if (! job.chords) return;
            job.result = analyseSong (mono.data(), mono.size(), rate, options, [&job, reading] (float p)
            {
                job.progress = reading + (1.0f - reading) * p;
                return ! job.cancel.load();
            });
            if (job.result.beats.empty() && ! job.cancel.load()) job.error = "This recording is too short to find chords in.";
        }
        catch (const std::bad_alloc&) { job.error = "Not enough memory for this song."; }
    }
}
