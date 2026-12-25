#include "Midi/SongTab.h"
#include "Theory/ChordFinder.h"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace gl
{
    namespace
    {
        void joinSame (SongAnalysis& song)
        {
            std::vector<SongChord> kept;
            for (auto& c : song.chords)
            {
                if (c.end - c.start < 1.0e-6) continue;
                if (! kept.empty() && kept.back().name == c.name) kept.back().end = c.end;
                else kept.push_back (c);
            }
            song.chords = std::move (kept);
        }

        double halfBeats (double beat) { return std::round (beat * 2.0) / 2.0; }
    }

    double songBeatAt (const SongAnalysis& song, double seconds)
    {
        const auto& b = song.beats;
        if (b.size() < 2) return seconds * 2.0;
        const auto next = std::upper_bound (b.begin(), b.end(), seconds);
        const size_t i = (size_t) std::clamp<long long> (next - b.begin() - 1, 0, (long long) b.size() - 2);
        return (double) i + (seconds - b[i]) / (b[i + 1] - b[i]);
    }

    double songSecondsAt (const SongAnalysis& song, double beat)
    {
        const auto& b = song.beats;
        if (b.size() < 2) return beat * 0.5;
        const size_t i = (size_t) std::clamp ((long long) std::floor (beat), 0LL, (long long) b.size() - 2);
        return b[i] + (beat - (double) i) * (b[i + 1] - b[i]);
    }

    int songBarOf (const SongAnalysis& song, double beat)
    {
        return (int) std::floor ((beat - song.firstDownbeat + 1.0e-6) / std::max (1, song.beatsPerBar));
    }

    int songChordAt (const SongAnalysis& song, double seconds)
    {
        for (size_t i = 0; i < song.chords.size(); ++i)
            if (seconds >= song.chords[i].start && seconds < song.chords[i].end) return (int) i;
        return -1;
    }

    void songRename (SongAnalysis& song, int index, const std::string& name, bool everySame)
    {
        if (index < 0 || index >= (int) song.chords.size()) return;
        const auto old = song.chords[(size_t) index].name;
        for (size_t i = 0; i < song.chords.size(); ++i)
        {
            auto& c = song.chords[i];
            if ((int) i != index && ! (everySame && c.name == old)) continue;
            // The old name stays among the choices, so a click brings it back.
            c.others.erase (std::remove (c.others.begin(), c.others.end(), name), c.others.end());
            if (! c.name.empty() && c.name != name) c.others.insert (c.others.begin(), c.name);
            c.name = name;
            c.sure = 1.0f;
        }
        joinSame (song);
    }

    void songSplit (SongAnalysis& song, int index, double beat)
    {
        if (index < 0 || index >= (int) song.chords.size()) return;
        auto& c = song.chords[(size_t) index];
        const double at = songSecondsAt (song, halfBeats (beat));
        if (at <= c.start + 1.0e-3 || at >= c.end - 1.0e-3) return;
        auto second = c;
        second.start = at;
        c.end = at;
        song.chords.insert (song.chords.begin() + index + 1, second);
    }

    void songMoveEdge (SongAnalysis& song, int index, double beat)
    {
        if (index < 0 || index + 1 >= (int) song.chords.size()) return;
        auto& a = song.chords[(size_t) index];
        auto& b = song.chords[(size_t) index + 1];
        const double lo = songBeatAt (song, a.start) + 0.5, hi = songBeatAt (song, b.end) - 0.5;
        if (lo > hi) return;
        a.end = b.start = songSecondsAt (song, std::clamp (halfBeats (beat), lo, hi));
    }

    bool songDouble (SongAnalysis& song, bool faster)
    {
        if (song.beats.size() < 4 || (faster ? song.bpm * 2.0 > 300.0 : song.bpm * 0.5 < 20.0)) return false;
        std::vector<double> b;
        if (faster)
        {
            for (size_t i = 0; i < song.beats.size(); ++i)
            {
                b.push_back (song.beats[i]);
                if (i + 1 < song.beats.size()) b.push_back (0.5 * (song.beats[i] + song.beats[i + 1]));
            }
            song.firstDownbeat = song.firstDownbeat * 2 % song.beatsPerBar;
            song.bpm *= 2.0;
        }
        else
        {
            const int first = song.firstDownbeat % 2;      // the "1" stays a beat
            for (size_t i = (size_t) first; i < song.beats.size(); i += 2) b.push_back (song.beats[i]);
            song.firstDownbeat = (song.firstDownbeat - first) / 2;
            song.bpm *= 0.5;
        }
        song.beats = std::move (b);
        return true;
    }

    Voicing songShape (const std::string& name, const Instrument& inst)
    {
        const auto parsed = parseChordName (name);
        if (! parsed) return {};
        const auto usual = commonShapes (*parsed, inst);
        if (! usual.empty()) return usual.front().voicing;
        VoicingOptions options;
        options.minStrings = std::min (options.minStrings, (int) parsed->intervals.size());
        const auto found = findShapes (shapeRequestFor (*parsed), inst, options, 1);
        return found.empty() ? Voicing {} : found.front();
    }

    std::vector<ChordSpan> songSpans (const SongAnalysis& song)
    {
        std::vector<ChordSpan> out;
        for (const auto& c : song.chords)
        {
            const double a = std::max (0.0, halfBeats (songBeatAt (song, c.start))), b = halfBeats (songBeatAt (song, c.end));
            if (! c.name.empty() && b > a) out.push_back ({ a, b, c.name, {} });
        }
        return out;
    }

    SongPhrase songToPhrase (const SongAnalysis& song, const Instrument& inst, int maxBars)
    {
        SongPhrase out;
        auto& p = out.phrase;
        const int per = std::max (1, song.beatsPerBar);
        const auto& beats = song.beats;
        if (beats.size() < 2) return out;
        p.beatsPerBar = per;
        p.beatUnit = 4;
        const int pickup = std::clamp (song.firstDownbeat, 0, per - 1);
        p.lengthBeats = p.barStart (1);
        if (pickup > 0) p.setPickup (pickup);

        // --- Tempo: where every bar really starts, against where the tempos so far would put it ---
        std::vector<double> bars { beats.front() };
        std::vector<int> count;                                      // beats in each bar
        for (size_t i = (size_t) (pickup > 0 ? pickup : per); i < beats.size(); i += (size_t) per)
        {
            count.push_back (bars.size() == 1 && pickup > 0 ? pickup : per);
            bars.push_back (beats[i]);
        }
        if (count.empty()) { count.push_back ((int) beats.size() - 1); bars.push_back (beats.back()); }
        constexpr double maxError = 0.03;
        // Bar 1: the song's usual tempo when it fits (one bar alone is too short to measure it well).
        out.firstBpm = std::clamp (std::round (song.bpm), 1.0, 300.0);
        if (std::abs (60.0 * count[0] / out.firstBpm - (bars[1] - bars[0])) > maxError)
            out.firstBpm = std::clamp (std::round (60.0 * count[0] / (bars[1] - bars[0])), 1.0, 300.0);
        double bpm = out.firstBpm, at = bars[0] + 60.0 * count[0] / bpm;
        for (size_t i = 1; i < count.size();)
        {
            // How many bars one tempo keeps in place, starting where the written bars are now.
            auto reach = [&] (double tempo, size_t atLeast)
            {
                double t = at;
                size_t e = i;
                while (e < count.size() && (std::abs ((t += 60.0 * count[e] / tempo) - bars[e + 1]) <= maxError || e < atLeast)) ++e;
                return e;
            };
            size_t end = i + 1;
            double best = 60.0 * count[i] / std::max (0.05, bars[i + 1] - at);
            for (size_t e = i + 2; e <= count.size() && e <= end + 8; ++e)
                if (const double tempo = 60.0 * (double) ((e - i) * (size_t) per) / (bars[e] - at); reach (tempo, i) >= e) { end = e; best = tempo; }
            if (const size_t stay = reach (bpm, i); stay >= end) end = stay;       // the tempo so far still fits
            else
            {
                bpm = std::clamp (best, 1.0, 300.0);
                p.tempos.push_back ({ (int) i, bpm });
            }
            for (; i < end; ++i) at += 60.0 * count[i] / bpm;
        }

        // --- The chords ---
        const double limit = p.barStart (maxBars);
        double last = 0.0;
        for (const auto& c : song.chords)
        {
            if (c.name.empty()) continue;
            const double a = std::max (0.0, halfBeats (songBeatAt (song, c.start))), b = std::min (limit, halfBeats (songBeatAt (song, c.end)));
            const auto shape = songShape (c.name, inst);
            if (shape.frets.empty() || b <= a) { ++out.leftOut; continue; }
            p.addChord (shape, a, b - a, 96, true, 20.0, p.bpmAt (p.barAt (a), out.firstBpm));
            ++out.written;
            last = std::max (last, b);
        }
        p.lengthBeats = p.barStart (std::max (1, p.barAt (std::max (0.0, last - 1.0e-6)) + 1));
        const int bar = p.barCount();
        p.tempos.erase (std::remove_if (p.tempos.begin(), p.tempos.end(), [bar] (auto& t) { return t.bar >= bar; }), p.tempos.end());
        return out;
    }

    // -----------------------------------------------------------------------
    std::string songToText (const SongAnalysis& song)
    {
        if (song.beats.empty() && song.chords.empty()) return {};
        std::ostringstream out;
        out.precision (9);
        out << "S " << song.seconds << ' ' << song.tuningCents << ' ' << song.bpm << ' ' << song.beatsPerBar << ' ' << song.firstDownbeat
            << ' ' << song.key.tonic << ' ' << (song.key.minor ? 1 : 0) << "\nB";
        for (double b : song.beats) out << ' ' << std::llround (b * 10000.0);        // tenths of a millisecond
        out << '\n';
        for (const auto& c : song.chords)
        {
            out << "C " << std::llround (c.start * 10000.0) << ' ' << std::llround (c.end * 10000.0) << ' ' << std::lround (c.sure * 100.0f)
                << ' ' << (c.name.empty() ? "-" : c.name);
            for (const auto& o : c.others) out << ' ' << o;
            out << '\n';
        }
        return out.str();
    }

    SongAnalysis songFromText (const std::string& text)
    {
        SongAnalysis song;
        std::istringstream in (text);
        std::string line;
        while (std::getline (in, line))
        {
            std::istringstream ls (line);
            std::string tag;
            ls >> tag;
            if (tag == "S")
            {
                int minor = 0;
                ls >> song.seconds >> song.tuningCents >> song.bpm >> song.beatsPerBar >> song.firstDownbeat >> song.key.tonic >> minor;
                song.key.minor = minor != 0;
            }
            else if (tag == "B")
            {
                for (long long b; ls >> b;)
                    if (song.beats.empty() || b * 1.0e-4 > song.beats.back()) song.beats.push_back (b * 1.0e-4);
            }
            else if (tag == "C")
            {
                long long a = 0, b = 0;
                int sure = 0;
                SongChord c;
                if (! (ls >> a >> b >> sure >> c.name) || b <= a) continue;
                c.start = a * 1.0e-4;
                c.end = b * 1.0e-4;
                c.sure = std::clamp (sure / 100.0f, 0.0f, 1.0f);
                if (c.name == "-") c.name.clear();
                for (std::string o; ls >> o;) c.others.push_back (o);
                song.chords.push_back (std::move (c));
            }
        }
        song.beatsPerBar = std::clamp (song.beatsPerBar, 1, 12);
        song.firstDownbeat = std::clamp (song.firstDownbeat, 0, song.beatsPerBar - 1);
        song.key.tonic = ((song.key.tonic % 12) + 12) % 12;
        if (song.beats.size() < 2 || ! (song.bpm > 0.0)) return {};
        return song;
    }
}
