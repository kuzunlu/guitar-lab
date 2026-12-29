#include "Audio/PercussionVoices.h"
#include "SoundData.h"

#include <algorithm>
#include <cmath>

namespace gl
{
    namespace
    {
        constexpr double twoPi = 6.283185307179586;
        constexpr double fadeSeconds = 0.006;   // the end of every hit

        double lengthOf (PolySound s)
        {
            switch (s)
            {
                case PolySound::Bell:  return 1.6;
                case PolySound::Beep:  return 0.5;
                case PolySound::Kick:  return 0.5;
                case PolySound::Snare: return 0.3;
                case PolySound::HighTom: return 0.6;
                case PolySound::MidTom:  return 0.75;
                case PolySound::LowTom:  return 0.9;
                default:               return 0.15;
            }
        }

        // A recording inside the app (16 bit, one channel, 44.1 kHz) at the sample rate it plays at.
        std::vector<float> recording (const char* wav, int bytes, double sr)
        {
            constexpr int header = 44;
            const int count = (bytes - header) / 2;
            auto sample = [&] (int i)
            {
                if (i < 0 || i >= count) return 0.0;
                const auto* b = reinterpret_cast<const unsigned char*> (wav) + header + 2 * i;
                return (double) (int16_t) (b[0] | (b[1] << 8)) / 32768.0;
            };
            std::vector<float> out ((size_t) (count * sr / 44100.0));
            for (size_t i = 0; i < out.size(); ++i)
            {
                // A smooth curve through the 4 samples around it.
                const double at = (double) i * 44100.0 / sr;
                const int k = (int) at;
                const double x = at - k, a = sample (k - 1), b = sample (k), c = sample (k + 1), d = sample (k + 2);
                out[i] = (float) (b + 0.5 * x * (c - a + x * (2.0 * a - 5.0 * b + 4.0 * c - d + x * (3.0 * (b - c) + d - a))));
            }
            return out;
        }
    }

    void PercussionVoices::prepare (double sampleRate)
    {
        sr = sampleRate;
        for (auto& v : voices) v.length = 0;
        if (cymbalRate == sr) return;
        crash = recording (SoundData::crash_wav, SoundData::crash_wavSize, sr);
        china = recording (SoundData::china_wav, SoundData::china_wavSize, sr);
        cymbalRate = sr;
    }

    void PercussionVoices::trigger (PolySound sound, int note, float gain)
    {
        // One drum has one skin: a new hit ends the hits before it on the same drum (the same sound and pitch). Else fast
        // hits ring on top of each other, and every one comes out different. Hits at the same moment stay together.
        const double freq = 440.0 * std::pow (2.0, (note - 69) / 12.0);
        for (auto& old : voices)
            if (old.length > 0 && old.pos > 0 && old.sound == sound && (old.freq == freq || ! polySoundHasPitch (sound)))
                old.length = std::min (old.length, old.pos + (int) (fadeSeconds * sr));

        // A free voice, else the oldest one (round robin).
        int chosen = -1;
        for (int i = 0; i < (int) voices.size() && chosen < 0; ++i)
            if (voices[(size_t) ((nextVoice + i) % (int) voices.size())].length == 0)
                chosen = (nextVoice + i) % (int) voices.size();
        if (chosen < 0) chosen = nextVoice;
        nextVoice = (chosen + 1) % (int) voices.size();

        auto& v = voices[(size_t) chosen];
        v.sound = sound;
        v.freq = freq;
        v.phase = 0.0;
        v.pos = 0;
        v.length = sound == PolySound::Crash ? (int) crash.size() : sound == PolySound::China ? (int) china.size() : (int) (lengthOf (sound) * sr);
        v.gain = gain;
        v.last = 0.0f;
    }

    void PercussionVoices::stop()
    {
        for (auto& v : voices) v.length = std::min (v.length, v.pos + (int) (fadeSeconds * sr));   // called again = no longer
    }

    float PercussionVoices::next (Voice& v)
    {
        const double t = v.pos / sr;
        const double f = v.freq;
        auto noise = [&v]
        {
            v.noise = v.noise * 1664525u + 1013904223u;
            return (float) ((v.noise >> 8) * (1.0 / 8388608.0) - 1.0);
        };
        const double attack = std::min (1.0, t / 0.001);   // 1 ms: no click from a hard start
        // The last 6 ms fade to silence: a sound cut off while still ringing (a kick at ~4%, a bell at ~17%) clicks,
        // and many hits close together then crackle.
        const double release = std::min (1.0, (v.length - v.pos) / (fadeSeconds * sr));
        double s = 0.0;
        switch (v.sound)
        {
            case PolySound::Wood:
                s = (std::sin (twoPi * f * t) * 0.75 + std::sin (twoPi * f * 2.71 * t) * 0.35 * std::exp (-t / 0.006))
                  * std::exp (-t / 0.028);
                break;
            case PolySound::Clave:
                s = std::sin (twoPi * f * 2.0 * t) * std::exp (-t / 0.02);
                break;
            case PolySound::Click:
            {
                const double e = std::max (0.0, 1.0 - t / 0.03);
                s = std::sin (twoPi * f * 2.0 * t) * e * e;
                break;
            }
            case PolySound::Bell:
                s = std::sin (twoPi * f * t) * 0.6 * std::exp (-t / 0.9)
                  + std::sin (twoPi * f * 2.0 * t) * 0.3 * std::exp (-t / 0.6)
                  + std::sin (twoPi * f * 2.76 * t) * 0.25 * std::exp (-t / 0.35)
                  + std::sin (twoPi * f * 5.4 * t) * 0.12 * std::exp (-t / 0.18);
                break;
            case PolySound::Beep:
                s = std::sin (twoPi * f * t) * std::min (1.0, t / 0.005) * std::exp (-t / 0.12);
                break;
            case PolySound::Kick:
                // The pitch falls fast from ~170 Hz to 50 Hz.
                v.phase += twoPi * (50.0 + 120.0 * std::exp (-t / 0.03)) / sr;
                s = std::sin (v.phase) * 1.3 * std::exp (-t / 0.14);
                break;
            case PolySound::Snare:
                s = noise() * 0.55 * std::exp (-t / 0.06) + std::sin (twoPi * 185.0 * t) * 0.5 * std::exp (-t / 0.04);
                break;
            case PolySound::HiHat:
            {
                const float n = noise();
                s = (n - v.last) * 0.4 * std::exp (-t / 0.022);   // the difference keeps only the high part
                v.last = n;
                break;
            }
            case PolySound::HighTom:
            case PolySound::MidTom:
            case PolySound::LowTom:
            {
                // Like the kick, but higher and longer: the pitch falls a little, plus the tap of the stick.
                const double base = v.sound == PolySound::HighTom ? 175.0 : v.sound == PolySound::MidTom ? 125.0 : 85.0;
                v.phase += twoPi * base * (1.0 + 0.6 * std::exp (-t / 0.035)) / sr;
                s = std::sin (v.phase) * 1.1 * std::exp (-t * base / 24.0) + noise() * 0.25 * std::exp (-t / 0.008);
                break;
            }
            case PolySound::Crash:
                s = 0.844 * crash[(size_t) v.pos];
                break;
            case PolySound::China:
                s = 0.921 * china[(size_t) v.pos];
                break;
            default: break;
        }
        if (++v.pos >= v.length) v.length = 0;
        return (float) (s * attack * release) * v.gain;
    }

    void PercussionVoices::render (float* out, int numSamples)
    {
        for (auto& v : voices)
            if (v.length > 0)
                for (int i = 0; i < numSamples && v.length > 0; ++i)
                    out[i] += next (v) * 0.35f;
    }
}
