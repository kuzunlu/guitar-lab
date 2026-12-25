#include "Tracking/SongChords.h"
#include "Tracking/Spectrum.h"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace gl
{
    namespace
    {
        constexpr double kPi = 3.14159265358979323846;
        // The pitch grid: 3 bins per half step from MIDI 24 (C1) to 107.
        constexpr int kLowNote = 24, kNotes = 84, kPerNote = 3, kBins = kNotes * kPerNote;
        using PitchBins = std::array<float, kBins>;
        using NoteRow = std::array<float, kNotes>;

        // ---- Audio at a lower rate (about 11 kHz): everything a chord needs is below 4 kHz ----
        std::vector<float> decimate (const float* in, size_t n, int factor)
        {
            if (factor <= 1) return { in, in + n };
            const int half = 12 * factor;
            std::vector<float> fir ((size_t) (2 * half + 1));
            double sum = 0.0;
            for (int i = -half; i <= half; ++i)
            {
                const double x = 0.9 * i / factor;
                const double s = i == 0 ? 1.0 : std::sin (kPi * x) / (kPi * x);
                const double w = 0.5 + 0.5 * std::cos (kPi * i / (half + 1));
                fir[(size_t) (i + half)] = (float) (s * w);
                sum += s * w;
            }
            for (auto& f : fir) f = (float) (f / sum);

            std::vector<float> out (n / (size_t) factor);
            for (size_t o = 0; o < out.size(); ++o)
            {
                const long long mid = (long long) (o * (size_t) factor);
                const long long a = std::max (0LL, mid - half), b = std::min ((long long) n - 1, mid + half);
                float v = 0.0f;
                for (long long i = a; i <= b; ++i) v += in[i] * fir[(size_t) (i - mid + half)];
                out[o] = v;
            }
            return out;
        }

        // ---- Beats ----
        struct Pulse { std::vector<float> onset; double frameSeconds = 0.0; };

        // How much new sound starts at every moment (louder bins only, in a log scale).
        Pulse onsets (const std::vector<float>& x, double rate)
        {
            constexpr int size = 1024, hop = 128;
            Spectrum sp;
            sp.prepare (size);
            constexpr int bands = 40;
            const double lowHz = 40.0, highHz = std::min (5000.0, rate * 0.48);
            std::vector<int> edge ((size_t) bands + 1);
            for (int b = 0; b <= bands; ++b)
                edge[(size_t) b] = std::clamp ((int) std::round (lowHz * std::pow (highHz / lowHz, (double) b / bands) * size / rate), 1, size / 2 - 1);

            Pulse p;
            p.frameSeconds = hop / rate;
            std::vector<float> buf (size, 0.0f), now (bands), before (bands, 0.0f), before2 (bands, 0.0f);
            const size_t frames = x.size() / hop;
            p.onset.assign (frames, 0.0f);
            for (size_t f = 0; f < frames; ++f)
            {
                const long long start = (long long) (f * hop) - size / 2;     // the window's middle is the frame's time
                for (int i = 0; i < size; ++i)
                {
                    const long long at = start + i;
                    buf[(size_t) i] = at >= 0 && at < (long long) x.size() ? x[(size_t) at] : 0.0f;
                }
                sp.compute (buf.data());
                float flux = 0.0f;
                for (int b = 0; b < bands; ++b)
                {
                    float e = 0.0f;
                    const int hi = std::max (edge[(size_t) b] + 1, edge[(size_t) b + 1]);
                    for (int i = edge[(size_t) b]; i < hi; ++i) e += sp.magnitudes()[(size_t) i];
                    now[(size_t) b] = std::log1p (20.0f * e / (float) (hi - edge[(size_t) b]));
                    flux += std::max (0.0f, now[(size_t) b] - before2[(size_t) b]);
                }
                before2 = before;
                before = now;
                p.onset[f] = f < 2 ? 0.0f : flux;
            }
            // Minus what is usual around it, so loud parts do not win over quiet ones.
            const int around = (int) std::round (0.5 / p.frameSeconds);
            std::vector<double> sum (frames + 1, 0.0), sq (frames + 1, 0.0);
            for (size_t f = 0; f < frames; ++f) { sum[f + 1] = sum[f] + p.onset[f]; sq[f + 1] = sq[f] + p.onset[f] * p.onset[f]; }
            auto local = p.onset;
            const double all = frames > 0 ? std::sqrt (sq[frames] / (double) frames) : 0.0;
            for (size_t f = 0; f < frames; ++f)
            {
                const size_t a = f > (size_t) around ? f - (size_t) around : 0, b = std::min (frames, f + (size_t) around + 1);
                const double mean = (sum[b] - sum[a]) / (double) (b - a);
                const double dev = std::sqrt (std::max (0.0, (sq[b] - sq[a]) / (double) (b - a) - mean * mean));
                local[f] = (float) std::max (0.0, (p.onset[f] - mean) / (dev + 0.2 * all + 1.0e-6));
            }
            p.onset = std::move (local);
            return p;
        }

        // The distance between beats in frames: where the onsets repeat best, tempos near 122 BPM preferred.
        double beatPeriod (const Pulse& p, double wantedBpm)
        {
            const int n = (int) p.onset.size();
            const int maxLag = std::min (n / 2, (int) std::round (60.0 / 30.0 / p.frameSeconds) * 2);
            if (maxLag < 8) return 0.5 / p.frameSeconds;
            std::vector<double> ac ((size_t) maxLag + 1, 0.0);
            for (int lag = 1; lag <= maxLag; ++lag)
            {
                double s = 0.0;
                for (int i = lag; i < n; ++i) s += (double) p.onset[(size_t) i] * p.onset[(size_t) (i - lag)];
                ac[(size_t) lag] = s / (n - lag);
            }
            auto at = [&] (double lag)
            {
                // The best place close by: played beats are not perfectly even.
                const int spread = std::max (1, (int) std::round (lag * 0.02));
                double best = 0.0;
                for (int i = (int) std::round (lag) - spread; i <= (int) std::round (lag) + spread; ++i)
                    if (i > 0 && i <= maxLag) best = std::max (best, ac[(size_t) i]);
                return best;
            };
            const double centre = wantedBpm > 0.0 ? wantedBpm : 122.0, width = wantedBpm > 0.0 ? 0.12 : 0.9;
            double best = -1.0, period = 0.5 / p.frameSeconds;
            for (double bpm = 40.0; bpm <= 240.0; bpm *= 1.005)
            {
                const double lag = 60.0 / bpm / p.frameSeconds;
                const double o = std::log2 (bpm / centre) / width;
                const double score = (at (lag) + 0.5 * at (lag * 2.0) + 0.25 * at (lag * 4.0) + 0.25 * at (lag * 3.0)) * std::exp (-0.5 * o * o);
                if (score > best) { best = score; period = lag; }
            }
            return period;
        }

        // Beats that sit on onsets and keep an even distance (dynamic programming over the whole song).
        std::vector<double> findBeats (const Pulse& p, double period)
        {
            const int n = (int) p.onset.size();
            if (n < 4) return {};
            // A little wider than one frame: an onset just beside the beat still counts.
            std::vector<double> on ((size_t) n);
            const double sigma = std::max (1.0, period / 32.0);
            const int reach = (int) std::ceil (sigma * 3.0);
            for (int i = 0; i < n; ++i)
                for (int d = -reach; d <= reach; ++d)
                    if (i + d >= 0 && i + d < n) on[(size_t) i] += p.onset[(size_t) (i + d)] * std::exp (-0.5 * d * d / (sigma * sigma));
            const double mean = std::sqrt (std::inner_product (on.begin(), on.end(), on.begin(), 0.0) / n) + 1.0e-9;
            for (auto& v : on) v /= mean;

            constexpr double tight = 250.0;
            std::vector<double> score (on);
            std::vector<int> from ((size_t) n, -1);
            const int nearLag = std::max (1, (int) std::round (period * 0.5)), farLag = (int) std::round (period * 2.0);
            std::vector<double> cost ((size_t) farLag + 1, 0.0);
            for (int lag = nearLag; lag <= farLag; ++lag) { const double l = std::log (lag / period); cost[(size_t) lag] = tight * l * l; }
            for (int i = 0; i < n; ++i)
            {
                double best = 0.0;
                for (int lag = nearLag; lag <= std::min (farLag, i); ++lag)
                    if (const double s = score[(size_t) (i - lag)] - cost[(size_t) lag]; s > best) { best = s; from[(size_t) i] = i - lag; }
                score[(size_t) i] += best;
            }
            int last = n - 1;
            for (int i = std::max (0, n - (int) std::round (period * 1.2)); i < n; ++i) if (score[(size_t) i] > score[(size_t) last]) last = i;
            std::vector<double> beats;
            for (int i = last; i >= 0; i = from[(size_t) i]) beats.push_back (i * p.frameSeconds);
            std::reverse (beats.begin(), beats.end());

            // Back to the very start in even steps (an intro without onsets).
            const double step = period * p.frameSeconds;
            while (! beats.empty() && beats.front() - step >= 0.0) beats.insert (beats.begin(), beats.front() - step);
            return beats;
        }

        // ---- Notes ----
        // How far the recording is from A = 440, from the strong peaks.
        double findTuning (const std::vector<std::vector<float>>& mags, double binHz)
        {
            double re = 0.0, im = 0.0;
            for (size_t f = 0; f < mags.size(); f += 4)
            {
                const auto& m = mags[f];
                const float top = *std::max_element (m.begin(), m.end());
                for (int i = std::max (2, (int) (150.0 / binHz)); i < std::min ((int) m.size() - 1, (int) (2000.0 / binHz)); ++i)
                {
                    const float a = m[(size_t) i - 1], b = m[(size_t) i], c = m[(size_t) i + 1];
                    if (b < top * 0.05f || b < a || b <= c) continue;
                    const double la = std::log (a + 1e-9), lb = std::log (b + 1e-9), lc = std::log (c + 1e-9);
                    const double d = la - 2 * lb + lc, off = std::abs (d) > 1e-9 ? std::clamp (0.5 * (la - lc) / d, -0.5, 0.5) : 0.0;
                    const double midi = 69.0 + 12.0 * std::log2 ((i + off) * binHz / 440.0);
                    re += b * std::cos (2.0 * kPi * midi);
                    im += b * std::sin (2.0 * kPi * midi);
                }
            }
            return re == 0.0 && im == 0.0 ? 0.0 : std::atan2 (im, re) / (2.0 * kPi) * 100.0;
        }

        // The spectrum on the pitch grid, freed from the general colour of the sound (each bin against the bins around it).
        struct PitchMap
        {
            struct Part { int bin; float weight; };
            std::array<std::vector<Part>, kBins> parts;

            void prepare (int fftBins, double binHz, double cents)
            {
                for (int k = 0; k < kBins; ++k)
                {
                    auto hzAt = [&] (double at) { return 440.0 * std::pow (2.0, (kLowNote + (at - 1.0) / kPerNote - 69.0 + cents / 100.0) / 12.0); };
                    const double lo = hzAt (k - 1.0), mid = hzAt (k), hi = hzAt (k + 1.0);
                    parts[(size_t) k].clear();
                    float sum = 0.0f;
                    const double wide = std::max (binHz, 0.0);
                    for (int i = std::max (1, (int) std::floor ((lo - wide) / binHz)); i <= std::min (fftBins - 1, (int) std::ceil ((hi + wide) / binHz)); ++i)
                    {
                        const double hz = i * binHz;
                        const double side = hz < mid ? std::max (mid - lo, wide) : std::max (hi - mid, wide);
                        const float w = (float) std::max (0.0, 1.0 - std::abs (hz - mid) / side);
                        if (w > 0.0f) { parts[(size_t) k].push_back ({ i, w }); sum += w; }
                    }
                    for (auto& p : parts[(size_t) k]) p.weight /= sum;
                }
            }

            PitchBins of (const std::vector<float>& mags) const
            {
                PitchBins raw {}, out {};
                for (int k = 0; k < kBins; ++k)
                    for (auto& p : parts[(size_t) k]) raw[(size_t) k] += mags[(size_t) p.bin] * p.weight;
                constexpr int around = 9 * kPerNote;
                std::array<double, kBins + 1> sum {}, sq {};
                for (int k = 0; k < kBins; ++k) { sum[(size_t) k + 1] = sum[(size_t) k] + raw[(size_t) k]; sq[(size_t) k + 1] = sq[(size_t) k] + raw[(size_t) k] * raw[(size_t) k]; }
                const double all = std::sqrt (sq[kBins] / kBins) + 1.0e-9;
                for (int k = 0; k < kBins; ++k)
                {
                    const int a = std::max (0, k - around), b = std::min (kBins, k + around + 1);
                    const double mean = (sum[(size_t) b] - sum[(size_t) a]) / (b - a);
                    const double dev = std::sqrt (std::max (0.0, (sq[(size_t) b] - sq[(size_t) a]) / (b - a) - mean * mean));
                    out[(size_t) k] = (float) std::max (0.0, (raw[(size_t) k] - mean) / (dev + 0.05 * all));
                }
                return out;
            }
        };

        // Which notes make this spectrum: every note is a stack of overtones, and the stacks must add up to what is heard
        // (non-negative least squares). An overtone is then explained by its note and does not count as a note of its own.
        struct NoteFinder
        {
            std::array<PitchBins, kNotes> sound {};
            std::array<NoteRow, kNotes> gram {};

            NoteFinder()
            {
                for (int n = 0; n < kNotes; ++n)
                {
                    double len = 0.0;
                    for (int h = 1; h <= 16; ++h)
                    {
                        const double at = (n + 12.0 * std::log2 ((double) h)) * kPerNote + 1.0;
                        const float amp = (float) std::pow (0.5, h - 1);
                        for (int k = (int) std::floor (at) - 1; k <= (int) std::floor (at) + 2; ++k)
                            if (k >= 0 && k < kBins) sound[(size_t) n][(size_t) k] += amp * (float) std::max (0.0, 1.0 - std::abs (k - at) / 1.6);
                    }
                    for (float v : sound[(size_t) n]) len += v * v;
                    for (float& v : sound[(size_t) n]) v = (float) (v / std::sqrt (len));
                }
                for (int a = 0; a < kNotes; ++a)
                    for (int b = 0; b < kNotes; ++b)
                        gram[(size_t) a][(size_t) b] = std::inner_product (sound[(size_t) a].begin(), sound[(size_t) a].end(), sound[(size_t) b].begin(), 0.0f);
            }

            NoteRow find (const PitchBins& heard) const
            {
                NoteRow x {}, rest {};      // rest = how much of the sound each note could still explain
                for (int n = 0; n < kNotes; ++n)
                    rest[(size_t) n] = std::inner_product (heard.begin(), heard.end(), sound[(size_t) n].begin(), 0.0f);
                const float stop = 1.0e-3f * *std::max_element (rest.begin(), rest.end());
                for (int round = 0; round < 60; ++round)
                {
                    float moved = 0.0f;
                    for (int n = 0; n < kNotes; ++n)
                    {
                        const float to = std::max (0.0f, x[(size_t) n] + rest[(size_t) n]);
                        const float d = to - x[(size_t) n];
                        if (std::abs (d) < 1.0e-7f) continue;
                        x[(size_t) n] = to;
                        for (int k = 0; k < kNotes; ++k) rest[(size_t) k] -= d * gram[(size_t) n][(size_t) k];
                        moved = std::max (moved, std::abs (d));
                    }
                    if (moved <= stop) break;
                }
                return x;
            }
        };

        // ---- Chords ----
        struct Kind { const char* suffix; std::vector<int> notes; float cost; bool minor, plain; };

        // cost: rarer chords must fit clearly better than plain ones.
        const std::vector<Kind>& kinds()
        {
            static const std::vector<Kind> k {
                { "",     { 0, 4, 7 },      0.0f,   false, true },
                { "m",    { 0, 3, 7 },      0.0f,   true,  true },
                { "5",    { 0, 7 },         0.08f,  false, true },
                { "7",    { 0, 4, 7, 10 },  0.02f,  false, false },
                { "maj7", { 0, 4, 7, 11 },  0.04f,  false, false },
                { "m7",   { 0, 3, 7, 10 },  0.02f,  true,  false },
                { "sus4", { 0, 5, 7 },      0.12f,  false, false },
                { "sus2", { 0, 2, 7 },      0.13f,  false, false },
                { "dim",  { 0, 3, 6 },      0.08f,  true,  false },
                { "m7b5", { 0, 3, 6, 10 },  0.08f,  true,  false },
                { "dim7", { 0, 3, 6, 9 },   0.08f,  true,  false },
                { "aug",  { 0, 4, 8 },      0.07f,  false, false },
            };
            return k;
        }

        struct Segment
        {
            double start = 0.0, end = 0.0;
            Chroma treble {}, bass {};
            float loud = 0.0f, noise = 0.0f;
        };

        float unit (Chroma& c)
        {
            float len = 0.0f;
            for (float v : c) len += v * v;
            len = std::sqrt (len);
            if (len > 1.0e-9f) for (float& v : c) v /= len;
            return len;
        }

        // How well a chord fits a stretch: its notes against the notes heard, and the bass on its root.
        float fit (const Segment& s, int root, const Kind& k)
        {
            float dot = 0.0f;
            for (int i : k.notes) dot += s.treble[(size_t) ((root + i) % 12)];
            const float notes = dot / std::sqrt ((float) k.notes.size());
            float inBass = 0.0f;
            for (int i : k.notes) if (i != 0) inBass = std::max (inBass, s.bass[(size_t) ((root + i) % 12)]);
            return notes + 0.22f * s.bass[(size_t) root] + 0.08f * inBass - k.cost;
        }

        Key findKey (const std::vector<Segment>& segs)
        {
            static constexpr double major[12] = { 6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88 };
            static constexpr double minor[12] = { 6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17 };
            std::array<double, 12> total {};
            for (auto& s : segs) for (int i = 0; i < 12; ++i) total[(size_t) i] += (s.treble[(size_t) i] + 0.5 * s.bass[(size_t) i]) * (s.end - s.start);
            const double mean = std::accumulate (total.begin(), total.end(), 0.0) / 12.0;
            Key best;
            double top = -1.0e9;
            for (int m = 0; m < 2; ++m)
            {
                const double* prof = m ? minor : major;
                const double pm = std::accumulate (prof, prof + 12, 0.0) / 12.0;
                double len = 0.0;
                for (int i = 0; i < 12; ++i) len += (prof[i] - pm) * (prof[i] - pm);
                for (int t = 0; t < 12; ++t)
                {
                    double c = 0.0;
                    for (int i = 0; i < 12; ++i) c += (total[(size_t) ((t + i) % 12)] - mean) * (prof[i] - pm);
                    if (c / std::sqrt (len) > top) { top = c / std::sqrt (len); best = { t, m == 1 }; }
                }
            }
            return best;
        }
    }

    SongAnalysis analyseSong (const float* mono, size_t numSamples, double sampleRate, const SongOptions& options,
                              const std::function<bool (float)>& progress)
    {
        auto going = [&] (float at) { return progress == nullptr || progress (at); };
        SongAnalysis song;
        song.seconds = (double) numSamples / sampleRate;
        if (mono == nullptr || song.seconds < 1.0 || ! going (0.0f)) return {};

        const int factor = std::max (1, (int) std::round (sampleRate / 11025.0));
        const auto x = decimate (mono, numSamples, factor);
        const double rate = sampleRate / factor;
        if (! going (0.1f)) return {};

        // --- Beats ---
        const auto pulse = onsets (x, rate);
        if (! going (0.2f)) return {};
        song.beats = findBeats (pulse, beatPeriod (pulse, options.bpm));
        if (song.beats.size() < 2) song.beats = { 0.0, std::min (0.5, song.seconds) };
        {
            std::vector<double> gaps;
            for (size_t i = 1; i < song.beats.size(); ++i) gaps.push_back (song.beats[i] - song.beats[i - 1]);
            std::nth_element (gaps.begin(), gaps.begin() + (long long) gaps.size() / 2, gaps.end());
            // The mean of the usual distances: finer than one of them alone.
            const double middle = gaps[gaps.size() / 2];
            double sum = 0.0;
            int count = 0;
            for (double g : gaps) if (std::abs (g - middle) < 0.12 * middle) { sum += g; ++count; }
            song.bpm = 60.0 * count / sum;
        }
        if (! going (0.25f)) return {};

        // --- Notes over time ---
        constexpr int size = 4096, hop = 512;
        const double frameSeconds = hop / rate;
        std::vector<std::vector<float>> mags;
        {
            Spectrum sp;
            sp.prepare (size);
            std::vector<float> buf (size);
            const size_t frames = x.size() / hop + 1;
            for (size_t f = 0; f < frames; ++f)
            {
                const long long start = (long long) (f * hop) - size / 2;
                for (int i = 0; i < size; ++i) { const long long at = start + i; buf[(size_t) i] = at >= 0 && at < (long long) x.size() ? x[(size_t) at] : 0.0f; }
                sp.compute (buf.data());
                mags.emplace_back (sp.magnitudes().begin(), sp.magnitudes().begin() + size * 2 / 5);
            }
        }
        if (! going (0.35f)) return {};
        std::vector<float> loud, noise;       // noise: 0 = clear notes, about 0.55 = only noise (drums, clicks)
        for (size_t f = 0; f < mags.size(); ++f)
        {
            float power = 0.0f;
            for (int i = -1024; i < 1024; ++i) { const long long at = (long long) (f * hop) + i; if (at >= 0 && at < (long long) x.size()) power += x[(size_t) at] * x[(size_t) at]; }
            loud.push_back (std::sqrt (power / 2048.0f));
            double logs = 0.0, sum = 0.0;
            const int lo = (int) (150.0 / (rate / size)), hi = (int) (2500.0 / (rate / size));
            for (int i = lo; i < hi; ++i) { const double e = (double) mags[f][(size_t) i] * mags[f][(size_t) i] + 1.0e-12; logs += std::log (e); sum += e; }
            noise.push_back ((float) (std::exp (logs / (hi - lo)) / (sum / (hi - lo))));
        }
        song.tuningCents = findTuning (mags, rate / size);
        static const NoteFinder finder;
        PitchMap map;
        map.prepare ((int) mags.front().size(), rate / size, song.tuningCents);
        std::vector<NoteRow> notes (mags.size());
        for (size_t f = 0; f < mags.size(); ++f)
        {
            notes[f] = finder.find (map.of (mags[f]));
            if (f % 64 == 0 && ! going (0.35f + 0.6f * (float) f / (float) mags.size())) return {};
        }

        // --- Half beats, each with the notes heard in it ---
        std::vector<Segment> segs;
        std::vector<double> edges;
        if (song.beats.front() > 0.0) edges.push_back (0.0);
        const size_t beatOffset = edges.size();
        for (size_t i = 0; i < song.beats.size(); ++i)
        {
            edges.push_back (song.beats[i]);
            edges.push_back (i + 1 < song.beats.size() ? 0.5 * (song.beats[i] + song.beats[i + 1])
                                                       : std::min (song.seconds, song.beats[i] + 30.0 / song.bpm));
        }
        if (edges.back() < song.seconds) edges.push_back (song.seconds);
        for (size_t i = 0; i + 1 < edges.size(); ++i)
        {
            Segment s;
            s.start = edges[i];
            s.end = edges[i + 1];
            const int count = (int) mags.size();
            const int a = std::clamp ((int) std::round (s.start / frameSeconds), 0, count - 1);
            const int b = std::clamp ((int) std::round (s.end / frameSeconds), a + 1, std::max (a + 1, count));
            for (int f = a; f < std::min (b, count); ++f)
                for (int n = 0; n < kNotes; ++n)
                {
                    const int midi = kLowNote + n;
                    const float v = std::sqrt (notes[(size_t) f][(size_t) n]);
                    const float high = (float) std::clamp ((midi - 40) / 12.0, 0.0, 1.0) * (float) std::clamp ((92 - midi) / 16.0, 0.0, 1.0);
                    const float low = (float) std::clamp ((midi - 26) / 4.0, 0.0, 1.0) * (float) std::clamp ((56 - midi) / 10.0, 0.0, 1.0);
                    s.treble[(size_t) (midi % 12)] += v * high;
                    s.bass[(size_t) (midi % 12)] += v * low;
                }
            for (int f = a; f < std::min (b, count); ++f)
            {
                s.loud = std::max (s.loud, loud[(size_t) f]);
                s.noise += noise[(size_t) f] / (float) (b - a);
            }
            unit (s.treble);
            unit (s.bass);
            segs.push_back (s);
        }
        song.key = findKey (segs);

        // --- The best chain of chords (Viterbi): a change must pay for itself, less so on a beat ---
        const auto& ks = kinds();
        const int K = (int) ks.size(), states = 12 * K + 1, none = 12 * K;
        const auto scale = song.key.scale();
        const float loudest = *std::max_element (loud.begin(), loud.end());
        std::vector<std::vector<float>> fits (segs.size(), std::vector<float> ((size_t) states, 0.0f));
        for (size_t i = 0; i < segs.size(); ++i)
        {
            for (int r = 0; r < 12; ++r)
                for (int k = 0; k < K; ++k)
                {
                    int outside = 0;
                    for (int n : ks[(size_t) k].notes) outside += std::find (scale.begin(), scale.end(), (r + n) % 12) == scale.end();
                    fits[i][(size_t) (r * K + k)] = fit (segs[i], r, ks[(size_t) k]) - 0.02f * (float) outside;
                }
            fits[i][(size_t) none] = segs[i].loud < 0.02f * loudest + 1.0e-5f ? 2.0f : 0.55f + 0.5f * std::clamp ((segs[i].noise - 0.15f) / 0.15f, 0.0f, 1.0f);
        }
        std::vector<std::vector<int>> from (segs.size(), std::vector<int> ((size_t) states, 0));
        auto score = fits.front();
        for (size_t i = 1; i < segs.size(); ++i)
        {
            const bool onBeat = i >= beatOffset && (i - beatOffset) % 2 == 0;
            const float change = onBeat ? 0.35f : 0.6f;
            const int best = (int) (std::max_element (score.begin(), score.end()) - score.begin());
            auto next = fits[i];
            for (int s = 0; s < states; ++s)
            {
                const bool stay = score[(size_t) s] >= score[(size_t) best] - change;
                from[i][(size_t) s] = stay ? s : best;
                next[(size_t) s] += stay ? score[(size_t) s] : score[(size_t) best] - change;
            }
            score = std::move (next);
        }
        std::vector<int> path (segs.size());
        path.back() = (int) (std::max_element (score.begin(), score.end()) - score.begin());
        for (size_t i = segs.size() - 1; i > 0; --i) path[i - 1] = from[i][(size_t) path[i]];

        const bool flats = song.key.prefersFlats();
        for (size_t i = 0; i < segs.size();)
        {
            size_t e = i;
            while (e < segs.size() && path[e] == path[i]) ++e;
            SongChord c;
            c.start = segs[i].start;
            c.end = segs[e - 1].end;
            if (path[i] != none)
            {
                // The names again over the whole stretch, for the second choices and how sure it is.
                std::vector<std::pair<float, int>> rank;
                Chroma bass {};
                for (int s = 0; s < none; ++s)
                {
                    float v = 0.0f;
                    for (size_t j = i; j < e; ++j) v += fits[j][(size_t) s];
                    rank.push_back ({ v / (float) (e - i), s });
                }
                for (size_t j = i; j < e; ++j) for (int n = 0; n < 12; ++n) bass[(size_t) n] += segs[j].bass[(size_t) n];
                std::sort (rank.rbegin(), rank.rend());
                const int root = path[i] / K, kind = path[i] % K;
                auto nameOf = [&] (int s) { return pitchClassName (s / K, flats) + ks[(size_t) (s % K)].suffix; };
                c.name = nameOf (path[i]);

                // Another chord note clearly the lowest: a slash chord.
                const int low = (int) (std::max_element (bass.begin(), bass.end()) - bass.begin());
                const int above = (low - root + 12) % 12;
                const auto& in = ks[(size_t) kind].notes;
                if (above != 0 && (above == 3 || above == 4 || above == 7) && std::find (in.begin(), in.end(), above) != in.end()
                    && ks[(size_t) kind].suffix != std::string ("5") && bass[(size_t) low] > 1.8f * bass[(size_t) root])
                    c.name += "/" + pitchClassName (low, flats);

                float own = 0.0f, other = 0.0f;
                for (auto& [v, s] : rank)
                {
                    if (s == path[i]) own = v;
                    else if (s / K != root || ks[(size_t) (s % K)].minor != ks[(size_t) kind].minor) other = std::max (other, v);
                    if (s != path[i] && c.others.size() < 5) c.others.push_back (nameOf (s));
                }
                c.sure = std::clamp ((own - other) / 0.25f, 0.0f, 1.0f);
            }
            song.chords.push_back (std::move (c));
            i = e;
        }

        // --- Bars: chords change on the "1" more than on other beats ---
        double bestBar = -1.0;
        for (int per : { 4, 3 })
        {
            if (options.beatsPerBar > 0 && per != 4) break;
            const int beatsIn = options.beatsPerBar > 0 ? options.beatsPerBar : per;
            for (int first = 0; first < beatsIn; ++first)
            {
                double hit = 0.0, all = 0.0;
                for (auto& c : song.chords)
                {
                    if (c.name.empty() || c.start <= 0.0) continue;
                    const auto it = std::min_element (song.beats.begin(), song.beats.end(),
                                                      [&] (double a, double b) { return std::abs (a - c.start) < std::abs (b - c.start); });
                    const int beat = (int) (it - song.beats.begin());
                    const double w = std::min (4.0, (c.end - c.start) * song.bpm / 60.0);
                    all += w;
                    if (beat % beatsIn == first) hit += w;
                }
                const double s = all > 0.0 ? (hit / all - 1.0 / beatsIn) * (beatsIn == 3 ? 0.9 : 1.0) : 0.0;
                if (s > bestBar + 1.0e-9) { bestBar = s; song.beatsPerBar = beatsIn; song.firstDownbeat = first; }
            }
        }
        going (1.0f);
        return song;
    }
}
