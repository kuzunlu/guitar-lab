#include "Midi/RhythmTrack.h"

#include <algorithm>
#include <cmath>

namespace gl
{
    std::vector<RhythmPart> rhythmParts (const Phrase& phrase, const Polyrhythm& open)
    {
        std::vector<RhythmPart> parts;
        if (! phrase.rhythmOn) return parts;
        for (int i = 0; i < (int) phrase.rhythms.size() && i < kMaxRhythmFlags; ++i)
        {
            const auto& flag = phrase.rhythms[(size_t) i];
            double start = std::max (0.0, flag.at);
            if (start >= phrase.lengthBeats - 1.0e-9)
            {
                if (i > 0) break;
                start = phrase.barStart (phrase.barAt (std::max (0.0, phrase.lengthBeats - 1.0e-6)));
            }
            if (! parts.empty()) parts.back().end = start;
            parts.push_back ({ start, 1.0e300, i == phrase.openRhythm ? open : polyFromText (flag.rhythm) });
        }
        return parts;
    }

    int rhythmPartAt (const RhythmPart* parts, int count, double beat)
    {
        int found = count > 0 ? 0 : -1;
        for (int i = 1; i < count; ++i)
            if (parts[i].start <= beat + 1.0e-9) found = i;
        return found;
    }

    std::vector<TempoPoint> heardTempos (const Phrase& phrase, const std::vector<RhythmPart>& parts, double ownFirst, bool speedUp)
    {
        std::vector<TempoPoint> own { { 0.0, ownFirst } }, list;
        for (const auto& t : phrase.tempos) own.push_back ({ phrase.barStart (t.bar), t.bpm });
        if (parts.empty()) return own;

        auto add = [&list] (double beat, double bpm)
        {
            if (! list.empty() && std::abs (list.back().bpm - bpm) < 1.0e-6) return;   // no change
            list.push_back ({ beat, bpm });
        };
        for (size_t i = 0; i < parts.size(); ++i)
        {
            const auto& p = parts[i].rhythm;
            const double from = i == 0 ? 0.0 : parts[i].start, to = std::min (parts[i].end, phrase.lengthBeats);
            if (p.followTempo)
            {
                double now = ownFirst;
                for (const auto& t : own) if (t.beat <= from + 1.0e-9) now = t.bpm;
                add (from, now);
                for (const auto& t : own) if (t.beat > from + 1.0e-9 && t.beat < to - 1.0e-9) add (t.beat, t.bpm);
                continue;
            }
            add (from, polyBpmAt (p, 0));
            if (! speedUp || ! p.rampOn) continue;
            for (long long bar = 1; ; ++bar)
            {
                const double at = parts[i].start + polyBarStart (p, bar);
                if (at >= to - 1.0e-9) break;
                add (at, polyBpmAt (p, bar));
            }
        }
        return list;
    }

    Phrase atHeardTempos (const Phrase& phrase, const std::vector<RhythmPart>& parts, double ownFirst)
    {
        Phrase heard = phrase;
        if (parts.empty()) return heard;
        heard.tempos.clear();
        const auto list = heardTempos (phrase, parts, ownFirst, false);
        double before = list.front().bpm, at = 0.0;
        size_t k = 0;
        for (int bar = 0; at < phrase.lengthBeats - 1.0e-9; ++bar)
        {
            while (k + 1 < list.size() && list[k + 1].beat <= at + 1.0e-9) ++k;
            if (bar > 0 && std::abs (list[k].bpm - before) > 1.0e-6)
            {
                heard.tempos.push_back ({ bar, list[k].bpm });
                before = list[k].bpm;
            }
            at += phrase.barBeats (bar);
        }
        return heard;
    }

    std::vector<RhythmNote> rhythmNotes (const Phrase& phrase, const std::vector<RhythmPart>& parts, float level)
    {
        std::vector<RhythmNote> notes;
        for (const auto& part : parts)
        {
            const auto& p = part.rhythm;
            const double length = std::min (part.end, phrase.lengthBeats) - part.start;
            for (int i = 0; i < p.numLayers; ++i)
            {
                if (! polyAudible (p, i)) continue;
                const auto& l = p.layers[(size_t) i];
                polyForEachHit (p, i, 0.0, length, [&] (double t, int k, long long loop, double beats)
                {
                    if (l.hitRest[(size_t) k] || ! polyCycleSounds (p, i, polyBarAt (p, t))) return;
                    if (l.hitChance[(size_t) k] < 100 && ! polyRolledIn (p, i, k, loop)) return;
                    const float gain = level * p.volume * l.volume * (polyAccented (p, l, k) ? 1.0f : 0.62f);
                    if (gain <= 0.0f) return;
                    const double at = std::max (0.0, t);
                    notes.push_back ({ part.start + at, std::max (1.0e-3, std::min (0.5 * beats, length - at)),
                                       p.midiChannel >= 1 && p.midiChannel <= 16 ? p.midiChannel : 10, l.note,
                                       std::clamp ((int) std::lround (127.0f * gain), 1, 127) });
                });
            }
        }
        std::stable_sort (notes.begin(), notes.end(), [] (const RhythmNote& a, const RhythmNote& b) { return a.beat < b.beat; });

        // The same note again while it still sounds: the first one ends there; two at once are one (the louder).
        std::vector<RhythmNote> kept;
        for (const auto& n : notes)
        {
            bool twice = false;
            for (auto k = kept.rbegin(); k != kept.rend(); ++k)
            {
                if (k->channel != n.channel || k->note != n.note) continue;
                if (n.beat - k->beat < 1.0e-6) { k->velocity = std::max (k->velocity, n.velocity); twice = true; }
                else k->length = std::min (k->length, n.beat - k->beat);
                break;
            }
            if (! twice) kept.push_back (n);
        }
        return kept;
    }
}
