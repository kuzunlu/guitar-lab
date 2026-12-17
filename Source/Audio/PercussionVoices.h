#pragma once

#include "Midi/Polyrhythm.h"

#include <array>
#include <cstdint>

namespace gl
{
    // The Polyrhythm tab's sounds: short percussive hits made from sine waves and noise (no samples).
    // Audio thread: trigger() and render() never allocate.
    class PercussionVoices
    {
    public:
        void prepare (double sampleRate) { sr = sampleRate; for (auto& v : voices) v.length = 0; }

        // Starts a hit; the pitched sounds follow `note`. gain 0..1.
        void trigger (PolySound sound, int note, float gain);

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
    };
}
