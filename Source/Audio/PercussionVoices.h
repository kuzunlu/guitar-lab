#pragma once

#include "Midi/Polyrhythm.h"

#include <array>
#include <cstdint>
#include <vector>

namespace gl
{
    // The Polyrhythm tab's sounds: short percussive hits made from sine waves and noise, and two recordings (crash and china).
    // Audio thread: trigger() and render() never allocate.
    class PercussionVoices
    {
    public:
        void prepare (double sampleRate);   // not on the audio thread: it brings the recordings to this sample rate

        // Starts a hit; the pitched sounds follow `note`. gain 0..1.
        void trigger (PolySound sound, int note, float gain);

        // Playback stopped: every sounding hit ends now (a 6 ms fade, so it does not click).
        void stop();

        // Adds the sounding hits into out (mono).
        void render (float* out, int numSamples);

    private:
        struct Voice
        {
            PolySound sound = PolySound::Wood;
            double freq = 440.0, phase = 0.0;
            int pos = 0, length = 0;       // length 0 = free
            float gain = 0.0f, last = 0.0f;
            uint32_t noise = 22222u;
        };
        float next (Voice& v);

        std::array<Voice, 48> voices {};
        int nextVoice = 0;
        double sr = 44100.0;
        std::vector<float> crash, china;   // the recordings (Samples/, see LICENSE.txt there)
        double cymbalRate = 0.0;
    };
}
