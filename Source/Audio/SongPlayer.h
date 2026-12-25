#pragma once

#include "Tracking/SongChords.h"

#include <juce_audio_utils/juce_audio_utils.h>

#include <atomic>
#include <memory>
#include <thread>

namespace gl
{
    // Plays a song file (read from disk while it plays) and finds its chords on a thread of its own (Song Chords tab).
    // Everything but prepare() and render() belongs to the message thread.
    class SongPlayer
    {
    public:
        SongPlayer();
        ~SongPlayer();

        static juce::String fileTypes()  { return "*.wav;*.mp3;*.flac;*.ogg;*.aif;*.aiff"; }
        static constexpr double kMaxSeconds = 20.0 * 60.0;

        // Opens a file to play; "" = fine, else what is wrong. The file that was open is closed.
        juce::String open (const juce::File& file);
        void close();
        bool isOpen() const { return source != nullptr; }
        juce::File file() const { return current; }

        void play (bool on);
        bool isPlaying() const { return transport.isPlaying(); }
        double position() const { return transport.getCurrentPosition(); }     // seconds
        void setPosition (double seconds) { transport.setPosition (std::max (0.0, seconds)); }
        void setVolume (float v) { transport.setGain (v); }

        void prepare (double sampleRate, int maxBlock);
        void render (juce::AudioBuffer<float>& out);                           // audio thread: adds the song

        // Reads the whole file: its loudness picture, and with `chords` also the chords. One job at a time; a new one
        // stops the one before.
        struct Job
        {
            juce::File file;
            bool chords = false;
            std::atomic<float> progress { 0.0f };
            std::atomic<bool> cancel { false }, done { false };
            // Read these only after done.
            SongAnalysis result;
            std::vector<float> peaks;        // the loudest sample of every 1 / kPeaksPerSecond s
            juce::String error;
            std::thread worker;
            ~Job() { cancel = true; if (worker.joinable()) worker.join(); }
        };
        static constexpr int kPeaksPerSecond = 50;
        void startJob (const juce::File& file, bool chords, const SongOptions& options);
        void cancelJob() { if (job != nullptr) job->cancel = true; }
        std::unique_ptr<Job> job;            // null = none; the one who reads the result takes it away

    private:
        static void work (Job& job, SongOptions options);
        static std::unique_ptr<juce::AudioFormatReader> readerFor (const juce::File& file);

        juce::TimeSliceThread disk { "Guitar Lab song" };
        std::unique_ptr<juce::AudioFormatReaderSource> source;
        juce::AudioTransportSource transport;
        juce::AudioBuffer<float> mix;
        juce::File current;
    };
}
