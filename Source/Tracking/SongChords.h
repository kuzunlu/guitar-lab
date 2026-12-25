#pragma once

#include "Theory/Chord.h"

#include <array>
#include <functional>
#include <string>
#include <vector>

namespace gl
{
    // The chords of a recording (a song file), with their real times. Offline: it reads the whole recording, so it has
    // nothing to do with the live tracker and adds no delay to it.

    // One stretch of the song with the same chord. An empty name = no chord (silence, only drums).
    struct SongChord
    {
        double start = 0.0, end = 0.0;        // seconds
        std::string name;                     // "Am7", "C/E", "G5"
        float sure = 0.0f;                    // 0..1: how clearly it won against the other chords
        std::vector<std::string> others;      // the next best names, best first
    };

    struct SongAnalysis
    {
        double seconds = 0.0;                 // length of the recording
        double tuningCents = 0.0;             // how far the recording is from A = 440 Hz (-50..50)
        std::vector<double> beats;            // where every beat is, in seconds
        double bpm = 0.0;                     // the usual tempo (from the middle beat distance)
        int beatsPerBar = 4;
        int firstDownbeat = 0;                // index in beats of the first "1"
        Key key;
        std::vector<SongChord> chords;        // one after another, without gaps
    };

    struct SongOptions
    {
        double bpm = 0.0;                     // > 0: the tempo is about this (else it is found)
        int beatsPerBar = 0;                  // > 0: this many beats a bar (else 3 or 4 is found)
    };

    // mono = the whole recording. progress gets 0..1 and stops the work (an empty result) when it returns false.
    SongAnalysis analyseSong (const float* mono, size_t numSamples, double sampleRate, const SongOptions& options = {},
                              const std::function<bool (float)>& progress = {});
}
