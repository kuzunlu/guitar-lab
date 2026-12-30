#include "UI/PhrasePanel.h"
#include "Midi/RhythmTree.h"
#include "UI/RhythmTreeView.h"

#include <cmath>
#include <map>
#include <numeric>

namespace gl
{
    namespace
    {
        constexpr float kPxPerBeat = 52.0f;
        constexpr float kTabLeft   = 6.0f;
        constexpr float kRulerH    = 22.0f;   // bar numbers and time signatures (drag here to loop a section)
        constexpr float kChordsBottom = 40.0f;   // ruler + the chord names row
        constexpr float kTabTop    = 54.0f;   // + the row for palm mute / let ring sections ("P.M. - - -")
        constexpr float kTabBottom = 12.0f;   // room under the lowest string (above the scroll bar)

        const double kStepBeats[] = { 0.25, 0.5, 1.0 / 3.0, 1.0, 2.0, 4.0, 0.125, 0.0625, 1.0 / 6.0, 2.0 / 3.0 };   // by Step box id (7 = 1/32, 8 = 1/64, 9 = 1/16T, 10 = 1/4T)

        // Vibrato speed box (id = index + 1): Hz (the slider), or waves a beat in time with the tempo.
        const char*  kVibSyncNames[] = { "Hz", "1/4", "1/8", "1/8T", "1/16", "1/16T", "1/32" };
        const double kVibPerBeat[]   = { 0.0, 1.0, 2.0, 3.0, 4.0, 6.0, 8.0 };
        // Tremolo picking box (id = index + 1): picks a beat.
        const char* kTremoloNames[] = { "Off", "1/8", "1/8T", "1/16", "1/16T", "1/32", "1/64" };
        const int   kTremoloPicks[] = { 0, 2, 3, 4, 6, 8, 16 };

        juce::String bendAmountText (double semitones);   // "1/4", "1/2", "full", "1 1/2" (below)

        // Time signatures of the Time box (id = index + 1).
        struct TimeChoice { int beats, unit; };
        const std::vector<TimeChoice>& timeChoices()
        {
            static const std::vector<TimeChoice> list = []
            {
                std::vector<TimeChoice> t;
                for (int n = 1; n <= 9; ++n) t.push_back ({ n, 4 });
                for (int n : { 2, 3, 4 }) t.push_back ({ n, 2 });
                for (int n = 2; n <= 15; ++n) t.push_back ({ n, 8 });
                for (int n = 3; n <= 15; ++n) t.push_back ({ n, 16 });
                return t;
            }();
            return list;
        }

        // Every way to group n beat units in twos and threes (7 = 2+2+3, 2+3+2, 3+2+2), in order.
        void groupings (int n, std::vector<int>& now, std::vector<std::vector<int>>& out)
        {
            if (n == 0) { out.push_back (now); return; }
            for (int g : { 2, 3 })
                if (g <= n && out.size() < 64)
                {
                    now.push_back (g);
                    groupings (n - g, now, out);
                    now.pop_back();
                }
        }
        juce::String groupsText (const std::vector<int>& g)
        {
            juce::String s;
            for (size_t i = 0; i < g.size(); ++i) s << (i ? "+" : "") << g[i];
            return s;
        }

        // Keys of the Key box: id 1 = auto (guessed), 2..14 = major with 6 flats .. 6 sharps, 15..27 = minor.
        const char* kMajorNames[13] = { "Gb", "Db", "Ab", "Eb", "Bb", "F", "C", "G", "D", "A", "E", "B", "F#" };
        const char* kMinorNames[13] = { "Eb", "Bb", "F", "C", "G", "D", "A", "E", "B", "F#", "C#", "G#", "D#" };

        juce::String keyChoiceName (const KeyChange& k)
        {
            if (k.automatic) return "auto";
            const int i = juce::jlimit (0, 12, k.fifths + 6);
            return juce::String ((k.minor ? kMinorNames : kMajorNames)[i]) + (k.minor ? " minor" : " major");
        }

        int keyChoiceId (const KeyChange& k)
        {
            return k.automatic ? 1 : (k.minor ? 15 : 2) + juce::jlimit (0, 12, k.fifths + 6);
        }

        bool sameKey (const KeyChange& a, const KeyChange& b)
        {
            return a.automatic == b.automatic && (a.automatic || (a.fifths == b.fifths && a.minor == b.minor));
        }

        // Snap box (Record guitar, Tap rhythm): beats of the grid by item id (0 = off). Ids 1..5 are the ones saved
        // before the finer grids came: Off, 1/16, 1/8, 1/8T, 1/4; then 1/2, 1/4T, 1/16T, 1/32, 1/32T, 1/64, 1/64T.
        double snapBeatsOf (int id)
        {
            static const double beats[] = { 0.0, 0.25, 0.5, 1.0 / 3.0, 1.0, 2.0, 2.0 / 3.0, 1.0 / 6.0, 0.125, 1.0 / 12.0, 0.0625, 1.0 / 24.0 };
            return beats[(size_t) juce::jlimit (1, (int) std::size (beats), id) - 1];
        }

        // Bars have their own time signatures (Phrase::meterAt): never a fixed bar length.
        double barStartAt (const Phrase& p, double beat)  { return p.barStart (p.barAt (beat)); }   // the bar a beat is in
        double barLengthAt (const Phrase& p, double beat) { return p.barBeats (p.barAt (beat)); }
        constexpr int kMaxBars = kMaxPhraseBars;
        // The phrase grows to whole bars that hold everything up to `beat` (up to kMaxBars); it never gets shorter.
        void growToHold (Phrase& p, double beat)
        {
            p.lengthBeats = std::max (p.lengthBeats, std::min (p.barStart (kMaxBars), p.barStart (p.barAt (beat - 1.0e-6) + 1)));
        }
        // One more bar at the end (up to kMaxBars).
        void addBar (Phrase& p)
        {
            if (p.barCount() < kMaxBars) p.lengthBeats = p.barStart (p.barCount() + 1);
        }
        // The next length of a tuplet note: whole places, and below one place its halves, quarters ... down to shortest.
        double nextTupletLength (double length, double place, double shortest, int dir)
        {
            if (dir > 0) return length < place - 1.0e-9 ? std::min (place, length * 2.0) : length + place;
            if (length > place + 1.0e-9) return std::max (place, length - place);
            return std::max (shortest, length / 2.0);
        }
        // 1.5 -> "1 1/2", 0.666.. -> "2/3".
        juce::String fractionText (double v)
        {
            for (int q : { 1, 2, 3, 4, 6, 8, 12, 16, 24, 32, 48, 64 })
                if (const double p = v * q; std::abs (p - std::round (p)) < 1.0e-6)
                {
                    const int all = (int) std::lround (p), whole = all / q, rest = all % q, d = std::gcd (rest, q);
                    if (rest == 0) return juce::String (whole);
                    return (whole > 0 ? juce::String (whole) + " " : juce::String()) + juce::String (rest / d) + "/" + juce::String (q / d);
                }
            return juce::String (v, 3);
        }
        // A note value by its length in quarter notes (0.5 -> "8th", 0.375 -> "dotted 16th"), empty when it has no name.
        juce::String noteValueName (double quarters)
        {
            const std::pair<double, const char*> names[] { { 4.0, "whole note" }, { 2.0, "half note" }, { 1.0, "quarter" },
                                                           { 0.5, "8th" }, { 0.25, "16th" }, { 0.125, "32nd" }, { 0.0625, "64th" } };
            for (const auto& [q, name] : names)
            {
                if (std::abs (quarters - q) < 1.0e-9) return name;
                if (std::abs (quarters - q * 1.5) < 1.0e-9) return juce::String ("dotted ") + name;
            }
            return {};
        }
        // A note's length in words: "6/64 (dotted 16th)", or in a tuplet "2/3 of a triplet 8th".
        juce::String lengthWords (const NoteEvent& n, int beatUnit)
        {
            const double place = tupletPlaceOf (n);
            if (place <= 0.0)
            {
                const auto name = noteValueName (n.length);
                return fractionText (n.length * 16.0) + "/64" + (name.isNotEmpty() ? " (" + name + ")" : juce::String());
            }
            const auto chain = tupletChain (n);
            double written = 0.0;
            tupletNormalOf (chain, chain.size() - 1, beatUnit, &written);
            const int count = chain.back().n;
            const juce::String kind = count == 3 ? "triplet" : count == 5 ? "quintuplet" : count == 6 ? "sextuplet"
                                    : count == 7 ? "septuplet" : juce::String (count) + "-tuplet";
            const auto value = noteValueName (written);
            const auto one = kind + " " + (value.isNotEmpty() ? value : "note");
            const double f = n.length / place;
            if (std::abs (f - 1.0) < 1.0e-6) return "1 " + one;
            return fractionText (f) + (f < 1.0 ? " of a " : " x ") + one;
        }
        // Long enough for `end`: 1, 2, 4 ... kMaxBars bars, as in the Length box (never shorter).
        void growInPowersOfTwo (Phrase& p, double end)
        {
            for (int bars : { 1, 2, 4, 8, 16, 32, 64, 128, 256, 512, 1024, kMaxBars })
                if (p.barStart (bars) >= end - 1.0e-9 || bars == kMaxBars)
                {
                    p.lengthBeats = std::max (p.lengthBeats, p.barStart (bars));
                    break;
                }
        }
    }

    // =======================================================================
    // TabView
    // =======================================================================
    float TabView::beatToX (double beat) const { return (float) (kTabLeft + beat * (double) pxPerBeat - viewX); }   // double: exact far into a long phrase

    double TabView::lineStep (double atBeat) const
    {
        for (double s : { 0.0625, 0.125, 0.25, 0.5, 1.0 })   // 1/64 .. 1/4
            if (s * pxPerBeat >= 24.0f) return s;   // finer lines only once they are well apart
        return pxPerBeat >= 5.0f ? 1.0 : proc.phrase.barBeats (proc.phrase.barAt (std::max (0.0, atBeat)));
    }

    double TabView::lineNext (double beat, int dir, double lineGap) const
    {
        // The grid line after (dir +1) or before (-1) this beat; lines count from each bar start (7/8: 0, 1, 2, 3, 3.5),
        // and every bar has its own time signature.
        const auto& p = proc.phrase;
        int barIndex = p.barAt (beat);
        double start = p.barStart (barIndex), bar = p.barBeats (barIndex), rel = beat - start;
        const double step = std::min (bar, lineGap > 0.0 ? lineGap : lineStep (beat));
        if (dir > 0)
            return std::min (start + (std::floor (rel / step + 1.0e-6) + 1.0) * step, start + bar);
        if (rel < 1.0e-6)
        {
            --barIndex;
            start = p.barStart (barIndex);
            bar = rel = p.barBeats (barIndex);
        }
        return start + std::max (0.0, std::ceil (rel / std::min (bar, step) - 1.0e-6) - 1.0) * std::min (bar, step);
    }

    double TabView::lengthNear (double want) const
    {
        // A plain note: its end goes to the nearest grid line you see (or a written tuplet's place), never before the
        // first line after its start. Finer lines (down to 64ths): zoom in. Zoomed out again, a length stays as it is.
        if (! lengthTuplet)
        {
            double end = snap (std::max (0.0, lengthStart + want));
            if (end <= lengthStart + 1.0e-9) end = lineNext (lengthStart, 1);
            return std::max (0.0625, end - lengthStart);
        }
        // A tuplet note: its own notes; zoomed in far enough to see them, their halves (down to its 64th), thirds and
        // sixths (2/3 of a triplet 8th). The sheet music writes a length between its places rounded (Notation).
        double best = lengthStep, gap = 1.0e9;
        for (double unit : { lengthStep, lengthStep / 2.0, lengthStep / 3.0, lengthStep / 4.0, lengthStep / 6.0, lengthStep / 8.0 })
        {
            if (unit < lengthShortest - 1.0e-12 || (unit < lengthStep && unit * pxPerBeat < 24.0f)) continue;   // finer: zoom in
            const double len = std::max (1.0, std::round (want / unit)) * unit;
            if (std::abs (len - want) < gap - 1.0e-12) { gap = std::abs (len - want); best = len; }
        }
        return best;
    }

    double TabView::snap (double beat) const
    {
        // The nearest grid line, counted from the bar start (bars of 7/8 are 3.5 beats), or a place of a written tuplet
        // (when its places are as far apart as the lines).
        const int barIndex = proc.phrase.barAt (beat);
        const double bar = proc.phrase.barBeats (barIndex), step = std::min (bar, lineStep (beat));
        const double start = proc.phrase.barStart (barIndex);
        double best = start + std::min (bar, std::round ((beat - start) / step) * step);
        for (const auto& n : proc.phrase.notes)
            for (const auto& t : tupletChain (n))   // groups inside groups too
                if (t.span / t.n * pxPerBeat >= 24.0f && beat >= t.from - step && beat <= t.from + t.span + step)
                    for (int k = 0; k <= t.n; ++k)
                        if (const double place = t.from + k * t.span / t.n; std::abs (place - beat) < std::abs (best - beat))
                            best = place;
        return std::max (0.0, best);
    }
    double TabView::xToBeat (float x) const    { return ((double) x + viewX - kTabLeft) / pxPerBeat; }

    int TabView::noteAt (juce::Point<float> p) const
    {
        const auto& notes = proc.phrase.notes;
        const float rowH = (getHeight() - kTabTop - kTabBottom) / (float) proc.instrument.numStrings();

        for (int i = (int) notes.size() - 1; i >= 0; --i)
        {
            const auto& n = notes[(size_t) i];
            const float x = beatToX (n.start);
            const float y = kTabTop + rowH * n.string;
            const float w = std::max (22.0f, (float) n.length * pxPerBeat);
            if (juce::Rectangle<float> (x, y, w, rowH).contains (p))
                return i;
        }
        return -1;
    }

    float TabView::rowHeight() const
    {
        return (getHeight() - kTabTop - kTabBottom) / (float) proc.instrument.numStrings();
    }

    std::vector<TabView::TupletBox> TabView::tupletBoxes() const
    {
        // One box per group (notes with the same N, span and start), over the string rows of its own notes only: a
        // triplet on one string next to straight notes on another (3 against 2) boxes just the triplet.
        // A group inside another gets a box of its own inside that one's.
        std::vector<TupletBox> boxes;
        const auto& notes = proc.phrase.notes;
        auto sameChain = [] (const std::vector<TupletGroup>& a, const std::vector<TupletGroup>& b)
        {
            if (a.size() != b.size()) return false;
            for (size_t k = 0; k < a.size(); ++k)
                if (! sameTupletGroup (a[k], b[k])) return false;
            return true;
        };
        for (int i = 0; i < (int) notes.size(); ++i)
        {
            const auto& n = notes[(size_t) i];
            if (n.string >= proc.instrument.numStrings()) continue;
            const auto chain = tupletChain (n);
            for (size_t level = 0; level < chain.size(); ++level)
            {
                const std::vector<TupletGroup> key (chain.begin(), chain.begin() + (long) level + 1);
                auto b = std::find_if (boxes.begin(), boxes.end(), [&] (const TupletBox& t) { return sameChain (t.chain, key); });
                if (b == boxes.end())
                {
                    TupletBox t;
                    t.n = chain[level].n;
                    t.low = t.high = n.string;
                    t.from = chain[level].from;
                    t.span = chain[level].span;
                    t.level = (int) level;
                    t.chain = key;
                    boxes.push_back (t);
                    b = boxes.end() - 1;
                }
                b->low = std::min (b->low, n.string);
                b->high = std::max (b->high, n.string);
                b->notes.push_back (i);
            }
        }
        // The number sits on the middle of the box's top edge; above the numbers of the groups inside it.
        const float rowH = rowHeight();
        const juce::FontOptions font (11.0f, juce::Font::bold);
        for (auto& b : boxes)
        {
            b.normal = tupletNormalOf (b.chain, (size_t) b.level, proc.phrase.meterAt (proc.phrase.barAt (b.chain.front().from)).beatUnit);
            b.label = tupletLabel (b.n, b.normal);
            int deeper = 0;
            for (const auto& o : boxes)
                if (o.level > b.level && sameChain (std::vector<TupletGroup> (o.chain.begin(), o.chain.begin() + b.level + 1), b.chain))
                    deeper = std::max (deeper, o.level - b.level);
            const float w = juce::GlyphArrangement::getStringWidth (font, b.label) + 8.0f;
            const float x0 = beatToX (b.from), x1 = beatToX (b.from + b.span);
            b.tag = { (x0 + x1 - w) * 0.5f, std::max (0.0f, kTabTop + rowH * b.low - 6.0f + 3.0f * b.level - 13.0f * deeper), w, 13.0f };
        }
        return boxes;
    }

    juce::Rectangle<float> TabView::selectionBox() const
    {
        const auto& notes = proc.phrase.notes;
        std::vector<int> chosen;
        for (int i : selection)
            if (i >= 0 && i < (int) notes.size() && notes[(size_t) i].string < proc.instrument.numStrings()) chosen.push_back (i);
        if (chosen.size() < 2) return {};
        std::sort (chosen.begin(), chosen.end());
        for (int level = 0; level < tupletDepth (notes[(size_t) chosen.front()]); ++level)
        {
            auto group = tupletGroupAt (proc.phrase, chosen.front(), level);
            std::sort (group.begin(), group.end());
            if (group == chosen) return {};   // exactly one group: its own box has the tag
        }
        double from = 1.0e9, to = 0.0;
        int low = 99, high = 0;
        for (int i : chosen)
        {
            const auto& n = notes[(size_t) i];
            from = std::min (from, n.start);
            to = std::max (to, n.start + n.length);
            low = std::min (low, n.string);
            high = std::max (high, n.string);
        }
        const float rowH = rowHeight();
        return { beatToX (from) - 2.0f, kTabTop + rowH * low + 1.0f, beatToX (to) - beatToX (from) + 4.0f, rowH * (high - low + 1) - 2.0f };
    }

    juce::Rectangle<float> TabView::selectionTag() const
    {
        // At the box's top left, kept in view while the box is (a long selection scrolled halfway).
        const auto box = selectionBox();
        if (box.isEmpty() || box.getRight() < 64.0f || box.getX() > (float) getWidth()) return {};
        return { std::max (box.getX(), 2.0f), box.getY() - 6.0f, 60.0f, 13.0f };
    }

    namespace
    {
        const juce::FontOptions kFlagFont (11.0f, juce::Font::bold);
        juce::String flagText (const GuitarLabProcessor& proc, int flag)
        {
            const auto name = proc.rhythmFlagName (flag);
            return proc.phrase.rhythms[(size_t) flag].name.empty() ? "Rhythm " + name : name;
        }
    }

    std::vector<juce::Rectangle<float>> TabView::rhythmFlags() const
    {
        // On the row between the chord names and the strings, the left edge on the rhythm's first beat. As wide as its
        // name; cut where the next flag starts.
        std::vector<juce::Rectangle<float>> flags;
        const auto& parts = proc.rhythmParts();
        for (size_t i = 0; i < parts.size() && i < proc.phrase.rhythms.size(); ++i)
        {
            const float x = beatToX (parts[i].start);
            float w = juce::GlyphArrangement::getStringWidth (kFlagFont, flagText (proc, (int) i)) + 18.0f;
            if (i + 1 < parts.size()) w = std::max (10.0f, std::min (w, beatToX (parts[i + 1].start) - x - 2.0f));
            flags.push_back ({ x, kChordsBottom, w, kTabTop - kChordsBottom });
        }
        return flags;
    }

    int TabView::rhythmFlagAt (juce::Point<float> p) const
    {
        const auto flags = rhythmFlags();
        for (int i = (int) flags.size(); --i >= 0;)
            if (flags[(size_t) i].contains (p)) return i;
        return -1;
    }

    void TabView::paint (juce::Graphics& g)
    {
        // The tab view keeps the colours it had before the Studio Dark look (owner's wish); only the notes are new.
        const juce::Colour viewBack { 0xff1f2229 }, gridCol { 0xff9aa0aa }, lineCol { 0xffd8d2c4 };
        g.fillAll (viewBack);

        const int strings = proc.instrument.numStrings();
        const float rowH = (getHeight() - kTabTop - kTabBottom) / (float) strings;
        const double length = proc.phrase.lengthBeats;
        const auto clip = g.getClipBounds();
        const double fromBeat = std::max (0.0, xToBeat ((float) clip.getX()) - 4.0);
        const double toBeat = std::min (length, xToBeat ((float) clip.getRight()) + 4.0);

        // Loop section: shaded, with a gold strip in the ruler
        const double ls = proc.loopStart.load(), le = proc.loopEnd.load();
        // Long spans are cut to what is shown: x stays small (drawing far outside the window can fail on Windows).
        auto shownX = [&clip] (float x) { return juce::jlimit ((float) clip.getX() - 4.0f, (float) clip.getRight() + 4.0f, x); };
        if (le > ls + 1e-6)
        {
            const float x0 = shownX (beatToX (ls)), x1 = shownX (beatToX (le));
            g.setColour (theme::accent.withAlpha (0.07f));
            g.fillRect (x0, kTabTop, x1 - x0, (float) getHeight() - kTabTop);
            g.setColour (theme::accent.withAlpha (0.45f));
            g.fillRect (x0, 0.0f, x1 - x0, kRulerH);
        }

        // Grid: by the zoom (finer lines as you zoom in), counted from each bar start; every bar by its time signature
        const auto& phrase = proc.phrase;
        const int labelEvery = std::max (1, (int) std::ceil (44.0 / (phrase.barBeats (phrase.barAt (fromBeat)) * pxPerBeat)));
        auto onGrid = [] (double b, double unit) { return std::abs (b / unit - std::round (b / unit)) < 1e-6; };
        // "7/8" in the ruler where a time signature starts (always on bar 1), big and in its own colour.
        auto meterText = [&] (int bar) -> juce::String
        {
            const auto m = phrase.meterAt (bar), before = phrase.meterAt (bar - 1);
            if (bar > 0 && m.sameAs (before)) return {};
            return juce::String (m.name());
        };
        const juce::FontOptions barFont (11.0f), meterFont (16.0f, juce::Font::bold);
        auto barText = [&] (int bar) -> juce::String
        {
            if (bar == 0 && phrase.pickupBeats > 0.0) return "Pickup";
            return (labelEvery == 1 ? "Bar " : "") + juce::String (phrase.barNumber (bar));
        };
        // "Tempo 140" where a tempo change starts (in orange, after the time signature).
        const juce::FontOptions tempoFont (12.0f, juce::Font::bold);
        auto tempoText = [&] (int bar) -> juce::String
        {
            for (const auto& t : phrase.tempos)
                if (t.bar == bar) return "Tempo " + juce::String ((int) std::lround (t.bpm));
            return {};
        };
        // Where the next label goes: after the bar number and the time signature (withTempo: and the tempo).
        auto afterLabels = [&] (int bar, bool withTempo)
        {
            const auto meter = meterText (bar), tempo = tempoText (bar);
            return 3.0f + juce::GlyphArrangement::getStringWidth (barFont, barText (bar)) + 6.0f
                 + (meter.isNotEmpty() ? juce::GlyphArrangement::getStringWidth (meterFont, meter) + 10.0f : 0.0f)
                 + (withTempo && tempo.isNotEmpty() ? juce::GlyphArrangement::getStringWidth (tempoFont, tempo) + 10.0f : 0.0f);
        };
        for (int bar = std::max (0, phrase.barAt (fromBeat)); phrase.barStart (bar) <= toBeat + 1e-9; ++bar)
        {
            const double s = phrase.barStart (bar), len = phrase.barBeats (bar), step = std::min (len, lineStep (s));
            for (double b = s; b < s + len - 1e-9 && b <= toBeat + 1e-9; b += step)
            {
                const bool barLine = b == s, beat = onGrid (b - s, 1.0);
                g.setColour (barLine ? gridCol.withAlpha (0.7f) : gridCol.withAlpha (beat ? 0.25f : 0.1f));
                g.drawVerticalLine ((int) beatToX (b), kTabTop, (float) getHeight());
            }
            const auto meter = meterText (bar), tempo = tempoText (bar);
            const bool waiting = proc.rhythmTempoAt (s);   // not used at the rhythm's tempo: grey, and only where there is room
            if (s < length && tempo.isNotEmpty() && ! (waiting && afterLabels (bar, true) > (float) len * pxPerBeat))
            {
                g.setColour (waiting ? theme::textDim.withAlpha (0.5f) : theme::root);
                g.setFont (tempoFont);
                g.drawText (tempo, juce::Rectangle<float> (beatToX (s) + afterLabels (bar, false), 0,
                                                           juce::GlyphArrangement::getStringWidth (tempoFont, tempo) + 4.0f, kRulerH),
                            juce::Justification::centredLeft);
            }
            if (s < length && (bar % labelEvery == 0 || meter.isNotEmpty() || tempo.isNotEmpty()))
            {
                g.setColour (theme::textDim);
                g.setFont (barFont);
                const float textW = juce::GlyphArrangement::getStringWidth (barFont, barText (bar));
                g.drawText (barText (bar), juce::Rectangle<float> (beatToX (s) + 3, 0, textW + 2.0f, kRulerH), juce::Justification::centredLeft);
                if (meter.isNotEmpty())
                {
                    g.setColour (theme::timeSig);
                    g.setFont (meterFont);
                    g.drawText (meter, juce::Rectangle<float> (beatToX (s) + 3 + textW + 6.0f, 0, juce::GlyphArrangement::getStringWidth (meterFont, meter) + 4.0f, kRulerH),
                                juce::Justification::centredLeft);
                }
            }
        }
        // Keys set for the sheet music: "Key: G" (or "Key: auto") at the bar where each part starts
        g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
        g.setColour (theme::accent);
        for (const auto& k : phrase.keys)
        {
            const double b = phrase.barStart (k.bar);
            if (b < fromBeat - phrase.barBeats (k.bar) || b > toBeat) continue;
            const float shift = std::max (48.0f, afterLabels (k.bar, true));
            g.drawText ("Key: " + juce::String (keyChoiceName (k)), juce::Rectangle<float> (beatToX (b) + shift, 0, 110, kRulerH),
                        juce::Justification::centredLeft);
        }

        // Chord names (chord timeline)
        g.setFont (juce::FontOptions (13.0f, juce::Font::bold));
        for (const auto& c : chords)
        {
            if (c.end < fromBeat || c.start > toBeat) continue;
            const float x0 = beatToX (c.start), x1 = beatToX (c.end);
            g.setColour (theme::accent.withAlpha (0.18f));
            g.fillRoundedRectangle (x0 + 1.0f, kRulerH + 1.0f, std::max (2.0f, x1 - x0 - 2.0f), kChordsBottom - kRulerH - 3.0f, 3.0f);
            g.setColour (theme::accent);
            g.drawText (juce::String (c.name), juce::Rectangle<float> (x0 + 4.0f, kRulerH, std::max (20.0f, x1 - x0 - 4.0f), kChordsBottom - kRulerH - 1.0f),
                        juce::Justification::centredLeft, true);
        }

        // Palm mute and let ring: sections above the strings, like a tab book.
        for (const bool palm : { false, true })
            for (const auto& s : markSections (proc.phrase, palm))
            {
                if (s.end < fromBeat || s.start > toBeat) continue;
                const juce::String word = palm ? "P.M." : "let ring";
                const juce::FontOptions font (11.0f, palm ? juce::Font::bold : juce::Font::italic);
                const float x0 = beatToX (s.start), x1 = beatToX (s.end) - 2.0f, my = kChordsBottom + (kTabTop - kChordsBottom) * 0.5f;
                const float tw = juce::GlyphArrangement::getStringWidth (font, word);
                g.setColour (theme::text.withAlpha (0.85f));
                g.setFont (font);
                g.drawText (word, juce::Rectangle<float> (x0, kChordsBottom, tw + 2.0f, kTabTop - kChordsBottom), juce::Justification::centredLeft, false);
                for (float dx = x0 + tw + 5.0f; dx + 3.0f <= x1; dx += 7.0f)
                    g.drawLine (dx, my, dx + 3.5f, my, 1.0f);
                if (x1 > x0 + tw + 8.0f) g.drawLine (x1, my - 3.0f, x1, my + 3.0f, 1.0f);   // where it ends
            }

        // String lines
        for (int s = 0; s < strings; ++s)
        {
            g.setColour (lineCol.withAlpha (0.75f));   // the string lines stand out from the grid
            g.drawHorizontalLine ((int) (kTabTop + rowH * (s + 0.5f)), shownX (beatToX (0)), shownX (beatToX (length)));
        }

        // Tuplet groups: a box over just their own notes (rows and time); the numbers go on top after the notes.
        const auto tuplets = tupletBoxes();
        for (const auto& b : tuplets)
        {
            if (b.from > toBeat || b.from + b.span < fromBeat) continue;
            const float x0 = shownX (beatToX (b.from)), x1 = shownX (beatToX (b.from + b.span));
            const auto r = juce::Rectangle<float> (x0, kTabTop + rowH * b.low + 1.0f, x1 - x0, rowH * (b.high - b.low + 1) - 2.0f)
                               .reduced (2.0f * b.level, 3.0f * b.level);   // inside the box of the group around it
            g.setColour (theme::timeSig.withAlpha (0.08f));
            g.fillRoundedRectangle (r, 4.0f);
            g.setColour (theme::timeSig.withAlpha (0.55f));
            g.drawRoundedRectangle (r, 4.0f, 1.0f);
        }

        // A rhythm to write into (Rhythm... with nothing selected): its blocks still to fill, a bar each just above the
        // strings and a faint line where each starts; the next one brighter.
        for (size_t k = 0; k < pendingSlots.size(); ++k)
        {
            const auto [at, len] = pendingSlots[k];
            if (at > toBeat || at + len < fromBeat) continue;
            const float x0 = shownX (beatToX (at)), x1 = shownX (beatToX (at + len));
            g.setColour (theme::accent.withAlpha (k == 0 ? 0.85f : 0.45f));
            g.fillRoundedRectangle (x0 + 1.0f, kTabTop - 7.0f, std::max (2.0f, x1 - x0 - 2.0f), 4.0f, 2.0f);
            g.setColour (theme::accent.withAlpha (k == 0 ? 0.4f : 0.2f));
            g.drawVerticalLine ((int) x0, kTabTop, (float) getHeight() - kTabBottom);
        }

        // Notes, one string row each: the label (fret and technique) in the top half, starting exactly where the note
        // starts, and the length bar in the bottom half, so a label never hides how long a note is. A label with no
        // room (the next note on its string starts first) is cut there. Zoomed far out: bars only, no text.
        const bool showText = pxPerBeat >= 14.0f;
        const auto& notes = proc.phrase.notes;
        std::vector<std::vector<double>> startsOn ((size_t) strings);   // note starts per string, to find the next one
        for (const auto& n : notes)
            if (n.string < strings) startsOn[(size_t) n.string].push_back (n.start);
        for (auto& v : startsOn) std::sort (v.begin(), v.end());
        for (int i = 0; i < (int) notes.size(); ++i)
        {
            const auto& n = notes[(size_t) i];
            if (n.string >= strings || n.start + n.length < fromBeat || n.start > toBeat) continue;

            const float x = beatToX (n.start);
            const float y = kTabTop + rowH * n.string;
            const float mid = y + rowH * 0.5f;                 // the string line
            const float w = (float) n.length * pxPerBeat;
            const bool marked = i == selected || isSelected (i);

            const float barTop = mid + 1.5f, barH = std::max (4.0f, rowH * 0.36f);
            g.setColour (marked ? theme::accent.withAlpha (0.9f) : n.accent ? theme::noteBar.brighter (0.7f) : theme::noteBar);
            g.fillRoundedRectangle (x, barTop, std::max (2.0f, w - 2.0f), barH, juce::jmin (3.0f, barH * 0.4f));
            // Tremolo picking: a small slash on the bar for every pick.
            if (n.tremolo > 0 && pxPerBeat / (float) n.tremolo >= 3.0f)
            {
                g.setColour ((marked ? theme::onAccent : theme::text).withAlpha (0.7f));
                for (double t = 0.0; t < n.length - 1.0e-9; t += 1.0 / n.tremolo)
                {
                    const float tx = x + (float) t * pxPerBeat + 2.0f;
                    g.drawLine (tx - 1.5f, barTop + barH - 1.0f, tx + 1.5f, barTop + 1.0f, 1.2f);
                }
            }
            if (! showText) continue;

            const auto text = juce::String (noteTabText (n, slideTargetFollows (proc.phrase, n)));
            const juce::FontOptions font (juce::jmin (16.0f, rowH * 0.5f), juce::Font::bold);
            const float tw = juce::GlyphArrangement::getStringWidth (font, text) + 3.0f;
            const auto& row = startsOn[(size_t) n.string];
            const auto next = std::upper_bound (row.begin(), row.end(), n.start + 1.0e-9);
            const float room = next == row.end() ? 1.0e6f : (float) (*next - n.start) * pxPerBeat - 2.0f;

            const auto labelArea = juce::Rectangle<float> (x, y, std::max (0.0f, std::min (tw, room)), mid - y);
            {
                juce::Graphics::ScopedSaveState keep (g);
                g.reduceClipRegion (labelArea.toNearestIntEdges());
                g.setColour (marked ? theme::accent : theme::text);
                g.setFont (font);
                g.drawText (text, labelArea.withWidth (tw), juce::Justification::bottomLeft, false);
            }

            // Accent: a > after the fret and the pick stroke (its bar is lighter too, for when there is no room).
            const float sign = juce::jmin (8.0f, rowH * 0.3f);
            const float accentX = tw + 1.0f + (n.pick == 1 || n.pick == 2 ? sign + 3.0f : 0.0f);
            if (n.accent && accentX + sign + 1.0f <= room)
            {
                g.setColour (marked ? theme::accent : theme::text);
                juce::Path mark;
                mark.startNewSubPath (x + accentX, mid - sign - 2.0f);
                mark.lineTo (x + accentX + sign, mid - sign * 0.5f - 2.0f);
                mark.lineTo (x + accentX, mid - 2.0f);
                g.strokePath (mark, juce::PathStrokeType (1.6f));
            }

            // Pick stroke, small, right after the fret (when there is room): an open box (down) or a V (up).
            if ((n.pick == 1 || n.pick == 2) && tw + juce::jmin (8.0f, rowH * 0.3f) + 2.0f <= room)
            {
                const float s = juce::jmin (8.0f, rowH * 0.3f);
                const float px = x + tw + 1.0f, py = mid - s - 2.0f;
                g.setColour (marked ? theme::accent : theme::text);
                juce::Path mark;
                if (n.pick == 1)
                {
                    mark.startNewSubPath (px, py + s);
                    mark.lineTo (px, py);
                    mark.lineTo (px + s, py);
                    mark.lineTo (px + s, py + s);
                }
                else
                {
                    mark.startNewSubPath (px, py);
                    mark.lineTo (px + s * 0.5f, py + s);
                    mark.lineTo (px + s, py);
                }
                g.strokePath (mark, juce::PathStrokeType (1.6f));
            }
        }

        // Tuplet numbers (click: the group's settings)
        const juce::FontOptions tagFont (11.0f, juce::Font::bold);
        g.setFont (tagFont);
        for (const auto& b : tuplets)
        {
            if (! b.tag.intersects (clip.toFloat())) continue;
            g.setColour (viewBack);
            g.fillRoundedRectangle (b.tag, 3.0f);
            g.setColour (theme::timeSig);
            g.drawRoundedRectangle (b.tag, 3.0f, 1.0f);
            g.drawText (b.label, b.tag, juce::Justification::centred, false);
        }
        // The selection (2+ notes): a dashed box with a "Rhythm..." tag (the step editor on them).
        if (const auto sel = selectionBox(); ! sel.isEmpty() && ! boxSelecting && sel.intersects (clip.toFloat()))
        {
            juce::Path outline, dashed;
            outline.addRoundedRectangle (sel.getIntersection (getLocalBounds().toFloat().expanded (4.0f)), 4.0f);
            const float dashes[] = { 4.0f, 3.0f };
            juce::PathStrokeType (1.0f).createDashedStroke (dashed, outline, dashes, 2);
            g.setColour (theme::accent.withAlpha (0.7f));
            g.fillPath (dashed);
            if (const auto tag = selectionTag(); ! tag.isEmpty())
            {
                g.setColour (viewBack);
                g.fillRoundedRectangle (tag, 3.0f);
                g.setColour (theme::accent);
                g.drawRoundedRectangle (tag, 3.0f, 1.0f);
                g.drawText ("Rhythm...", tag, juce::Justification::centred, false);
            }
        }

        // Box selection
        if (boxSelecting)
        {
            const auto box = juce::Rectangle<float> (boxStart, boxEnd).translated (-viewX, 0.0f)
                                 .getIntersection (getLocalBounds().toFloat().expanded (4.0f));
            g.setColour (theme::accent.withAlpha (0.12f));
            g.fillRect (box);
            g.setColour (theme::accent);
            g.drawRect (box, 1.0f);
        }

        // Rhythm on: a flag and a line where each rhythm starts; the one open in the Polyrhythm tab is bright
        const auto flags = rhythmFlags();
        for (int i = 0; i < (int) flags.size(); ++i)
        {
            const auto flag = flags[(size_t) i];
            if (flag.getRight() < 0.0f || flag.getX() > (float) getWidth()) continue;
            g.setColour (i == proc.phrase.openRhythm ? theme::rhythmMark : theme::rhythmMark.interpolatedWith (viewBack, 0.4f));
            g.fillRect (flag.getX() - 1.0f, kChordsBottom, 2.0f, (float) getHeight() - kChordsBottom);
            juce::Path shape;
            shape.startNewSubPath (flag.getX(), flag.getY());
            shape.lineTo (flag.getRight(), flag.getY());
            shape.lineTo (flag.getRight() - 6.0f, flag.getCentreY());
            shape.lineTo (flag.getRight(), flag.getBottom());
            shape.lineTo (flag.getX(), flag.getBottom());
            shape.closeSubPath();
            g.fillPath (shape);
            g.setColour (theme::background);
            g.setFont (kFlagFont);
            g.drawText (flagText (proc, i), flag.withTrimmedLeft (4.0f).withTrimmedRight (6.0f), juce::Justification::centredLeft, false);
        }

        // Cursor and playhead; the cursor's string (a typed fret number goes there) as a small box on its row
        g.setColour (theme::accent);
        g.fillRect (beatToX (cursor) - 1.0f, 0.0f, 2.0f, (float) getHeight());
        // Where Play starts (the last click), when writing has moved the cursor on: a small triangle at the top
        if (std::abs (playMark - cursor) > 1.0e-6)
        {
            const float mx = beatToX (playMark);
            juce::Path mark;
            mark.addTriangle (mx - 5.0f, 0.0f, mx + 5.0f, 0.0f, mx, 8.0f);
            g.fillPath (mark);
        }
        if (cursorString >= 0 && cursorString < strings)
            g.drawRoundedRectangle (beatToX (cursor) - 1.0f, kTabTop + rowH * cursorString + 2.0f, 16.0f, rowH - 4.0f, 3.0f, 1.5f);

        const double play = proc.playheadBeat.load();
        if (play >= 0)
        {
            g.setColour (theme::sounding);
            g.fillRect (beatToX (play) - 1.0f, 0.0f, 2.0f, (float) getHeight());
        }

        // A length drag: the length in words next to the note's end ("3/64 (dotted 32nd)", "2/3 of a triplet 8th").
        if (lengthDragging && dragged)
            for (const auto& n : notes)
                if (n.string == lengthString && std::abs (n.start - lengthStart) < 1.0e-9)
                {
                    const auto words = lengthWords (n, proc.phrase.meterAt (proc.phrase.barAt (n.start)).beatUnit);
                    const juce::FontOptions font (13.0f, juce::Font::bold);
                    const float w = juce::GlyphArrangement::getStringWidth (font, words) + 12.0f, h = 20.0f;
                    const float rowY = kTabTop + rowH * n.string;
                    auto r = juce::Rectangle<float> (beatToX (n.start + n.length) + 6.0f, rowY - h - 2.0f, w, h);
                    if (r.getY() < 0.0f) r.setY (rowY + rowH + 2.0f);
                    if (r.getRight() > (float) getWidth()) r.setX ((float) getWidth() - w - 2.0f);
                    g.setColour (theme::background.withAlpha (0.92f));
                    g.fillRoundedRectangle (r, 4.0f);
                    g.setColour (theme::accent);
                    g.drawRoundedRectangle (r, 4.0f, 1.0f);
                    g.setFont (font);
                    g.drawText (words, r, juce::Justification::centred, false);
                    break;
                }
    }

    // -----------------------------------------------------------------------
    // Sections
    // -----------------------------------------------------------------------
    int SectionStrip::sectionAt (float x) const
    {
        const double beat = tab.xToBeat (x);
        return beat < proc.phrase.lengthBeats ? proc.phrase.sectionAt (beat) : -1;
    }

    void SectionStrip::paint (juce::Graphics& g)
    {
        const float w = (float) getWidth(), h = (float) getHeight() - 4.0f;
        g.setColour (theme::panel);
        g.fillRoundedRectangle (0.0f, 0.0f, w, h, 4.0f);
        const auto& list = proc.phrase.sections;
        const juce::FontOptions font (13.0f, juce::Font::bold);
        g.setFont (font);
        if (list.empty() || list.front().at >= proc.phrase.lengthBeats)
        {
            g.setColour (theme::textDim);
            g.setFont (juce::FontOptions (12.0f));
            g.drawText ("+ Section: click over a bar to name a part of the song (Intro, Verse, Solo ...)",
                        juce::Rectangle<float> (10.0f, 0.0f, w - 20.0f, h), juce::Justification::centredLeft, true);
            return;
        }
        const double play = proc.playheadBeat.load();
        const int here = proc.phrase.sectionAt (play >= 0.0 ? play : tab.cursor);
        for (int i = 0; i < (int) list.size(); ++i)
        {
            if (list[(size_t) i].at >= proc.phrase.lengthBeats) break;
            // The first section's block has room before bar 1's line; cut to what is shown, so a long section keeps its name in view.
            const float x0 = std::max (0.0f, tab.beatToX (list[(size_t) i].at)), x1 = std::min (w, tab.beatToX (proc.phrase.sectionEnd (i)));
            if (x1 <= x0 + 1.0f) continue;
            const juce::Rectangle<float> block (x0, 0.0f, x1 - x0 - 1.5f, h);
            g.setColour (i == here ? theme::accent.withAlpha (0.32f) : theme::accent.withAlpha (0.12f));
            g.fillRoundedRectangle (block, 4.0f);
            g.setColour (theme::accent);
            g.fillRect (block.withWidth (2.0f));
            g.setColour (i == here ? theme::text : theme::accent);
            g.drawText (juce::String::fromUTF8 (list[(size_t) i].name.c_str()), block.withTrimmedLeft (8.0f), juce::Justification::centredLeft, true);
        }
    }

    void SectionStrip::mouseDown (const juce::MouseEvent& e)
    {
        const int hit = sectionAt (e.position.x);
        if (hit >= 0 && ! e.mods.isPopupMenu()) { if (onJump) onJump (hit); return; }
        if (onMenu) onMenu (hit, juce::jlimit (0.0, std::max (0.0, proc.phrase.lengthBeats - 1.0 / 64.0), tab.xToBeat (e.position.x)));
    }

    juce::String SectionStrip::getTooltip()
    {
        const int hit = sectionAt ((float) getMouseXYRelative().x);
        if (hit < 0)
            return "Sections\nName the parts of your song: click over the bar where a part starts and pick Intro, Verse, Chorus, Solo ... "
                   "or your own name. Each section goes on until the next one.";
        return "Section: " + juce::String::fromUTF8 (proc.phrase.sections[(size_t) hit].name.c_str())
             + "\nClick: go there. While it plays, Play jumps there too. With Loop section on, this section is the one that repeats.\n"
               "Right-click: loop it, rename it, move its start to the cursor, remove it, or start a new section at the bar under the mouse.";
    }

    void TabView::mouseDown (const juce::MouseEvent& e)
    {
        grabKeyboardFocus();
        dragged = false;
        if (! e.mods.isPopupMenu() && onTapClick && onTapClick()) return;   // Tap rhythm: the click is a tap

        // A tuplet's number, or the selection's "Rhythm..." tag: the step editor on its notes.
        if (! e.mods.isPopupMenu() && onTupletTag)
        {
            if (const auto tag = selectionTag(); tag.contains (e.position)) { onTupletTag (selection, tag.toNearestInt()); return; }
            for (const auto& b : tupletBoxes())
                if (b.tag.contains (e.position)) { onTupletTag (b.notes, b.tag.toNearestInt()); return; }
        }

        if (const int flag = rhythmFlagAt (e.position); flag >= 0)
        {
            if (e.mods.isPopupMenu()) { if (onRhythmFlag) onRhythmFlag (flag, rhythmFlags()[(size_t) flag].toNearestInt()); return; }
            flagDragging = flag;
            flagMoved = false;
            return;
        }

        // The ruler (bar numbers): drag to mark a section to loop.
        if (e.position.y < kRulerH && ! e.mods.isPopupMenu())
        {
            loopDragging = true;
            loopAnchor = snap (xToBeat (e.position.x));
            return;
        }

        const int hit = noteAt (e.position);
        if (e.mods.isPopupMenu())
        {
            // Right button: a drag moves the view left / right; a click (no drag) on a note deletes it (on release).
            panning = true;
            panHit = hit;
            panStartScreenX = e.getScreenX();
            if (onPan) onPan (0, true);
            return;
        }

        if (hit >= 0)
        {
            if (e.mods.isCommandDown() || e.mods.isCtrlDown())
            {
                // Ctrl + click: add to / take out of the selection
                if (isSelected (hit)) selection.erase (std::remove (selection.begin(), selection.end(), hit), selection.end());
                else                  selection.push_back (hit);
                selected = isSelected (hit) ? hit : (selection.empty() ? -1 : selection.back());
            }
            else if (isSelected (hit) && selection.size() > 1)
            {
                // A note of a selection (box drag, Ctrl + A): dragging moves the whole selection; a click selects only it.
                selected = hit;
                moveDragging = true;
                moveHit = hit;
                pressPoint = e.position;
                moveFirst = 1.0e9;   // the earliest selected note: it lands on the grid lines
                for (int i : selection)
                    if (i >= 0 && i < (int) proc.phrase.notes.size()) moveFirst = std::min (moveFirst, proc.phrase.notes[(size_t) i].start);
                if (onMoveDrag) onMoveDrag (0.0, 0, 0);
            }
            else
            {
                // A plain click selects just this note (also inside a box selection); dragging it changes its length.
                selection = { hit };
                selected = hit;
                lengthDragging = true;
                lengthChanged = false;
                pressPoint = e.position;
                // By the grid lines you see (finer when zoomed in); a tuplet note by its own unit, so it stays on its places.
                const auto& n = proc.phrase.notes[(size_t) hit];
                lengthTuplet = n.tuplet >= 2 && n.tupletSpan > 0.0;
                lengthStep = lengthTuplet ? tupletPlaceOf (n) : lineStep();   // inside a group inside a group: the inner one's
                lengthFromEnd = n.start + n.length;
                lengthShortest = shortestLengthOf (n, proc.phrase.meterAt (proc.phrase.barAt (n.start)).beatUnit);
                lengthString = n.string;
                lengthStart = n.start;
            }
            if (onSelect) onSelect (selected);
            if (onSelectionChanged) onSelectionChanged();
        }
        else
        {
            // Empty place: a click moves the cursor, a drag selects with a box.
            boxStart = boxEnd = e.position + juce::Point<float> (viewX, 0.0f);
            boxSelecting = true;
            beginDragAutoRepeat (30);   // the mouse held still past an edge keeps scrolling
        }
        repaint();
    }

    void TabView::mouseDrag (const juce::MouseEvent& e)
    {
        if (e.getDistanceFromDragStart() > 3) dragged = true;
        if (panning)
        {
            // Screen position: this view itself moves while the view scrolls.
            if (dragged && onPan)
            {
                setMouseCursor (juce::MouseCursor::DraggingHandCursor);
                onPan (e.getScreenX() - panStartScreenX, false);
            }
            return;
        }
        if (flagDragging >= 0)
        {
            if (! dragged || flagDragging >= (int) proc.phrase.rhythms.size()) return;
            const double at = juce::jlimit (0.0, std::max (0.0, proc.phrase.lengthBeats - 1.0 / 64.0), snap (xToBeat (e.position.x)));
            if (std::abs (at - proc.phrase.rhythms[(size_t) flagDragging].at) > 1.0e-9)
            {
                if (! flagMoved) proc.rememberStep (1);   // one Undo step for the whole drag
                flagMoved = true;
                proc.moveRhythm (flagDragging, at);
            }
            repaint();
            return;
        }
        if (loopDragging)
        {
            if (! dragged) return;
            const double at = snap (xToBeat (e.position.x));
            proc.loopStart = std::min (loopAnchor, at);
            proc.loopEnd = std::max (std::min (loopAnchor, at) + lineStep(), std::max (loopAnchor, at));
            if (onLoopChanged) onLoopChanged();
            repaint();
        }
        else if (boxSelecting)
        {
            // Near or past the left / right edge: the view scrolls that way, so the box can reach notes out of view.
            // This view stays at the viewport's left, so the mouse keeps its place here while the tab moves under it.
            if (auto* vp = findParentComponentOfClass<juce::Viewport>(); vp != nullptr && dragged)
            {
                const auto p = e.getEventRelativeTo (vp).position;
                vp->autoScroll ((int) p.x, vp->getHeight() / 2, 24, 40);
            }
            boxEnd = e.position + juce::Point<float> (viewX, 0.0f);
            repaint();
        }
        else if (lengthDragging && dragged && onLengthDrag)
        {
            // Right = longer, left = shorter. Up / down does nothing.
            const auto pressed = std::find_if (proc.phrase.notes.begin(), proc.phrase.notes.end(), [this] (const NoteEvent& m)
                                               { return m.string == lengthString && std::abs (m.start - lengthStart) < 1.0e-9; });
            if (pressed != proc.phrase.notes.end())
            {
                // The end moves with the mouse, as far as the mouse moved (from where it was at the press), to the
                // nearest length the note can have. Measured from the note's real end, so a clamp (the next note, the
                // shortest length) never pushes it off.
                const double target = lengthStart + lengthNear (lengthFromEnd - lengthStart + (e.position.x - pressPoint.x) / pxPerBeat);
                repaint();   // the length label follows
                if (const double delta = target - (pressed->start + pressed->length); std::abs (delta) > 1.0e-9)
                {
                    onLengthDrag (delta, ! lengthChanged);
                    lengthChanged = true;
                }
            }
        }
        else if (moveDragging && dragged && onMoveDrag)
        {
            // Across = grid steps in time (by the zoom), up / down = to other strings (same frets).
            const float rowH = (getHeight() - kTabTop - kTabBottom) / (float) proc.instrument.numStrings();
            const double beats = snap (moveFirst + (e.position.x - pressPoint.x) / pxPerBeat) - moveFirst;
            onMoveDrag (beats, (int) std::lround ((e.position.y - pressPoint.y) / rowH), 1);
        }
    }

    void TabView::mouseUp (const juce::MouseEvent& e)
    {
        lengthDragging = false;
        if (flagDragging >= 0)
        {
            const int flag = std::exchange (flagDragging, -1);
            if (! dragged && onRhythmFlag)
                if (const auto flags = rhythmFlags(); flag < (int) flags.size()) onRhythmFlag (flag, flags[(size_t) flag].toNearestInt());
            return;
        }
        if (moveDragging)
        {
            moveDragging = false;
            if (dragged)
            {
                if (onMoveDrag) onMoveDrag (0.0, 0, 2);
            }
            else if (moveHit >= 0 && moveHit < (int) proc.phrase.notes.size())
            {
                selection = { moveHit };
                selected = moveHit;
                playMark = proc.phrase.notes[(size_t) moveHit].start;
                boxSelected = false;
                if (onSelect) onSelect (selected);
                if (onSelectionChanged) onSelectionChanged();
            }
            repaint();
            return;
        }
        if (panning)
        {
            panning = false;
            setMouseCursor (juce::MouseCursor::NormalCursor);
            if (! dragged && panHit >= 0 && onDelete) onDelete (panHit);
            return;
        }
        if (loopDragging)
        {
            loopDragging = false;
            if (! dragged)
            {
                // A click on the ruler (no drag) ends the loop.
                proc.loopStart = 0.0;
                proc.loopEnd = 0.0;
                if (onLoopChanged) onLoopChanged();
            }
            repaint();
            return;
        }
        if (! boxSelecting) return;
        boxSelecting = false;

        if (! dragged)
        {
            selection.clear();
            selected = -1;
            if (onSelect) onSelect (-1);
            if (onSelectionChanged) onSelectionChanged();
            // Alt + click: exactly there, no snapping.
            const double at = xToBeat (e.position.x);
            cursor = juce::jlimit (0.0, std::max (0.0, proc.phrase.lengthBeats - 1.0 / 64.0), e.mods.isAltDown() ? at : snap (at));
            playMark = cursor;
            boxSelected = false;
            // The string row clicked: a fret number typed now is written there.
            const float rowH = (getHeight() - kTabTop - kTabBottom) / (float) proc.instrument.numStrings();
            cursorString = e.position.y >= kTabTop ? juce::jlimit (0, proc.instrument.numStrings() - 1, (int) ((e.position.y - kTabTop) / rowH)) : -1;
            if (onCursorMoved) onCursorMoved();
            repaint();
            return;
        }

        // Every note touched by the box
        const auto box = juce::Rectangle<float> (boxStart, boxEnd).translated (-viewX, 0.0f);
        const float rowH = (getHeight() - kTabTop - kTabBottom) / (float) proc.instrument.numStrings();
        if (! (e.mods.isCommandDown() || e.mods.isCtrlDown())) selection.clear();
        for (int i = 0; i < (int) proc.phrase.notes.size(); ++i)
        {
            const auto& n = proc.phrase.notes[(size_t) i];
            const juce::Rectangle<float> r (beatToX (n.start), kTabTop + rowH * n.string, std::max (8.0f, (float) n.length * pxPerBeat), rowH);
            if (r.intersects (box) && ! isSelected (i)) selection.push_back (i);
        }
        // Play starts at the selection's first note.
        boxSelected = ! selection.empty();
        if (! selection.empty())
        {
            playMark = proc.phrase.lengthBeats;
            for (int i : selection)
                if (i >= 0 && i < (int) proc.phrase.notes.size()) playMark = std::min (playMark, proc.phrase.notes[(size_t) i].start);
        }
        selected = selection.empty() ? -1 : selection.front();
        if (onSelect) onSelect (selected);
        if (onSelectionChanged) onSelectionChanged();
        repaint();
    }

    void TabView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
    {
        // Ctrl + wheel = zoom. The wheel never moves the tab view sideways (the scroll bar and right-button drag do):
        // it goes past the tab view's own viewport to the page, which scrolls up and down.
        if ((e.mods.isCommandDown() || e.mods.isCtrlDown()) && onZoom)
            onZoom (w.deltaY > 0 ? 1.25f : 0.8f, std::max (0.0, xToBeat (e.position.x)), e.position.x);
        else if (auto* panel = findParentComponentOfClass<PhrasePanel>())
            panel->mouseWheelMove (e.getEventRelativeTo (panel), w);
    }

    juce::String TabView::getTooltip()
    {
        const auto mouse = getMouseXYRelative().toFloat();
        if (selectionTag().contains (mouse))
            return "Rhythm...\nClick (or Ctrl + R) for the step editor on the selected notes: split beats into triplets, 5s, 7s "
                   "..., tuplets inside tuplets, rests. Only the selected notes change: other strings stay where they are, so "
                   "one string can play a tuplet against straight notes on another. One Ctrl + Z takes it back.";
        for (const auto& b : tupletBoxes())
            if (b.tag.contains (mouse))
                return "Tuplet " + b.label + (b.level > 0 ? " (inside a tuplet)" : "") + "\n" + juce::String (b.n) + " notes in the time of "
                     + juce::String (b.normal) + (b.level > 0 ? " notes of the tuplet around it" : "")
                     + ". The box shows which notes belong to it (only their strings); a tuplet inside it is a box inside the box.\n"
                       "Click the number: the step editor (Rhythm...) on its notes, to change or undo it (Alt + right click "
                       "= one part fewer).";
        if (const int flag = rhythmFlagAt (mouse); flag >= 0)
            return "Rhythm: " + proc.rhythmFlagName (flag) + "\nThis rhythm plays with the tab from here on, from its first hit, "
                   "up to the next flag. The tab has its tempo there.\n"
                   "Click: change it, choose another rhythm, or add one for another part of the song.\n"
                   "Drag left or right: move it (it goes to the grid lines you see: zoom in for finer ones).\n"
                 + juce::String (flag == proc.phrase.openRhythm ? "Bright pink = the one the Polyrhythm tab shows and edits."
                                                                : "The Polyrhythm tab shows another one now (the bright pink flag).")
                 + " The Rhythm switch in the bar above turns them all off.";
        if (mouse.y >= kChordsBottom && mouse.y < kTabTop)
            return "Palm mute / let ring\n'P.M. - - -' and 'let ring - - -' show the sections of palm-muted and let-ring notes, "
                   "like in a tab book. To change them, select notes and switch Palm mute or Let ring on or off.";
        if (mouse.y >= kRulerH && mouse.y < kChordsBottom)
        {
            const double beat = xToBeat (mouse.x);
            for (const auto& c : chords)
                if (beat >= c.start && beat < c.end)
                    return "Chord: " + juce::String (c.name) + "\n" + juce::String (c.meaning)
                         + "\n\nThe chord names are found from the notes (strummed chords, and arpeggios over 3+ strings). "
                           "'To Reharm Lab' sends them there, to try other chords.";
            return "Chords\nThe chords of the phrase, found from its notes. Single-note melodies have no chord name.";
        }
        if (mouse.y < kRulerH)
            return "Ruler\nDrag here to mark a section (gold). With 'Loop section' on, Play repeats only that section, "
                   "so you can practise one part again and again. Click the ruler once to end the loop.";

        const int hit = noteAt (mouse);
        if (hit >= 0)
        {
            const auto& n = proc.phrase.notes[(size_t) hit];
            return "Note: string " + juce::String (n.string + 1) + ", fret " + juce::String (n.fret)
                 + " (" + juce::String (midiNoteName (soundingNote (n, proc.instrument))) + ")\n"
                 + "Starts at beat " + juce::String (n.start + 1.0, 2) + ", length " + juce::String (n.length, 2) + " beats\n"
                 + "Technique: " + juce::String (techniqueName (n.technique)) + (n.palmMute ? "   Palm mute" : "")
                 + (n.letRing ? "   Let ring" : "") + (n.accent ? "   Accent" : "") + "   Velocity: " + juce::String (n.velocity)
                 + (n.pick == 1 ? "   Pick: down stroke" : n.pick == 2 ? "   Pick: up stroke" : "")
                 + (n.tremolo > 0 ? "   Tremolo picking: " + juce::String (n.tremolo) + " picks a beat" : juce::String()) + "\n"
                 + "Click to select just this note: the controls above show its settings, so you can change them, and the "
                   "notes you write next use them too. Press and drag right = longer, left = shorter (by the "
                   "grid lines you see: zoom in for finer steps, down to a 64th; a tuplet note by one of its tuplet notes). When it is part of a selection (box drag, Ctrl + A), press and drag moves the whole "
                   "selection: across = in time (by the grid lines you see), up / down = to other strings (same fret numbers); the notes it "
                   "lands on are cut or removed, one Ctrl + Z takes it all back. Ctrl + click adds it to the selection. "
                   "Right-click to delete it (right-click and drag moves the view instead).";
        }

        return "Phrase (tab view)\n"
               "Each row is a string, highest string on top, exactly like guitar tab. Time goes to the right.\n"
               "Yellow line = write cursor (new notes go here). Green line = playback position. Gold = loop section.\n"
               "Click an empty place to move the cursor: it snaps to the grid lines you see (zoom in for finer ones, down to "
               "1/64; written tuplets have their own places); Alt + click = exactly there, no snapping. "
               "Click a note to select and edit it; Ctrl + click to select more; "
               "drag on an empty place to select every note in a box (at the left / right edge the view scrolls). Right-click a note to delete it.\n"
               "Right-click and drag: moves the view left and right. Ctrl + mouse wheel: zoom (mouse in the left half: the "
               "left edge stays; in the right half: the right edge stays).\n"
               "Keys: Delete = delete, Ctrl+C / Ctrl+X / Ctrl+V = copy / cut / paste (at the cursor), Ctrl+A = select all, "
               "Shift+D / Shift+A = select every note right / left of the selection (it stays selected, with the notes "
               "starting with it; on all strings), or of the cursor when nothing is selected, "
               "Left / Right = move to the next grid line you see (Shift: 64ths, Alt: 16ths), Ctrl + Left / Right = shorter / "
               "longer to the next grid line (zoom in for finer steps), Up / Down = one half step higher / lower, "
               "Shift + Up / Down = same pitch on the next string, Ctrl+Z = undo. Ctrl + mouse wheel = zoom.\n"
               "Tuplets: a box over a tuplet's notes, its number on top (click: the step editor on them). Selected notes get a "
               "'Rhythm...' tag (or Ctrl + R): triplets, 5s, 7s, tuplets inside tuplets, rests. Only the chosen notes change, so "
               "one string can play a tuplet against another.\n"
               "Type a fret number with notes selected (click, box, Ctrl + A): they all go to that fret on their own string (two "
               "digits typed quickly = frets 10 to 24). With nothing selected: click an empty place on a string's row (a small box "
               "marks it), then type a fret number: a note is written there and the cursor moves on one Step (also with Write mode off).\n"
               "Symbols: h = hammer-on, p = pull-off, t = tap, PM = palm mute, x = dead note, <12> = natural harmonic, "
               "PH = pinch harmonic, b2 = bend 2 semitones, pb = pre-bend, r = release, / and \\ = slides, ~ = vibrato, > = accent (its bar is lighter too).";
    }

    // =======================================================================
    // DragMidiArea
    // =======================================================================
    void DragMidiArea::paint (juce::Graphics& g)
    {
        auto r = getLocalBounds().toFloat().reduced (1.0f);
        g.setColour (theme::panelLight);
        g.fillRoundedRectangle (r, 4.0f);
        g.setColour (theme::accent);
        g.drawRoundedRectangle (r, 4.0f, 1.0f);
        g.setFont (juce::FontOptions (13.0f));
        g.drawText ("Drag MIDI to DAW", r, juce::Justification::centred);
    }

    void DragMidiArea::mouseDrag (const juce::MouseEvent& e)
    {
        if (dragging || e.getDistanceFromDragStart() < 6 || ! makeFile)
            return;

        dragging = true;
        const auto file = makeFile();
        if (file.existsAsFile())
            juce::DragAndDropContainer::performExternalDragDropOfFiles ({ file.getFullPathName() }, false, this);
    }

    // =======================================================================
    // PhrasePanel
    // =======================================================================
    PhrasePanel::PhrasePanel (GuitarLabProcessor& p, FretboardComponent& b)
        : proc (p), board (b), tab (p)
    {
        auto label = [this] (juce::Label& l, const juce::String& text, const juce::String& tip)
        {
            l.setText (text, juce::dontSendNotification);
            l.setTooltip (tip);
            l.setJustificationType (juce::Justification::centredRight);
            addAndMakeVisible (l);
        };

        auto slider = [this] (juce::Slider& s, double lo, double hi, double step, double value, const juce::String& suffix, const juce::String& tip)
        {
            s.setSliderStyle (juce::Slider::LinearHorizontal);
            s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 52, 20);
            s.setRange (lo, hi, step);
            s.setValue (value, juce::dontSendNotification);
            s.setTextValueSuffix (suffix);
            s.setTooltip (tip);
            s.onValueChange = [this] { applyControlsToSelected(); };
            addAndMakeVisible (s);
        };

        // --- Write mode ---
        writeToggle.setTooltip ("Write mode\n"
            "Off: clicking the fretboard only plays the note (and sends it to MIDI out right away).\n"
            "On: each click ALSO writes the note into the phrase at the yellow cursor, using the technique and vibrato "
            "settings below (Bend up / down, Slide up / down: press them before the next note). Notes you play on the real guitar are written the same way (while this tab is "
            "open and Record guitar is off). Meanwhile Poly tracking listens like Mono: the notes come one at a time, "
            "and Mono does not take a note's overtones for extra notes. It goes back to Poly by itself.\n"
            "A click always writes one note and moves the cursor on one Step.\n"
            "Press and DRAG on the neck: up = a bend (the neck shows how much: 1/2, full, 1 1/2...; drag back toward the start "
            "for a release); down = the pitch goes down (written as a pre-bend released: fretted lower, starting at the "
            "pitch you clicked); sideways to another fret = a slide to that fret. One drag can chain them: slide to 9, push "
            "up for a bend, let it down, slide back... It is written when you let go.\n"
            "Shift + click collects notes (blue rings); when you let go of Shift they are written all at once as a chord and "
            "the cursor moves on one Step (like Add chord). Shift + press a note and DRAG: that note bends or slides inside "
            "the chord while the others ring on (an oblique bend: hold the B string, bend the G string a whole step).\n"
            "Guitar: melody / chord (next to Add chord) chooses whether the cursor moves on after each note from the real guitar.\n"
            "Backspace or Delete: with notes you selected in the tab view (click, box drag, Ctrl + A), deletes them. Otherwise "
            "removes the notes in the step before the cursor (all strings), shortens notes that ring "
            "into it (taking back a bend written there) and moves the cursor back one Step.\n"
            "Replace and insert: click a written note in the tab view, then play: your note replaces it (same spot and "
            "length). The notes you play after it are inserted: everything after them, on all strings, moves to the right "
            "(Enter inserts a rest). Click an empty place in the tab view to stop inserting.");
        writeToggle.onClick = [this]
        {
            insertMode = false;
            if (! writeToggle.getToggleState())
            {
                tab.selection.clear();   // so the settings panel no longer changes notes either
                tab.selected = -1;
                tab.repaint();
            }
            showWriteState();
        };
        addAndMakeVisible (writeToggle);

        directionBox.addItem ("Guitar: melody", 1);
        directionBox.addItem ("Guitar: chord", 2);
        directionBox.setSelectedId (1, juce::dontSendNotification);
        directionBox.setTooltip ("Guitar notes (Write mode)\n"
            "For notes you play on the REAL guitar. Fretboard clicks always move the cursor (use Shift + click and "
            "Add chord for a chord there).\n"
            "Melody: each guitar note is written at the cursor, then the cursor moves on one Step.\n"
            "Chord: the guitar notes stay on the cursor's beat and stack into one chord, so you can play a chord one "
            "note at a time. A new note never replaces another: a note whose string is already used on that beat goes "
            "to another string with the same pitch. Press Enter or 'Next step' when the chord is complete.");
        addAndMakeVisible (directionBox);

        nextStepButton.setTooltip ("Next step (Enter)\n"
            "Moves the cursor on by one step. Use it after a chord played on the guitar with 'Guitar: chord', or to "
            "leave a rest.");
        nextStepButton.onClick = [this] { nextStep(); };
        addAndMakeVisible (nextStepButton);

        // --- Step ---
        label (stepLabel, "Step", "Step length\nHow long each written note is, and how far the cursor moves after each note "
                                  "(the next note starts where this one ends). Also how far Backspace goes back. (Longer / Shorter and < > go by the grid you see.)\n"
                                  "1/8 = half a beat. 1/32 and 1/64 = very fast runs and trills. 1 bar = a whole bar of the time signature.\n"
                                  "Triplets, 5s, 7s ...: Rhythm... (Ctrl + R) with nothing selected = a rhythm to write into.\n"
                                  "With notes selected in the tab view (box drag, Ctrl + click, Ctrl + A): changing the Step "
                                  "changes them too, by new Step / old Step. 1/8 to 1/16 = the part plays in half the time (twice "
                                  "as fast), 1/8 to 1/4 = twice as slow; the notes after it move along. One Ctrl + Z takes it back.");
        for (auto [name, id] : { std::pair { "1/64", 8 }, { "1/32", 7 }, { "1/16", 1 }, { "1/8", 2 }, { "1/4", 4 }, { "1/2", 5 }, { "1 bar", 6 } })
            stepBox.addItem (name, id);
        stepBox.setSelectedId (2, juce::dontSendNotification);
        stepBox.setTooltip (stepLabel.getTooltip());
        stepBox.onChange = [this]
        {
            // With notes selected by hand (a box, Ctrl + click, Ctrl + A): they play new Step / old Step as long.
            auto beatsOf = [this] (int id) { id = juce::jlimit (1, 10, id); return id == 6 ? barLengthAt (proc.phrase, tab.cursor) : kStepBeats[id - 1]; };
            const int before = stepIdBefore;
            stepIdBefore = stepBox.getSelectedId();
            if (before > 0 && before != stepIdBefore && selectionByHand && tab.selection.size() >= 2)
                scaleSelection (beatsOf (stepIdBefore) / beatsOf (before));
            tab.repaint();
        };
        addAndMakeVisible (stepBox);

        rhythmButton.setTooltip ("Rhythm... (Ctrl + R): triplets, tuplets, any rhythm\n"
                                 "The step editor (the same as in the Polyrhythm & Polymeter tab) in a window next to the tab view.\n"
                                 "On selected notes: their rhythm as blocks. Alt + click a beat to split it into even parts (3 = a "
                                 "triplet, 5, 7 ... up to 31), a part again for a tuplet inside a tuplet; click a note = a rest. With "
                                 "Notes in order on, the notes move into the new places one after another (make a beat 3 parts and "
                                 "the next 3 notes are a triplet). The notes keep their pitches and follow at once; one Ctrl + Z takes "
                                 "it all back.\n"
                                 "With nothing selected: a rhythm to write into from the cursor (split the beat in 3, Done, then "
                                 "play or type 3 notes = a triplet).");
        rhythmButton.onClick = [this] { showRhythmEditor (selectionByHand ? selectedIndices() : std::vector<int> {}); };
        addAndMakeVisible (rhythmButton);

        // --- Bars ---
        label (barsLabel, "Length", "Phrase length\nHow many bars (of the time signature) the phrase has. The phrase loops over this length "
                                    "when it plays in the DAW. Notes past the end are not played.\n"
                                    "Up to 2048 bars (about 68 minutes of 4/4 at 120 BPM, 27 at 300 BPM). Recording your guitar makes it longer by itself "
                                    "when the take needs it.");
        for (int bars : { 1, 2, 4, 8, 16, 32, 64, 128, 256, 512, 1024, kMaxBars })
            barsBox.addItem (juce::String (bars) + (bars == 1 ? " bar" : " bars"), bars);
        barsBox.setTooltip (barsLabel.getTooltip());
        barsBox.onChange = [this]
        {
            if (loadingControls) return;
            pushUndo();
            proc.phrase.lengthBeats = proc.phrase.barStart (barsBox.getSelectedId() + (proc.phrase.pickupBeats > 0.0 ? 1 : 0));   // full bars (+ the pickup)
            commit();
        };
        addAndMakeVisible (barsBox);

        pickupBox.setTooltip ("Pickup (upbeat)\nA short first bar: the music starts before the first strong beat, like "
            "'Hap-py | BIRTH-day'. Pick how long it is (the end of a bar of the first time signature).\n"
            "It is shown as 'Pickup' in the ruler and numbered 0 in the sheet music, so the first full bar is bar 1. The "
            "metronome counts it as the last beats of a bar; Length counts the full bars after it.\n"
            "Changing it moves every note along, so the music keeps its place in its bars (the pickup's notes stay just "
            "before bar 1). It cannot be shorter than the notes already in the first bar.");
        pickupBox.onChange = [this]
        {
            if (loadingControls) return;
            const double beats = (pickupBox.getSelectedId() - 1) * pickupStep;
            pushUndo();
            if (! proc.phrase.setPickup (beats))
            {
                proc.dropLastStep();
                refresh();
                statusLabel.setText ("Pickup: the first bar has notes before where that pickup would start. Move or delete them first.",
                                     juce::dontSendNotification);
                return;
            }
            commit();
            statusLabel.setText (beats > 0.0 ? "Pickup set: the first full bar is bar 1." : "No pickup: bar 1 is a full bar again.",
                                 juce::dontSendNotification);
        };
        addAndMakeVisible (pickupBox);

        // --- Time signature (the phrase) ---
        label (timeLabel, "Time", "Time signature (from the cursor's bar on)\nBeats per bar: 4/4, 3/4 (waltz), 6/8 (two groups of "
                                  "three 8ths), 7/8 (2 + 2 + 3) ...\nIt is set from the bar the cursor is in, until the next change, "
                                  "so a song can go 4/4 - 7/8 - 4/4. Every part has its own.\nIt sets the bar lines here, the metronome and count-in, 'Chord: next bar', "
                                  "and every export (sheet music, tab, MusicXML, Guitar Pro, MIDI). The ruler shows '7/8' where "
                                  "a time signature starts.\nThe notes of that part keep their place in time (it gets more bars "
                                  "when they no longer fit); the parts after it move along, so they keep their bars.");
        {
            const auto& times = timeChoices();
            for (int i = 0; i < (int) times.size(); ++i)
            {
                if (i == 0 || times[(size_t) i].unit != times[(size_t) i - 1].unit)
                    timeBox.addSectionHeading (times[(size_t) i].unit == 4 ? "Quarter-note beats" : times[(size_t) i].unit == 2 ? "Half-note beats"
                                               : times[(size_t) i].unit == 8 ? "8th-note beats" : "16th-note beats");
                timeBox.addItem (juce::String (times[(size_t) i].beats) + "/" + juce::String (times[(size_t) i].unit), i + 1);
            }
        }
        timeBox.setTooltip (timeLabel.getTooltip());
        // A new time signature (or grouping) from the cursor's bar on.
        auto setMeter = [this] (int beats, int unit, std::vector<int> groups)
        {
            const int bar = proc.phrase.barAt (tab.cursor);
            pushUndo();
            const double inBar = tab.cursor - proc.phrase.barStart (bar);
            proc.phrase.setMeterFrom (bar, beats, unit, std::move (groups));
            tab.cursor = proc.phrase.barStart (bar) + std::min (inBar, proc.phrase.barBeats (bar) - 1.0e-6);
            commit();
            statusLabel.setText ("Time " + juce::String (proc.phrase.meterAt (bar).name()) + " from bar " + juce::String (proc.phrase.barNumber (bar))
                                 + (proc.phrase.meters.empty() ? "." : " until the next change."), juce::dontSendNotification);
        };
        timeBox.onChange = [this, setMeter]
        {
            if (loadingControls) return;
            const auto& times = timeChoices();
            const auto& t = times[(size_t) juce::jlimit (1, (int) times.size(), timeBox.getSelectedId()) - 1];
            setMeter (t.beats, t.unit, {});
        };
        addAndMakeVisible (timeBox);

        groupsBox.setTooltip ("Groups (how the bar is counted)\nHow the beats of the time signature at the cursor are grouped: "
            "7/8 can be 2+2+3 (the usual), 2+3+2 or 3+2+2; 9/8 can be 3+3+3 or 2+2+2+3 ...\n"
            "It sets the beaming and the rhythm in the sheet music, where the metronome clicks (on each group, the first "
            "accented) and MusicXML's time signature (3+2+2 / 8). Like Time, it is from the cursor's bar on.");
        groupsBox.onChange = [this, setMeter]
        {
            if (loadingControls) return;
            const auto m = proc.phrase.meterAt (proc.phrase.barAt (tab.cursor));
            const int id = groupsBox.getSelectedId();
            setMeter (m.beatsPerBar, m.beatUnit, id >= 2 && id - 2 < (int) groupChoices.size() ? groupChoices[(size_t) id - 2] : std::vector<int> {});
        };
        addAndMakeVisible (groupsBox);

        // --- Bars from: the rhythm's time signatures and groups ---
        label (barsFromLabel, "Bars from", "Bars from\nWhere the time signatures and groups of the tab come from while the Rhythm switch is on.\n"
                                "My own: the ones you set with Time and Groups.\n"
                                "The rhythm: from the pink flag on, every cycle of the Polyrhythm tab becomes a bar (or the bars of the first layer that plays bars of different lengths): "
                                "7/8, 5/16, 7/8 9/8 in turn ... When every layer has its own length, the first heard layer's loop is the bar.\n"
                                "Layer 1, 2 ...: one loop of that layer is a bar, so you can count along with it.\n"
                                "The groups follow where the layer hits: 1 - - 2 - - 3 - over 4 beats gives 8/8 (3+3+2), 2 even hits in 3 beats give 6/8.\n"
                                "Your notes stay where they are in time: only the bar lines, the metronome and count-in, the bar numbers and the "
                                "files follow the new bars. A change in the Polyrhythm tab or of the flag changes them at once. "
                                "Turn Rhythm off (or pick My own) and your own bars are back.");
        barsFromBox.setTooltip (barsFromLabel.getTooltip());
        barsFromBox.onChange = [this] { if (! loadingControls) barsFromChanged(); };
        addAndMakeVisible (barsFromBox);

        // --- Rhythm volume ---
        label (rhythmVolumeLabel, "Rhythm volume", "Rhythm volume\nHow loud the rhythm is under your tab (the Rhythm switch), against the tab itself.\n"
                                "100 % = as loud as in the Polyrhythm tab. It works for every rhythm of the song at once; the Volume in the "
                                "Polyrhythm tab sets one rhythm. It also changes how hard its MIDI notes are.\n"
                                "Double-click = back to 100 %.");
        slider (rhythmVolume, 0, 150, 1, 100, " %", rhythmVolumeLabel.getTooltip());
        rhythmVolume.setDoubleClickReturnValue (true, 100.0);
        rhythmVolume.onValueChange = [this] { proc.rhythmLevel = (float) (rhythmVolume.getValue() / 100.0); };

        // --- Key (for the sheet music, from the cursor's bar on) ---
        label (keyLabel, "Key", "Key for the sheet music\nThe key signature from the bar at the cursor on.\n"
                                "Auto (the start): guessed from the notes and chords of that part.\n"
                                "Pick a key to set it by hand, for example when the guess is wrong, or when the song changes key "
                                "in the middle: put the cursor in the first bar of the new part and pick its key. "
                                "The sheet music then shows a double bar line and the new key signature there.\n"
                                "Picking the key of the part before (or Auto at bar 1) removes the change. 'Key: ...' in the ruler "
                                "shows where each part starts.");
        keyBox.addItem ("Auto (guessed)", 1);
        keyBox.addSectionHeading ("Major");
        for (int i = 0; i < 13; ++i) keyBox.addItem (juce::String (kMajorNames[i]) + " major", 2 + i);
        keyBox.addSectionHeading ("Minor");
        for (int i = 0; i < 13; ++i) keyBox.addItem (juce::String (kMinorNames[i]) + " minor", 15 + i);
        keyBox.setTooltip (keyLabel.getTooltip());
        keyBox.onChange = [this] { setKeyAtCursor(); };
        addAndMakeVisible (keyBox);

        // --- Technique ---
        label (techniqueLabel, "Technique", "Technique\nHow the note is played. This changes the MIDI:\n"
            "Hammer-on / Pull-off: softer note that overlaps the one before (legato).\n"
            "Tap: legato, but full strength.\n"
            "Dead note: very short and quiet 'chk'.\n"
            "Natural harmonic: the bell-like note of the harmonic at frets 12, 7, 19, 5, 24, 4, 9, 16, 3.\n"
            "Pinch harmonic: the fretted note plus an octave and a fifth (the 'squeal').\n"
            "Shortcut in Write mode: A = hammer-on, D = pull-off, S = tap for the notes you write next (this box shows it). They "
            "are toggles: the same key again = back to Normal, another of them takes over.\n"
            "Palm mute is its own switch (next to Let ring), so it goes with any of these.");
        for (int t = 0; t < (int) Technique::NumTechniques; ++t)
            if ((Technique) t != Technique::PalmMute)   // the Palm mute switch instead
                techniqueBox.addItem (juce::String (techniqueName ((Technique) t)), t + 1);
        techniqueBox.setSelectedId (1, juce::dontSendNotification);
        techniqueBox.setTooltip (techniqueLabel.getTooltip());
        techniqueBox.onChange = [this] { applyControlsToSelected(); };
        addAndMakeVisible (techniqueBox);

        // --- Pick stroke (shown in the sheet music) ---
        label (pickLabel, "Pick", "Pick stroke and strum direction\nShown over the note in the tab and the sheet music (and in MusicXML):\n"
                                  "Down: the open square sign. Up: the V sign.\n"
                                  "None (the start): no sign. Mark only the notes where the stroke matters, like a strumming "
                                  "pattern or alternate picking that is not obvious.\n"
                                  "On a chord it is also the strum you hear: Up = from the high string, None or Down = from the "
                                  "low string (the time is the Strum slider). For the next chords, and the selected ones: select a "
                                  "chord and choose Up to make it an up strum. A single note sounds the same either way.\n"
                                  "Keys: W = down stroke, E = up stroke, for the selected notes and the next ones (the same key "
                                  "again = None).");
        pickBox.addItem ("None", 1);
        pickBox.addItem ("Down", 2);
        pickBox.addItem ("Up", 3);
        pickBox.setSelectedId (1, juce::dontSendNotification);
        pickBox.setTooltip (pickLabel.getTooltip());
        pickBox.onChange = [this] { applyControlsToSelected(); };
        addAndMakeVisible (pickBox);

        // --- Velocity ---
        label (velLabel, "Velocity", "Velocity\nHow hard the note is picked: 1 = softest, 127 = hardest.\n"
                                     "In a chord, each later string is slightly softer, like a real strum.");
        slider (velocity, 1, 127, 1, 100, "", velLabel.getTooltip());
        accentToggle.setTooltip ("Accent\nThis note is played harder than the notes around it: half as loud again (1.5 x its velocity, 127 at most).\n"
                                 "On = the notes you write are accented. With notes selected, it turns the accent on or off for all of them.\n"
                                 "The tab shows a > next to the fret and a lighter bar. It is in the MIDI, the text tab, the PDFs and MusicXML too.");
        accentToggle.onClick = [this] { applyControlsToSelected(); };
        addAndMakeVisible (accentToggle);

        // --- Bend and slide: buttons for the next note you write ---
        const juce::String bendTip ("\nFor the NEXT fret you click (or play on the guitar) in Write mode. The fret is the pitch "
            "you want to hear:\n"
            "  - Bend up after a note on the same string (e.g. you wrote 7), click a higher fret up to 4 above it (9 = a whole "
            "step): the 7 bends up to that pitch. No new note is written: the 7 rings one Step longer, the cursor moves on.\n"
            "  - Bend down after a bent note: click a lower pitch (e.g. 7 again): it comes back down (release). It cannot go "
            "below its own fret.\n"
            "  - no note before it that can do this: the clicked note bends on its own. Bend up + 9 = a 7 bent up into the 9; "
            "Bend down + 7 = the 7 starts bent a whole step and comes down.\n"
            "Press again for a slower bend: fast, medium, slow, slowest. A 5th press turns it off.\n"
            "Keys in Write mode: B = Bend up, Shift + B = Bend down. With Write mode off: removes the bend of the selected note.\n"
            "Bends are pitch bend on the string's own channel (up to 2 steps), so other strings stay in tune.");
        bendUpButton.setTooltip ("Bend up" + bendTip);
        bendUpButton.onClick = [this] { armBend (1); };
        addAndMakeVisible (bendUpButton);
        bendDownButton.setTooltip ("Bend down" + bendTip);
        bendDownButton.onClick = [this] { armBend (-1); };
        addAndMakeVisible (bendDownButton);
        bendQuarterButton.setTooltip ("Bend 1/4 (key Q)\n"
            "The note you just wrote (or the selected one) bends a quarter step further, picked once: click = up, Shift + click "
            "(Shift + Q) = a quarter step back down. In Write mode it rings one Step longer and the cursor moves on, so you can "
            "chain moves: write 7, Bend up + 9 (a whole step), Bend down + 8 (back to a half step), Bend 1/4 (a quarter "
            "more): one pick, four moves. Quarter steps are not on the neck (frets are half steps), so they are here.");
        bendQuarterButton.onClick = [this] { quarterBend (juce::ModifierKeys::currentModifiers.isShiftDown() ? -1 : 1); };
        addAndMakeVisible (bendQuarterButton);

        const juce::String slideTip ("\nFor the NEXT note you write (a click, or a guitar note in Write mode):\n"
            "  - a note on the same string ends right where it starts (e.g. you wrote 10): that note slides into the new one "
            "(10/12 or 12\10). Its tab shows the slide sign, the new note its fret.\n"
            "  - no note just before it on that string: the new note slides in from nowhere, from 3 frets away.\n"
            "  - press Enter / Next step instead of a note: the note ending at the cursor slides out.\n"
            "Press again for a slower slide: fast, medium, slow, slowest (the glide takes more of the note). "
            "A 5th press turns it off. Keys in Write mode: / and \.\n"
            "With Write mode off: changes the slide INTO the selected note (each press slower, the 5th removes it).");
        slideUpButton.setTooltip ("Slide up" + slideTip);
        slideUpButton.onClick = [this] { armSlide (1); };
        addAndMakeVisible (slideUpButton);
        slideDownButton.setTooltip ("Slide down" + slideTip);
        slideDownButton.onClick = [this] { armSlide (-1); };
        addAndMakeVisible (slideDownButton);

        slidePickToggle.setTooltip ("Re-pick\n"
            "Slides: off (the usual way) = a slide rings on into its target note, picked only once (a legato slide; slide "
            "line with a slur). On = the target note is picked again when the slide arrives (a 'shift slide': the line "
            "without a slur). For the slides you write from now on (buttons, / and \\ keys, dragging sideways on the neck), "
            "and a slide you change with Write mode off.\n"
            "Bend up / Bend down buttons: off = the note before bends and rings on (one pick). On = bend, then pick the "
            "string again while it is still bent: Bend up + a higher fret = the note bends up, and a new note is picked at "
            "that pitch and held; Bend down + a lower fret = a new note is picked at the bent pitch and comes down.\n"
            "Dragging up on the neck and back down: on = bend, pick again while bent, release (two notes).\n"
            "Switching it with a slide selected (the sliding note or its target) changes that slide too.");
        slidePickToggle.onClick = [this]
        {
            // The selected slide (the sliding note, or the note a slide goes into) takes the new setting.
            if (tab.selected < 0 || tab.selected >= (int) proc.phrase.notes.size()) return;
            auto& sel = proc.phrase.notes[(size_t) tab.selected];
            NoteEvent* slide = sel.slide == SlideType::SlideTo ? &sel : noteEndingAt (sel.string, sel.start);
            if (slide == nullptr || slide->slide != SlideType::SlideTo) return;
            pushUndo();
            slide->slidePicked = slidePickToggle.getToggleState();
            commit();
            statusLabel.setText (slide->slidePicked ? "The slide's target note is picked again." : "The slide rings on into its target note (one pick).",
                                 juce::dontSendNotification);
        };
        addAndMakeVisible (slidePickToggle);

        // --- Vibrato ---
        vibratoToggle.setTooltip ("Vibrato\nShakes the pitch up and down while the note rings. It starts after a short delay, "
                                  "like a real player. Sent as pitch bend on the string's channel.\n"
                                  "For more: the Curve strip's Vibrato page draws its width over the note (every wave touches "
                                  "the curve), with a count of waves (3 by default), a smooth, triangle or square wave, and up, "
                                  "around or down.");
        vibratoToggle.onClick = [this] { applyControlsToSelected(); };
        label (vibratoLabel, "Vibrato", vibratoToggle.getTooltip() + "\nThe switch is with the other check boxes; these set its shape, "
                                        "width and speed.");
        addAndMakeVisible (vibratoToggle);

        for (auto [name, id] : { std::pair { "Up", 1 }, { "Around", 2 }, { "Down", 3 } })
            vibShapeBox.addItem (name, id);
        vibShapeBox.setSelectedId (1, juce::dontSendNotification);
        vibShapeBox.setTooltip ("Vibrato direction\n"
            "Up (the usual one): the pitch goes from the note up and back, again and again. A guitar without a whammy bar can "
            "only push the string higher, so this is how a hand vibrato sounds.\n"
            "Around: as far above the note as below it (a whammy bar, or a violin-like vibrato).\n"
            "Down: from the note down and back (a whammy bar pushed down).");
        vibShapeBox.onChange = [this] { applyControlsToSelected(); };
        addAndMakeVisible (vibShapeBox);

        slider (vibDepth, 0.1, 3.0, 0.05, 0.5, "", "Vibrato width\nHow far the pitch moves, from its lowest to its highest point, "
            "in half steps (st). Quarter step (0.5) = a normal hand vibrato; half step (1) = wide; whole step (2) = very wide, "
            "like a bend going up and down; up to 1 1/2 steps (3). Type a number or a name (quarter, half, whole).");
        vibDepth.setTextBoxStyle (juce::Slider::TextBoxRight, false, 74, 20);
        vibDepth.textFromValueFunction = [] (double v)
        {
            for (auto [value, name] : { std::pair { 0.5, "quarter step" }, { 1.0, "half step" }, { 1.5, "3/4 step" },
                                        { 2.0, "whole step" }, { 3.0, "1 1/2 steps" } })
                if (std::abs (v - value) < 1.0e-6) return juce::String (name);
            return juce::String (v, 2) + " st";
        };
        vibDepth.valueFromTextFunction = [] (const juce::String& t)
        {
            const auto s = t.toLowerCase();
            if (s.contains ("quarter")) return 0.5;
            if (s.contains ("3/4")) return 1.5;
            if (s.contains ("1 1/2") || s.contains ("1.5 step")) return 3.0;
            if (s.contains ("half")) return 1.0;
            if (s.contains ("whole")) return 2.0;
            return s.getDoubleValue();
        };
        vibDepth.updateText();

        slider (vibRate, 1.0, 12.0, 0.1, 5.5, " Hz", "Vibrato speed\nShakes per second (Hz). 5-6 Hz is normal; 3-4 Hz = slow and "
            "wide (blues), 7-9 Hz = fast and nervous, up to 12 Hz. Greyed out when the box next to it plays the vibrato in "
            "time with the tempo. It always ends on the note's own pitch: the speed moves a tiny bit so whole waves fit the note.");
        for (int i = 0; i < (int) std::size (kVibSyncNames); ++i) vibSyncBox.addItem (kVibSyncNames[i], i + 1);
        vibSyncBox.setSelectedId (1, juce::dontSendNotification);
        vibSyncBox.setTooltip ("Vibrato speed: free or in time\n"
            "Hz = the speed slider (shakes per second, the same at any tempo).\n"
            "1/4 .. 1/32 = in time with the tempo: one shake per quarter, 8th, 8th triplet, 16th, 16th triplet or 32nd note. "
            "At 120 BPM, 1/8 = 4 shakes a second, 1/16 = 8.");
        vibSyncBox.onChange = [this]
        {
            vibRate.setEnabled (vibSyncBox.getSelectedId() <= 1);
            applyControlsToSelected();
        };
        addAndMakeVisible (vibSyncBox);

        label (tremoloLabel, "Tremolo", "Tremolo picking\n"
            "The note is picked again and again, as fast as the note value you choose, for as long as it rings (down and up "
            "strokes; the up strokes a little softer). One long note instead of many short ones.\n"
            "1/8 = 2 picks a beat, 1/8T = 3, 1/16 = 4 (the common one), 1/16T = 6, 1/32 = 8, 1/64 = 16 (as fast as you can).\n"
            "Sheet music: slashes on the stem. The tab view shows a small slash for every pick.");
        for (int i = 0; i < (int) std::size (kTremoloNames); ++i) tremoloBox.addItem (kTremoloNames[i], i + 1);
        tremoloBox.setSelectedId (1, juce::dontSendNotification);
        tremoloBox.setTooltip (tremoloLabel.getTooltip());
        tremoloBox.onChange = [this] { applyControlsToSelected(); };
        addAndMakeVisible (tremoloBox);

        letRingToggle.setTooltip ("Let ring\nThe note keeps sounding until the next note on the same string, "
                                  "no matter how long it is written. Good for arpeggios and open chords.");
        letRingToggle.onClick = [this] { applyControlsToSelected(); };
        addAndMakeVisible (letRingToggle);

        palmMuteToggle.setTooltip ("Palm mute\nThe side of the picking hand rests on the strings: the note is shorter and a bit "
                                   "softer (plus a keyswitch / CC if set in MIDI settings).\n"
                                   "It goes with any technique: a palm-muted hammer-on or pull-off is fine.\n"
                                   "On = the notes you write are palm-muted. With notes selected, it turns palm mute on or off "
                                   "for all of them. The tab shows it as 'P.M. - - -' above the strings, like a tab book.\n"
                                   "Key: F switches it on / off (for the notes you selected and the next ones).");
        palmMuteToggle.onClick = [this] { applyControlsToSelected(); };
        addAndMakeVisible (palmMuteToggle);

        // --- Chord / strum ---
        label (strumLabel, "Strum", "Strum time\nHow long the pick takes to cross all the strings, in milliseconds.\n"
                                    "0 = all notes at once (like a piano). 10-30 ms = normal strum. 80+ ms = slow, harp-like rake.\n"
                                    "For the next chords, and the selected chords (each keeps its direction). "
                                    "The direction comes from the Pick box: Up = from the high string, None or Down = from the low one.");
        slider (strumMs, 0, 200, 1, 18, " ms", strumLabel.getTooltip());
        strumMs.onValueChange = [this]   // the selected chords take the new strum time
        {
            if (loadingControls || tab.selected < 0 || tab.selected >= (int) proc.phrase.notes.size()) return;
            pushUndo();
            strumNow (-1);
            proc.phraseChanged();
            tab.repaint();
        };

        chordButton.setTooltip ("Add chord\nWrites the notes you collected with Shift + click (blue rings) at the cursor, all at once "
                                "(one note or many), one Step long. Then the cursor moves on one Step, like a normal click.\n"
                                "In Write mode you do not need it after Shift + clicks: letting go of Shift writes the chord.\n"
                                "Uses the Pick box (Up = an up strum), strum time, velocity and technique settings.\n"
                                "Tip: in the Reharm Lab tab you can send a whole voiced progression to the phrase at once.");
        chordButton.onClick = [this] { addChordFromBuilder (true); };
        addAndMakeVisible (chordButton);

        deleteButton.setTooltip ("Delete\nRemoves the selected notes (also: the Delete key, or right-click a note in the tab view).\n"
                                 "In Write mode, when nothing is selected by hand (the note just written does not count), the Delete and "
                                 "Backspace keys work like Backspace in text: they remove every note in the step before the "
                                 "cursor (all strings) and move the cursor back one Step.");
        deleteButton.onClick = [this] { deleteSelection(); };
        addAndMakeVisible (deleteButton);

        undoButton.setTooltip ("Undo (Ctrl + Z)\nGoes back one change in the phrase (up to 100 steps).\n"
                               "Ctrl + Y = Redo: brings back what Undo took away (until you make a new change).");
        undoButton.onClick = [this] { undo(); };
        addAndMakeVisible (undoButton);

        clearButton.setTooltip ("Clear phrase\nRemoves every note. You can get them back with Undo.");
        clearButton.onClick = [this] { pushUndo(); proc.phrase.clear(); tab.selected = -1; tab.cursor = 0; tab.playMark = 0; commit(); };
        addAndMakeVisible (clearButton);

        theme::primary (playButton);
        playButton.setTooltip ("Play / Stop\nPlays the phrase in a loop with Guitar Lab's own clock, at the internal tempo "
                               "(set in MIDI / Sound settings).\nWhen 'Sync to host' is on, the phrase ALSO plays whenever the DAW plays.\n"
                               "Key: Space (in a DAW with 'Sync to host' on, Space goes to the DAW). The tab turns its pages along with Play; "
                               "when you scroll away it waits until the green line is in view again.");
        playButton.onClick = [this]
        {
            followWaits = false;
            double from = juce::jlimit (0.0, std::max (0.0, proc.phrase.lengthBeats - 1.0 / 64.0), tab.playMark), stopAt = -1.0;
            // A box selection (mouse drag) plays once, from its first note to its end, then stops.
            if (tab.boxSelected && selectionByHand && ! tab.selection.empty() && playFromCursorToggle.getToggleState())
            {
                from = proc.phrase.lengthBeats;
                for (int i : tab.selection)
                    if (i >= 0 && i < (int) proc.phrase.notes.size())
                    {
                        const auto& n = proc.phrase.notes[(size_t) i];
                        from = std::min (from, n.start);
                        stopAt = std::max (stopAt, n.start + n.length);
                    }
                stopAt = std::min (stopAt, proc.phrase.lengthBeats);
            }
            proc.setInternalPlaying (! proc.isInternalPlaying(), playFromCursorToggle.getToggleState() ? from : 0.0, stopAt);
        };
        addAndMakeVisible (playButton);
        playFromCursorToggle.setTooltip ("Play from the cursor\nOn: Play starts where you last clicked (an empty place or a note) "
                                         "or at the first note of a box selection (mouse drag; it is played once, then Play stops, "
                                         "and the next Play starts from its beginning again), "
                                         "even after writing has moved the cursor on. A small triangle at the top marks it. "
                                         "Off: from the beginning.\n"
                                         "With a loop section marked, Play stays inside it.");
        addAndMakeVisible (playFromCursorToggle);
        tapButton.setTooltip ("Tap tempo (key T)\nTap in time, at least twice: the tempo becomes the average of your last taps, "
                              "rounded to a whole number (1 to 300 BPM). A pause of 2 seconds starts a new count.\n"
                              "It sets the internal tempo (also in MIDI / Sound settings), used by Play, the metronome and "
                              "strums when the DAW does not set the tempo.");
        tapButton.onClick = [this] { tapTempo(); };
        addAndMakeVisible (tapButton);
        tempoBox.setTooltip ("Tempo (BPM) at the cursor\nClick and type the tempo, then Enter: a whole number from 1 to 300. Or tap it with Tap.\n"
                             "It is set from the cursor's bar on, until the next change (the ruler shows 'Tempo 140' where one starts): "
                             "in bar 1 it is the internal tempo (as in MIDI / Sound settings), in a later bar a tempo change.\n"
                             "Play, the metronome and count-in follow the changes; when the DAW plays with Sync on, its tempo rules. "
                             "The MIDI file, MusicXML and the sheet music get them too.\n"
                             "With the Rhythm switch on, this is the tempo of the rhythm at the cursor, the same as in the Polyrhythm tab.");
        tempoBox.setEditable (true);
        tempoBox.setJustificationType (juce::Justification::centred);
        tempoBox.setColour (juce::Label::outlineColourId, theme::outline);
        tempoBox.onEditorShow = [this] { if (auto* ed = tempoBox.getCurrentTextEditor()) ed->setInputRestrictions (3, "0123456789"); };
        tempoBox.onTextChange = [this] { if (const int v = tempoBox.getText().getIntValue(); v > 0) setTempo (v); };
        addAndMakeVisible (tempoBox);

        // The transport bar's look: round Play / Record buttons, the playing switches as pills.
        playButton.getProperties().set ("look", "round");
        recordButton.getProperties().set ("look", "round");
        recordButton.getProperties().set ("icon", "record");
        for (auto* t : { &playFromCursorToggle, &countInToggle, &loopToggle, &metronomeToggle, &rhythmToggle, &tapBackingToggle })
            t->getProperties().set ("look", "pill");

        exportButton.setTooltip ("Export\nSaves the phrase as a file:\n"
                                 "  - MIDI (.mid): every pitch bend, slide, vibrato and keyswitch, for your DAW. With the Rhythm switch on, "
                                 "the rhythm is in it too, as a second track.\n"
                                 "  - Text tab (.txt): classic e|--3--5--| tab to paste in a message, forum or notes.\n"
                                 "  - PDF tab: a printable tab page, with title, tempo, tuning, bar numbers and all symbols.\n"
                                 "  - Sheet music (PDF): standard notation like a guitar book, with the tab under it or alone. Key signature, "
                                 "rhythm written by the beat, triplets, a second voice for a held bass, bends, slides, H / P, vibrato, "
                                 "palm mute, let ring, harmonics, 8va for very high notes.\n"
                                 "  - MusicXML: opens in MuseScore, Guitar Pro, Sibelius and Finale, as notation and tab.\n"
                                 "  - Guitar Pro 3 (.gp3): opens directly in Guitar Pro (3 to 8), TuxGuitar and Songsterr. Up to 7 strings; "
                                 "GP3 has no palm mute, and accents are not written to it. New: if a file does not open, use MusicXML and tell us.\n"
                                 "Tip: record your guitar, fix the tab by hand, then export.");
        exportButton.onClick = [this] { showExportMenu(); };
        addAndMakeVisible (exportButton);

        dragArea.setTooltip ("Drag MIDI to DAW\nPress here and drag onto a track in your DAW. The phrase is dropped in as a MIDI clip, "
                             "with all bends and slides (with the Rhythm switch on, the rhythm comes as a second track).\nTip: put the clip on a track with an MPE-capable synth, or a guitar library "
                             "set to one channel per string.");
        dragArea.makeFile = [this] { return writeTempMidi(); };
        addAndMakeVisible (dragArea);

        toReharmButton.setTooltip ("To Reharm Lab\nSends the chords of the phrase (the gold names under the bar numbers) to the Reharm Lab "
                                   "as a progression, one chord per bar, and opens it - to try substitutions and other voicings.\n"
                                   "Tip: record yourself strumming a song, then press this.");
        toReharmButton.onClick = [this]
        {
            const auto text = juce::String (chordsForReharm (tab.chords));
            if (text.isEmpty()) { statusLabel.setText ("No chords found in the phrase yet.", juce::dontSendNotification); return; }
            if (onSendChords) onSendChords (text);
        };
        addAndMakeVisible (toReharmButton);

        theme::primary (recommendButton);
        recommendButton.setTooltip ("Recommend\nSuggests chords that could come next at the cursor, from the chords written before it "
                                    "(the gold names under the bar numbers), each with the reason. The key they suggest and the scales "
                                    "for soloing show below the tab.\n"
                                    "Write a chord with Shift + click and Add chord, or play it on the guitar in Write mode with 'Guitar: chord'.");
        recommendButton.onClick = [this] { ideaRound = 0; recommend(); };
        addAndMakeVisible (recommendButton);

        shuffleButton.setTooltip ("Shuffle\nDon't like these? Shows other chords that fit too. Press it again for more; "
                                  "now and then the best ones come back.\nSpice (next to it) sets how colourful they are.");

        shuffleButton.onClick = [this] { ++ideaRound; recommend(); };
        addAndMakeVisible (shuffleButton);

        spiceLabel.setText ("Spice", juce::dontSendNotification);
        spiceLabel.setTooltip (spiceTooltip());
        addAndMakeVisible (spiceLabel);
        spice.setRange (0, 100, 1);
        spice.setValue (25, juce::dontSendNotification);
        spice.setTextValueSuffix (" %");
        spice.setTextBoxStyle (juce::Slider::TextBoxRight, false, 44, 20);
        spice.setTooltip (spiceTooltip());
        spice.onValueChange = [this]
        {
            tonnetz.spice = spice.getValue() / 100.0;
            tonnetz.repaint();
            if (ideaRound > 0 && ! ideas.empty()) recommend();
        };
        addAndMakeVisible (spice);
        memory.remember (spice, "spice");

        prevShapeButton.setTooltip ("Other shape (back)\nThe chosen chord (click an idea first) in another fingering. The first shape "
                                    "is the one your hand reaches most easily from the chord before the cursor; the others come in "
                                    "order of how far the hand moves.\nClicking the chosen idea again also shows the next shape.");
        prevShapeButton.onClick = [this] { showShape (shapeIndex - 1); };
        addAndMakeVisible (prevShapeButton);
        nextShapeButton.setTooltip ("Other shape (next)\nThe chosen chord (click an idea first) in another fingering: the next one "
                                    "in order of how far the hand moves from the chord before the cursor.\n"
                                    "Clicking the chosen idea again does the same. Double-click (or Add chord) writes the shape shown.");
        nextShapeButton.onClick = [this] { showShape (shapeIndex + 1); };
        addAndMakeVisible (nextShapeButton);
        prevShapeButton.setEnabled (false);
        nextShapeButton.setEnabled (false);

        chordStepBox.addItem ("Chord: half bar", 5);
        chordStepBox.addItem ("Chord: next bar", 1);
        chordStepBox.addItem ("Chord: 2 bars", 3);
        chordStepBox.addItem ("Chord: 4 bars", 4);
        chordStepBox.addItem ("Chord: one step", 2);
        chordStepBox.setSelectedId (1, juce::dontSendNotification);
        chordStepBox.setTooltip ("How long a chord lasts\nFor the Recommend ideas you write (Add chord always uses one Step). The chord rings until "
                                 "then, and the cursor jumps there for the next chord.\n"
                                 "Half bar: to the next half bar (two chords a bar).\n"
                                 "Next bar: to the end of its bar (one chord a bar, the usual way to sketch a progression).\n"
                                 "2 bars / 4 bars: to the end of its bar, then 1 or 3 bars more (slow songs, long pads).\n"
                                 "One step: one Step, the cursor moves on one Step (for rhythm parts).\n"
                                 "To change a chord already written: select one of its notes, then Shorter / Longer.");
        addAndMakeVisible (chordStepBox);
        memory.remember (chordStepBox, "chordStep");

        tonnetzToggle.setToggleState (true, juce::dontSendNotification);
        tonnetzToggle.setTooltip ("Tonnetz\nShows the Tonnetz under the tab: your chords before the cursor as a path over the grid of "
                                  "chords, the ideas outlined in blue, and how smooth or spicy every move from the last chord is. "
                                  "Click a triangle to hear it, double-click to write it at the cursor.\nOff: more room for the tab.");
        tonnetzToggle.onClick = [this]
        {
            resized();
            if (onHeightChanged) onHeightChanged();
        };
        addAndMakeVisible (tonnetzToggle);
        memory.remember (tonnetzToggle, "tonnetz");

        tonnetz.onClick = [this] (const Chord& c) { ideaStrip.selected = -1; ideaStrip.repaint(); chooseChord (c); };
        tonnetz.onDoubleClick = [this] (const Chord& c) { chooseChord (c); writeChosen(); };
        addChildComponent (tonnetz);

        ideaStrip.ideaCards = true;
        ideaStrip.onClick = [this] (int i)
        {
            if (i >= 0 && i == ideaStrip.selected && ! shapes.empty()) showShape (shapeIndex + 1);   // again: the next shape
            else selectIdea (i);
        };
        ideaStrip.onDoubleClick = [this] (int i) { writeIdea (i); };
        ideaStrip.chords = ideas;
        ideaStrip.key = ideaKey;
        ideaStrip.title = ideas.empty() ? "Next chord ideas: press Recommend"
                                        : "Next chord ideas in " + juce::String (ideaKey.name()) + "  -  click to hear, double-click to write it at the cursor";
        addAndMakeVisible (ideaStrip);

        statusLabel.setColour (juce::Label::textColourId, theme::textDim);
        addAndMakeVisible (statusLabel);

        // --- Record the real guitar ---
        recordButton.setClickingTogglesState (true);
        recordButton.setColour (juce::TextButton::buttonOnColourId, theme::bad);
        recordButton.setTooltip ("Record guitar\n"
            "Writes what you play on your REAL guitar into this phrase, as tab you can edit.\n"
            "Needs guitar tracking: turn it on (and calibrate) in the Guitar -> MIDI tab first.\n"
            "Recording starts with your first note and goes to the yellow cursor. If the DAW (or Play) is running, "
            "notes keep their place in the bar instead.\n"
            "Press again to stop. The notes then appear in the tab view: hammer-ons (h), pull-offs (p), bends, slides, "
            "vibrato (~) and chords are recognised. One Undo removes the whole take.");
        recordButton.onClick = [this]
        {
            if (recordButton.getToggleState()) startRecording();
            else if (proc.isCountingIn())
            {
                // Stopped during the count-in: nothing was recorded yet.
                proc.cancelCountIn();
                recordButton.setToggleState (false, juce::dontSendNotification);
                statusLabel.setText ("Count-in stopped.", juce::dontSendNotification);
            }
            else stopRecording();
        };
        addAndMakeVisible (recordButton);

        tapRhythmButton.setTooltip ("Tap rhythm (select the notes first)\n"
            "Write the notes and chords in order without caring about their timing, select them (drag a box, or Ctrl + click), "
            "then press this. One bar of count-in plays at the tempo and time signature, then Play runs from the start of the "
            "selection: tap the rhythm with the Tap key (J, or the two keys you set, to alternate fingers on fast parts) or by "
            "clicking the tab view. Each tap is where the next note starts; a chord is one tap.\n"
            "It is done when every note or chord has its tap. Taps snap to the Snap box's grid. The notes keep their lengths "
            "(a note is only cut where the next one starts on its string), and the notes after the selection move along.\n"
            "Esc (or this button again) stops and changes nothing. One Undo takes a finished rhythm back.");
        tapRhythmButton.onClick = [this] { if (tapping.on) endTapRhythm (false); else startTapRhythm(); };
        addAndMakeVisible (tapRhythmButton);

        tapKeysLabel.setText ("Tap keys", juce::dontSendNotification);
        tapKeysLabel.setJustificationType (juce::Justification::centredRight);
        tapKeysLabel.setTooltip ("Tap keys (for Tap rhythm)\nThe key (or two keys) that tap the rhythm. Default J.\n"
            "Type two letters (e.g. JK) to alternate two fingers on fast passages: either key is a tap. Holding a key down "
            "is one tap. A click on the tab view is a tap too.");
        addAndMakeVisible (tapKeysLabel);
        tapKeysBox.setText ("J", juce::dontSendNotification);
        tapKeysBox.setInputRestrictions (2, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789");
        tapKeysBox.setJustification (juce::Justification::centred);
        tapKeysBox.setTooltip (tapKeysLabel.getTooltip());
        addAndMakeVisible (tapKeysBox);
        tapBackingToggle.setToggleState (true, juce::dontSendNotification);
        tapBackingToggle.setTooltip ("Backing (for Tap rhythm)\nOn = while you tap, the rest of the phrase plays along "
            "(everything but the notes you are tapping). Off = only the metronome / count-in and the notes you tap.");
        addAndMakeVisible (tapBackingToggle);

        snapLabel.setText ("Snap", juce::dontSendNotification);
        snapLabel.setJustificationType (juce::Justification::centredRight);
        snapLabel.setTooltip ("Snap (Record guitar and Tap rhythm)\n"
            "Moves recorded notes (start and end) and tapped notes (start) to the nearest grid line, counted from the "
            "bar start.\n"
            "Off = keep your exact timing (good for feel). 1/2 .. 1/64 = straight grids; T = triplets of that value "
            "(1/8T = three in a beat, 1/16T = six). A finer grid keeps more of your timing; a coarser one tidies more.\n"
            "Bends, slides and vibrato are not changed by snapping.");
        addAndMakeVisible (snapLabel);
        // Ids stay as they were saved (1..5 first); the list is in musical order.
        for (auto [name, id] : { std::pair { "Off", 1 }, { "1/2", 6 }, { "1/4", 5 }, { "1/4T", 7 }, { "1/8", 3 }, { "1/8T", 4 },
                                 { "1/16", 2 }, { "1/16T", 8 }, { "1/32", 9 }, { "1/32T", 10 }, { "1/64", 11 }, { "1/64T", 12 } })
            snapBox.addItem (name, id);
        snapBox.setSelectedId (2, juce::dontSendNotification);
        snapBox.setTooltip (snapLabel.getTooltip());
        addAndMakeVisible (snapBox);

        // --- Practice tools ---
        loopToggle.setTooltip ("Loop section\nPlay repeats only the gold section of the tab, so you can practise one part.\n"
                               "Drag in the ruler (bar numbers above the tab) to mark the section. Turning this on with no "
                               "section marked loops the bar where the yellow cursor is. Turn it off to play everything again.\n"
                               "Works with Guitar Lab's own Play button (the DAW has its own loop).");
        loopToggle.onClick = [this]
        {
            if (loopToggle.getToggleState())
            {
                if (proc.loopEnd.load() <= proc.loopStart.load())
                {
                    const double bar = barStartAt (proc.phrase, tab.cursor);
                    proc.loopStart = bar;
                    proc.loopEnd = std::min (proc.phrase.lengthBeats, bar + barLengthAt (proc.phrase, tab.cursor));
                }
            }
            else
            {
                proc.loopStart = 0.0;
                proc.loopEnd = 0.0;
            }
            tab.repaint();
        };
        addAndMakeVisible (loopToggle);

        metronomeToggle.setTooltip ("Metronome\nA click on every beat (higher on the first beat of each bar) while the phrase plays, "
                                    "with Guitar Lab's Play button or with the DAW. Only in Guitar Lab's audio output, never in the MIDI.");
        addAndMakeVisible (metronomeToggle);
        metronomeAtt = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (proc.params, ParamIDs::metronome, metronomeToggle);

        rhythmToggle.setTooltip ("Rhythm\nPlays the rhythm of the Polyrhythm tab under your tab, like a drummer playing along. No notes are "
                                 "added: change the rhythm in its own tab and you hear it here at once.\n"
                                 "Turning it on puts a pink flag where you last clicked (a note or an empty place): the rhythm starts there, "
                                 "from its first hit. Drag the flag to move it.\n"
                                 "Click the flag to choose another rhythm, or to add one for another part of the song (7/8 in the verse, "
                                 "4/4 in the chorus): each plays from its flag to the next, with its own tempo. (The tab, and so the flags, take "
                                 "the mouse with Write mode on.) When Play starts after the flag, the rhythm comes in at the "
                                 "right place of its pattern, and it goes back with the tab at a loop.\n"
                                 "The tab then plays at the rhythm's tempo, also before the first flag (with its Speed up, counted from the flag); "
                                 "the tempo box shows and changes it, and the tab's own tempo changes wait (grey in the ruler). Off: your own tempo is back. "
                                 "With 'Follow DAW tempo' on in the Polyrhythm tab, the tab keeps its own tempo. "
                                 "When Sync to host is on, the DAW's tempo rules.\n"
                                 "You hear it with the Built-in sound on; its hits also go out as MIDI (channel in the Polyrhythm tab). "
                                 "How loud: Rhythm volume in the settings panel. The MIDI file gets the rhythm as its own track; PDF and "
                                 "text files do not ('Write to Play & Write' in the Polyrhythm tab turns it into notes).");
        rhythmToggle.onClick = [this]
        {
            const bool on = rhythmToggle.getToggleState();
            pushUndo();
            proc.setRhythmLink (on, on ? juce::jlimit (0.0, std::max (0.0, proc.phrase.lengthBeats - 1.0 / 64.0), tab.playMark) : proc.rhythmLinkAt());
            tab.repaint();
            refresh();
            if (onRhythmChanged) onRhythmChanged();
            if (! on)
                statusLabel.setText (proc.rhythmBarsFrom >= -1 ? "Rhythm off. The tab has its own tempo and bars again."
                                                               : "Rhythm off. The tab has its own tempo again.", juce::dontSendNotification);
            else if (proc.rhythmBarsFrom >= -1)
                statusLabel.setText ("Rhythm on. " + barsFromStatus(), juce::dontSendNotification);
            else if (! proc.rhythmTempoAt (0.0))
                statusLabel.setText ("Rhythm on, at the tab's tempo (Follow DAW tempo is on in the Polyrhythm tab). Drag the pink flag to move its start.", juce::dontSendNotification);
            else
                statusLabel.setText ("Rhythm on: " + proc.rhythmFlagName (0) + " from bar "
                                     + juce::String (proc.phrase.barNumber (proc.phrase.barAt (proc.rhythmStart()))) + ", at "
                                     + juce::String ((int) std::lround (tempoNow())) + " BPM. "
                                     + (writeToggle.getToggleState() ? "Drag the pink flag to move it; click it to change the rhythm or add another one."
                                                                     : "Turn on Write mode to move or change its pink flag."), juce::dontSendNotification);
        };
        addAndMakeVisible (rhythmToggle);

        countInToggle.setTooltip ("Count-in\nWhen you press Record guitar and nothing is playing: one bar of clicks (1 2 3 4) first, "
                                  "then Play and the recording start together at the bar of the yellow cursor. So your notes land "
                                  "in time with the bars. Turn on the Metronome too to keep hearing the beat.");
        countInToggle.setToggleState (true, juce::dontSendNotification);
        addAndMakeVisible (countInToggle);

        zoomLabel.setText ("Zoom", juce::dontSendNotification);
        zoomLabel.setJustificationType (juce::Justification::centredRight);
        zoomLabel.setTooltip ("Zoom\nMake the tab view wider (+) or narrower (-). Fit shows the whole phrase. Also: Ctrl + mouse wheel.");
        addAndMakeVisible (zoomLabel);
        zoomOutButton.setTooltip ("Zoom out\nSee more bars at once.");
        zoomInButton.setTooltip ("Zoom in\nWider notes, easier to read and click.");
        zoomFitButton.setTooltip ("Fit\nShow the whole phrase in the window.");

        curveToggle.setToggleState (true, juce::dontSendNotification);
        curveToggle.setTooltip ("Curve\nShows the curve strip under the tab: the selected note's pitch over its length, to shape "
                                "its bend or slide by hand.\n"
                                "Bend: drag a point (left / right = when, up / down = how far; it snaps to the beat grid and "
                                "quarter steps, hold Shift for fine moves). Double-click adds a point (on a note without a bend: "
                                "a bend up to there). Right-click a point: remove it, or how the move into it goes (smooth, "
                                "straight, slow start, fast start).\n"
                                "Slide: drag its start and end marks at the bottom; right-click for the slide's shape.\n"
                                "Off: more room for the tab.");
        curveToggle.onClick = [this]
        {
            resized();
            if (onHeightChanged) onHeightChanged();
        };
        addAndMakeVisible (curveToggle);
        memory.remember (curveToggle, "curveStrip");
        addAndMakeVisible (curve);
        zoomOutButton.onClick = [this] { setZoom (zoom / 1.5f); };
        zoomInButton.onClick  = [this] { setZoom (zoom * 1.5f); };
        zoomFitButton.onClick = [this] { setZoom (0.0f); };
        for (auto* zb : { &zoomOutButton, &zoomInButton, &zoomFitButton }) addAndMakeVisible (zb);

        editLabel.setText ("Selection", juce::dontSendNotification);
        editLabel.setJustificationType (juce::Justification::centredRight);
        editLabel.setTooltip ("Selected notes\nSelect notes in the tab view: click one, Ctrl + click more, or drag a box on an empty "
                              "place. Then copy, cut, paste or move them. Ctrl + A selects everything. Shift + D selects every note "
                              "from the selection to the end, Shift + A every note up to it, on all strings (the selection and the "
                              "notes starting with it stay selected). Nothing selected: from the cursor.");
        addAndMakeVisible (editLabel);
        copyButton.setTooltip ("Copy (Ctrl + C)\nRemembers the selected notes, so you can paste them somewhere else.");
        cutButton.setTooltip ("Cut (Ctrl + X)\nCopies the selected notes and removes them.");
        pasteButton.setTooltip ("Paste (Ctrl + V)\nWrites the copied notes at the yellow cursor (the first copied note lands on the cursor). "
                                "Paste again to repeat them.\n"
                                "Notes copied from one string go to the string you clicked with the cursor (same frets), "
                                "so a line can be moved to another string.\n"
                                "With notes selected in the tab view (box drag, Ctrl + click, Ctrl + A): those notes go, and the paste "
                                "starts where the first of them started (one Ctrl + Z takes it all back).\n"
                                "Pasted notes replace what is there: a note on the same string that would still ring ends where the "
                                "pasted note starts, and a note that starts inside a pasted one is removed (one note per string).");
        earlierButton.setTooltip ("Move earlier (Left key)\nMoves the selected notes to the grid line before (the lines you see: zoom in for finer steps). With Shift: by 64ths; with Alt: by 16ths.\n"
                                  "The notes just before them (all strings) get shorter: they end where the selection now starts.");
        laterButton.setTooltip ("Move later (Right key)\nMoves the selected notes to the next grid line (the lines you see: zoom in for finer steps). With Shift: by 64ths; with Alt: by 16ths.");
        pitchUpButton.setTooltip ("One half step higher (Up key)\nMoves the selected notes one fret up, on the same string.\n"
                                  "Shift + Up: the same pitch on the next higher string (another fingering).");
        pitchDownButton.setTooltip ("One half step lower (Down key)\nMoves the selected notes one fret down, on the same string.\n"
                                    "Shift + Down: the same pitch on the next lower string.");
        copyButton.onClick      = [this] { copySelection(); };
        cutButton.onClick       = [this] { copySelection(); deleteSelection(); };
        pasteButton.onClick     = [this] { pasteClipboard(); };
        earlierButton.onClick   = [this] { nudgeSelection (-1, juce::ModifierKeys::currentModifiers); };
        laterButton.onClick     = [this] { nudgeSelection (1, juce::ModifierKeys::currentModifiers); };
        pitchUpButton.onClick   = [this] { transposeSelection (1); };
        pitchDownButton.onClick = [this] { transposeSelection (-1); };
        shorterButton.setTooltip ("Shorter (Ctrl + Left)\nThe selected notes end one grid line earlier (the lines you see: zoom in for finer steps; a tuplet note: one of its notes). Each note of a chord has its "
                                  "own length: drag a box over the chord to change all of it.");
        longerButton.setTooltip ("Longer (Ctrl + Right)\nThe selected notes end one grid line later (the lines you see: zoom out for bigger "
                                 "steps). Each note of a chord has its own length: drag a box over the chord to change all of it. A note that grows into the next note on its string pushes it "
                                 "and everything after it (all strings) to the right. Past the end, the "
                                 "phrase grows.");
        shorterButton.onClick   = [this] { stepLength (-1); };
        longerButton.onClick    = [this] { stepLength (1); };
        for (auto* eb : { &copyButton, &cutButton, &pasteButton, &earlierButton, &laterButton, &pitchUpButton, &pitchDownButton,
                          &shorterButton, &longerButton })
            addAndMakeVisible (eb);

        // --- Tab view ---
        tab.onKey = [this] (const juce::KeyPress& k) { return handleKey (k); };
        tab.onLengthDrag = [this] (double beats, bool first) { lengthenSelection (beats, first); };
        tab.onMoveDrag = [this] (double beats, int strings, int phase)
        {
            // One undo step for the whole drag; the notes under the moved ones change only on release.
            if (phase == 0) { moveDrag = {}; return; }
            if (phase == 2) { if (moveDrag.changed) movedNotesWin(); return; }
            if (std::abs (beats - moveDrag.beats) > 1.0e-9)
                if (const double moved = moveSelection (beats - moveDrag.beats, ! moveDrag.changed); std::abs (moved) > 1.0e-9)
                {
                    moveDrag.beats += moved;
                    moveDrag.changed = true;
                }
            while (strings > moveDrag.strings && moveSelectionString (1, ! moveDrag.changed, false))  { ++moveDrag.strings; moveDrag.changed = true; }
            while (strings < moveDrag.strings && moveSelectionString (-1, ! moveDrag.changed, false)) { --moveDrag.strings; moveDrag.changed = true; }
        };
        tab.onPan = [this] (int moved, bool press)
        {
            // Right-button drag: the tab follows the mouse (drag right = see what is further left).
            if (press) panStartX = tabViewport.getViewPositionX();
            else       tabViewport.setViewPosition (std::max (0, panStartX - moved), 0);
        };
        tab.onZoom = [this] (float f, double beat, float x)
        {
            // Zoom towards the mouse: the beat under it stays under it.
            setZoom ((autoFit ? 1.0f : zoom) * f, beat, (int) x);   // the tab view starts at the view's left edge
        };
        tab.onLoopChanged = [this] { updateLoopButton(); };
        tab.onSelectionChanged = [this] { selectionByHand = true; insertMode = false; board.setMarks (marks()); };
        tab.onSelect = [this] (int i)
        {
            if (i >= 0 && i < (int) proc.phrase.notes.size())
                loadControlsFrom (proc.phrase.notes[(size_t) i]);
            board.repaint();
            if (auto* parent = getParentComponent()) parent->repaint();
        };
        tab.onDelete = [this] (int i)
        {
            if (! tab.isSelected (i)) { tab.selection = { i }; tab.selected = i; }
            deleteSelection();
        };
        tab.onCursorMoved = [this] { insertMode = false; refresh(); };
        tab.onRhythmFlag = [this] (int flag, juce::Rectangle<int> area) { showRhythmMenu (flag, tab.localAreaToGlobal (area)); };
        sections.onJump = [this] (int i) { jumpToSection (i); };
        sections.onMenu = [this] (int i, double beat) { showSectionMenu (i, beat); };
        addAndMakeVisible (sections);
        tab.onTapClick = [this] { if (! tapping.on) return false; tapRhythm(); return true; };
        tab.onTupletTag = [this] (std::vector<int> notes, juce::Rectangle<int>) { showRhythmEditor (std::move (notes)); };
        tabContent.addAndMakeVisible (tab);
        tabViewport.setViewedComponent (&tabContent, false);
        tabViewport.onScroll = [this] { placeTab(); };
        tabViewport.setScrollBarsShown (false, true);
        tabViewport.getHorizontalScrollBar().setColour (juce::ScrollBar::thumbColourId, theme::accent);
        tabViewport.getProperties().set ("tipOutside", true);   // its tooltips go above or below it (Tooltip.h)
        addAndMakeVisible (tabViewport);

        memory.remember (writeToggle, "write");
        memory.remember (playFromCursorToggle, "playFromCursor");
        memory.remember (directionBox, "direction");
        memory.remember (stepBox, "step");
        memory.remember (techniqueBox, "technique");
        if (techniqueBox.getSelectedId() == 0)   // "Palm mute" remembered from before it became a switch
            techniqueBox.setSelectedId (1, juce::dontSendNotification);
        memory.remember (pickBox, "pick");
        memory.remember (velocity, "velocity");
        memory.remember (vibDepth, "vibratoDepth");
        memory.remember (vibRate, "vibratoRate");
        memory.remember (vibShapeBox, "vibratoShape");
        memory.remember (vibSyncBox, "vibratoSync");
        memory.remember (tremoloBox, "tremolo");
        memory.remember (strumMs, "strumMs");
        memory.remember (vibratoToggle, "vibrato");
        memory.remember (letRingToggle, "letRing");
        memory.remember (palmMuteToggle, "palmMute");
        memory.remember (accentToggle, "accent");
        memory.remember (slidePickToggle, "slidePick");
        memory.remember (countInToggle, "countIn");
        memory.remember (snapBox, "snap");
        memory.remember (tapKeysBox, "tapKeys");
        memory.remember (tapBackingToggle, "tapBacking");

        // Cursor, selection, zoom and scroll position come back from the last time the window was open.
        const auto& w = proc.work;
        tab.cursor = juce::jlimit (0.0, proc.phrase.lengthBeats, w.phraseCursor);
        tab.playMark = juce::jlimit (0.0, proc.phrase.lengthBeats, w.phrasePlayMark);
        for (int i : w.phraseSelection)
            if (i >= 0 && i < (int) proc.phrase.notes.size()) tab.selection.push_back (i);
        tab.selected = w.phraseSelected < (int) proc.phrase.notes.size() ? w.phraseSelected : -1;
        zoom = w.phraseZoom;
        autoFit = w.phraseAutoFit;
        restoreViewX = w.phraseViewX;
        updateLoopButton();

        // The settings panel's controls live in its card, so hiding it slides them out of view together.
        for (juce::Component* c : std::initializer_list<juce::Component*> {
                 &writeToggle, &stepLabel, &snapLabel, &stepBox, &snapBox, &rhythmButton, &techniqueLabel, &pickLabel,
                 &techniqueBox, &pickBox, &velLabel, &velocity, &bendUpButton, &bendDownButton, &bendQuarterButton,
                 &slideUpButton, &slideDownButton, &slidePickToggle, &letRingToggle, &palmMuteToggle, &accentToggle, &vibratoToggle,
                 &vibShapeBox, &vibSyncBox, &vibDepth, &vibRate, &tremoloLabel, &tremoloBox, &strumLabel, &strumMs,
                 &chordButton, &directionBox, &nextStepButton, &barsLabel, &barsBox, &pickupBox, &timeLabel, &timeBox,
                 &groupsBox, &barsFromLabel, &barsFromBox, &rhythmVolumeLabel, &rhythmVolume, &keyLabel, &keyBox, &curveToggle, &tonnetzToggle })
            inspectorInner.addChildComponent (c);   // keeps each control's own shown / hidden state
        inspectorBox.addAndMakeVisible (inspectorInner);
        collapseButton.setClickingTogglesState (true);
        collapseButton.getProperties().set ("icon", "menu");
        collapseButton.setTooltip ("Hide or show the settings\n"
                                   "Slides the settings panel out to the right (and back). The tab view gets the room and "
                                   "shows more bars at the same zoom. Everything set there stays as it is.");
        collapseButton.onClick = [this] { collapseClicked(); };
        inspectorBox.addAndMakeVisible (collapseButton);
        addAndMakeVisible (inspectorBox);
        inspectorTick = [this]
        {
            const double t = juce::jlimit (0.0, 1.0, (juce::Time::getMillisecondCounterHiRes() - inspectorStart) / 260.0);
            const double e = t < 0.5 ? 2.0 * t * t : 1.0 - std::pow (-2.0 * t + 2.0, 2.0) * 0.5;   // ease in and out
            const float to = collapseButton.getToggleState() ? 1.0f : 0.0f;
            inspectorPos = inspectorFrom + (to - inspectorFrom) * (float) e;
            if (t >= 1.0)
            {
                inspectorMoving = false;
                inspectorPos = to;
            }
            resized();
            if (t >= 1.0 && onHeightChanged) onHeightChanged();
        };
        memory.remember (collapseButton, "settingsHidden");
        inspectorPos = collapseButton.getToggleState() ? 1.0f : 0.0f;
        refresh();
    }

    void PhrasePanel::collapseClicked()
    {
        // The tab keeps its zoom: a tab fitted to the width stays at the size it has now (it is not fitted again).
        if (autoFit)
        {
            zoom = tab.pxPerBeat / kPxPerBeat;
            autoFit = false;
        }
        inspectorFrom = inspectorPos;
        inspectorStart = juce::Time::getMillisecondCounterHiRes();
        inspectorMoving = true;
    }

    void PhrasePanel::InspectorBox::paint (juce::Graphics& g)
    {
        const auto r = getLocalBounds().toFloat();
        g.setColour (theme::panel);
        g.fillRoundedRectangle (r, 10.0f);
        g.setColour (juce::Colour (0xff1f2229));
        g.drawRoundedRectangle (r.reduced (0.5f), 10.0f, 1.0f);
        if (getChildComponent (0) != nullptr && getChildComponent (0)->isVisible())
            for (const int y : lines)
                g.fillRect (14, y, kInspectorWidth - 28, 1);
    }

    void PhrasePanel::restoreUi()
    {
        memory.restoreAll();
        if (! inspectorMoving)
        {
            inspectorPos = collapseButton.getToggleState() ? 1.0f : 0.0f;
            resized();
        }
        refresh();
    }

    PhrasePanel::~PhrasePanel()
    {
        // Closed while tapping a rhythm: everything as it was, no Undo step.
        if (tapping.on)
        {
            proc.cancelCountIn();
            proc.setInternalPlaying (false);
            proc.forceClicks = false;
            proc.playbackPhrase.reset();
            proc.loopStart = tapping.loopStart;
            proc.loopEnd = tapping.loopEnd;
            proc.phrase = tapping.before;
            proc.dropLastStep();
            proc.phraseChanged();
        }
        // The host can destroy the editor mid-take. Keep the notes and the usual single Undo.
        if (recordButton.getToggleState())
        {
            proc.cancelCountIn();
            stopRecording();
        }
        if (proc.stepInputMono.exchange (false))
            proc.rebuildTracker();

        auto& w = proc.work;
        w.phraseCursor = tab.cursor;
        w.phrasePlayMark = tab.playMark;
        w.phraseSelected = tab.selected;
        w.phraseSelection = tab.selection;
        w.phraseZoom = zoom;
        w.phraseAutoFit = autoFit;
        w.phraseViewX = tabViewport.getViewPositionX();
    }

    // -----------------------------------------------------------------------
    // Tap rhythm
    // -----------------------------------------------------------------------
    juce::String PhrasePanel::tapKeys() const
    {
        juce::String keys;
        for (auto c : tapKeysBox.getText().toUpperCase())
            if (juce::CharacterFunctions::isLetterOrDigit (c) && keys.length() < 2 && ! keys.containsChar (c)) keys += juce::String::charToString (c);
        return keys.isEmpty() ? juce::String ("J") : keys;
    }

    void PhrasePanel::startTapRhythm()
    {
        auto& notes = proc.phrase.notes;
        auto idx = selectedIndices();
        if (tapping.on || recordButton.getToggleState() || proc.isCountingIn()) return;
        if (idx.empty())
        {
            statusLabel.setText ("Tap rhythm: select the notes first (drag a box, or Ctrl + click), then press it.", juce::dontSendNotification);
            return;
        }
        std::stable_sort (idx.begin(), idx.end(), [&notes] (int a, int b) { return notes[(size_t) a].start < notes[(size_t) b].start; });

        // Steps: the notes that start together (a chord) are one step, one tap.
        tapping = {};
        for (int i : idx)
        {
            if (tapping.steps.empty() || std::abs (notes[(size_t) i].start - notes[(size_t) tapping.steps.back().front()].start) > 1.0e-6)
                tapping.steps.push_back ({});
            tapping.steps.back().push_back (i);
        }
        tapping.on = true;
        tapping.before = proc.phrase;
        tapping.oldLastStart = notes[(size_t) tapping.steps.back().front()].start;
        pushUndo();

        // Play: the rest of the phrase as backing (or nothing), long enough that it does not loop back; no loop section.
        tapping.loopStart = proc.loopStart.load();
        tapping.loopEnd = proc.loopEnd.load();
        proc.loopStart = 0.0;
        proc.loopEnd = 0.0;
        auto backing = std::make_unique<Phrase> (proc.phrase);
        std::vector<bool> tapped (notes.size(), false);
        for (int i : idx) tapped[(size_t) i] = true;
        backing->notes.clear();
        if (tapBackingToggle.getToggleState())
            for (size_t i = 0; i < notes.size(); ++i)
                if (! tapped[i]) backing->notes.push_back (notes[i]);
        backing->lengthBeats = backing->barStart (backing->barCount() + 64);
        proc.playbackPhrase = std::move (backing);
        proc.phraseChanged();

        proc.setInternalPlaying (false);
        proc.forceClicks = true;   // the metronome goes on after the count-in, so you can keep time
        proc.startCountIn (notes[(size_t) tapping.steps.front().front()].start, false);   // one bar, then Play from the selection
        tapRhythmButton.setToggleState (true, juce::dontSendNotification);
        tab.grabKeyboardFocus();
    }

    void PhrasePanel::tapRhythm()
    {
        if (! tapping.on || proc.isCountingIn() || ! proc.isInternalPlaying() || tapping.next >= tapping.steps.size()) return;
        const double played = proc.playheadBeat.load();
        if (played < 0.0) return;

        // Where Play is now: the playhead of the last audio block plus the time since then.
        const double bpm = proc.playBpmAt (played);   // the tempo there
        double beat = played +std::max (0.0, juce::Time::getMillisecondCounterHiRes() - proc.playheadMs.load()) / 60000.0 * bpm;
        // Snap (the Snap box), counted from the bar start.
        const double snap = snapBeatsOf (snapBox.getSelectedId());
        if (snap > 0.0)
        {
            const double from = barStartAt (proc.phrase, beat);
            beat = from + std::round ((beat - from) / snap) * snap;
        }
        // Every step after the one before (two taps on one grid line: the next line).
        const double gap = snap > 0.0 ? snap : 1.0 / 64.0;
        if (beat < tapping.lastBeat + gap - 1.0e-9) beat = tapping.lastBeat + gap;
        beat = std::max (0.0, beat);

        auto& notes = proc.phrase.notes;
        const auto& step = tapping.steps[tapping.next];
        const double shift = beat - notes[(size_t) step.front()].start;
        for (int i : step)
        {
            auto& n = notes[(size_t) i];
            n.start += shift;
            setTupletChain (n, {});   // its own time now, not a tuplet place
            proc.liveNoteOn (n.string, n.fret);   // hear it
            juce::Component::SafePointer<PhrasePanel> safe (this);
            juce::Timer::callAfterDelay (220, [safe, s = n.string] { if (safe != nullptr) safe->proc.liveNoteOff (s); });
        }
        tapping.lastBeat = beat;
        ++tapping.next;
        tab.repaint();
        if (tapping.next >= tapping.steps.size()) endTapRhythm (true);
        else statusLabel.setText ("Tap rhythm: " + juce::String ((int) tapping.next) + " of " + juce::String ((int) tapping.steps.size())
                                  + " tapped. Esc stops.", juce::dontSendNotification);
    }

    void PhrasePanel::endTapRhythm (bool keep)
    {
        if (! tapping.on) return;
        tapping.on = false;
        proc.cancelCountIn();
        proc.setInternalPlaying (false);
        proc.forceClicks = false;
        proc.playbackPhrase.reset();
        proc.loopStart = tapping.loopStart;
        proc.loopEnd = tapping.loopEnd;
        tapRhythmButton.setToggleState (false, juce::dontSendNotification);

        if (! keep)
        {
            proc.phrase = tapping.before;
            proc.dropLastStep();   // nothing changed: no Undo step
            commit();
            statusLabel.setText ("Tap rhythm stopped: nothing was changed.", juce::dontSendNotification);
            return;
        }

        auto& notes = proc.phrase.notes;
        // A note does not ring into a later tapped note on its string (the lengths are not set by the taps).
        for (size_t k = 0; k < tapping.steps.size(); ++k)
            for (int i : tapping.steps[k])
            {
                auto& n = notes[(size_t) i];
                for (size_t later = k + 1; later < tapping.steps.size(); ++later)
                    if (std::any_of (tapping.steps[later].begin(), tapping.steps[later].end(),
                                     [&] (int j) { return notes[(size_t) j].string == n.string; }))
                    {
                        const double next = notes[(size_t) tapping.steps[later].front()].start;
                        if (n.start + n.length > next) n.length = std::max (1.0 / 64.0, next - n.start);
                        break;
                    }
            }
        // The notes after the selection move along with its last step, so nothing overlaps.
        std::vector<bool> tapped (notes.size(), false);
        std::vector<NoteEvent> done;
        for (const auto& step : tapping.steps)
            for (int i : step) { tapped[(size_t) i] = true; done.push_back (notes[(size_t) i]); }
        const double moved = notes[(size_t) tapping.steps.back().front()].start - tapping.oldLastStart;
        double end = 0.0;
        for (size_t i = 0; i < notes.size(); ++i)
        {
            if (! tapped[i] && notes[i].start > tapping.oldLastStart + 1.0e-9)
            {
                notes[i].start += moved;
                shiftTuplets (notes[i], moved);
            }
            end = std::max (end, notes[i].start + notes[i].length);
        }
        growToHold (proc.phrase, end);
        tab.cursor = notes[(size_t) tapping.steps.back().front()].start;
        commit();
        selectMatching (done);
        statusLabel.setText ("Tap rhythm: done, " + juce::String ((int) tapping.steps.size()) + " steps placed. Undo takes it back.",
                             juce::dontSendNotification);
    }

    // -----------------------------------------------------------------------
    // Recording the real guitar
    // -----------------------------------------------------------------------
    void PhrasePanel::startRecording()
    {
        if ((int) proc.params.getRawParameterValue (ParamIDs::trackMode)->load() == 0)
        {
            recordButton.setToggleState (false, juce::dontSendNotification);
            statusLabel.setText ("Turn on guitar tracking first (Guitar -> MIDI tab).", juce::dontSendNotification);
            return;
        }

        PhraseRecorder::Settings s;
        s.firstChannel = proc.midiSettings.firstChannel;
        s.bendRange    = proc.midiSettings.bendRange;
        s.bpm          = proc.currentBpm();
        s.snapBeats    = snapBeatsOf (snapBox.getSelectedId());
        s.startAt      = tab.cursor;
        s.barBeats     = barLengthAt (proc.phrase, tab.cursor);
        Phrase bars;   // only the time signatures (the recorder keeps a copy)
        bars.beatsPerBar = proc.phrase.beatsPerBar;
        bars.beatUnit = proc.phrase.beatUnit;
        bars.meters = proc.phrase.meters;
        s.barStartOf = [bars] (double beat) { return barStartAt (bars, beat); };
        recorder.start (proc.instrument, s);

        // Throw away anything left from before, then start.
        while (proc.popRecordEvents (recordBuffer.data(), (int) recordBuffer.size()) > 0) {}
        recordStarted = false;
        lastRecordBeat = 0.0;
        playbackForRecording = false;

        // Count-in: only when nothing plays. One bar of clicks, then Play and the recording start at the cursor's bar.
        if (countInToggle.getToggleState() && ! proc.isInternalPlaying() && proc.playheadBeat.load() < 0)
        {
            playbackForRecording = true;
            proc.startCountIn (barStartAt (proc.phrase, tab.cursor), true);
            statusLabel.setText ("Count-in: get ready...", juce::dontSendNotification);
            return;
        }
        proc.recordingGuitar = true;
        statusLabel.setText ("Recording... play your guitar. Press the red button to stop.", juce::dontSendNotification);
    }

    void PhrasePanel::drainRecording()
    {
        int n = 0;
        while ((n = proc.popRecordEvents (recordBuffer.data(), (int) recordBuffer.size())) > 0)
            for (int i = 0; i < n; ++i)
            {
                const auto& e = recordBuffer[(size_t) i];
                if (! recordStarted)
                {
                    recordStarted = true;
                    recorder.setAlignToBars (e.aligned);
                }
                recorder.add (e.beat, e.status, e.data1, e.data2);
                lastRecordBeat = std::max (lastRecordBeat, e.beat);
            }
    }

    void PhrasePanel::stopRecording()
    {
        proc.recordingGuitar = false;
        drainRecording();
        recordButton.setToggleState (false, juce::dontSendNotification);
        if (playbackForRecording)
        {
            proc.setInternalPlaying (false); // Play was started by the count-in
            playbackForRecording = false;
        }

        auto notes = recorder.finish (lastRecordBeat + 0.25); // notes still ringing end here
        if (notes.empty())
        {
            statusLabel.setText ("Nothing was recorded. Is the guitar tracked (green notes on the fretboard)?", juce::dontSendNotification);
            return;
        }

        pushUndo();

        // Chord groups from the recorder start at 0: move them after the phrase's own groups.
        int groups = 0;
        double end = 0.0;
        for (auto& n : notes)
        {
            if (n.group >= 0) { groups = std::max (groups, n.group + 1); n.group += proc.phrase.nextGroup; }
            end = std::max (end, n.start + n.length);
            proc.phrase.notes.push_back (n);
        }
        proc.phrase.nextGroup += groups;

        // Make the phrase long enough (1, 2, 4 ... kMaxBars bars, as in the Length box).
        growInPowersOfTwo (proc.phrase, end);

        tab.cursor = std::min (end, proc.phrase.lengthBeats - stepBeats());
        tab.selected = -1;
        commit();
        statusLabel.setText ("Recorded " + juce::String ((int) notes.size()) + " notes. Undo removes the whole take.",
                             juce::dontSendNotification);
    }

    // -----------------------------------------------------------------------
    void PhrasePanel::fillBarsFrom()
    {
        const bool before = loadingControls;
        loadingControls = true;
        shownRhythm = proc.rhythmVersion();
        const auto& p = proc.polyrhythm;
        auto named = [&p] (const juce::String& name, int source)
        {
            MeterChange m;
            const int layer = source < 0 ? polyBarLayer (p) : source;
            if (layer >= 0 && p.layers[(size_t) layer].ownBars) return name + " (" + juce::String (polyBarsText (p.layers[(size_t) layer])) + ")";
            return polyBarAsMeter (p, source, 0, m) ? name + ": " + juce::String (m.name()) : name + " (no time signature)";
        };
        barsFromBox.clear (juce::dontSendNotification);
        barsFromBox.addItem ("My own", 1);
        barsFromBox.addItem (named ("The rhythm", -1), 2);
        for (int i = 0; i < p.numLayers; ++i) barsFromBox.addItem (named ("Layer " + juce::String (i + 1), i), i + 3);
        // A layer that is gone counts as the rhythm.
        barsFromBox.setSelectedId (proc.rhythmBarsFrom >= p.numLayers ? 2 : proc.rhythmBarsFrom + 3, juce::dontSendNotification);
        loadingControls = before;
    }

    juce::String PhrasePanel::barsFromStatus() const
    {
        if (! proc.rhythmBarsPossible)
            return "These bars are no time signature (or the flag is not on a 16th), so the tab keeps its own bars.";
        const int bar = proc.phrase.barAt (proc.rhythmStart() + 1.0e-6);
        if (proc.rhythmParts().size() > 1) return "Bars from each rhythm, from its flag on. The notes stay in time.";
        return "Bars from " + (proc.rhythmBarsFrom < 0 || proc.rhythmBarsFrom >= proc.polyrhythm.numLayers ? juce::String ("the rhythm")
                                                                                        : "layer " + juce::String (proc.rhythmBarsFrom + 1))
             + ": " + juce::String (proc.phrase.meterAt (bar).name()) + " from bar " + juce::String (proc.phrase.barNumber (bar)) + ". The notes stay in time.";
    }

    void PhrasePanel::barsFromChanged()
    {
        if (barsFromBox.getSelectedId() == 0) return;
        if (proc.isRhythmLinked()) pushUndo();
        proc.rhythmBarsFrom = barsFromBox.getSelectedId() - 3;
        commit();
        statusLabel.setText (proc.rhythmBarsFrom == -2 ? juce::String ("The tab has its own bars.")
                             : ! proc.isRhythmLinked() ? juce::String ("Turn on Rhythm (in the bar above) to get these bars.")
                                                       : barsFromStatus(), juce::dontSendNotification);
    }

    void PhrasePanel::setTempo (int bpm)
    {
        // From the cursor's bar on: bar 1 (or the pickup) is the Tempo setting itself; a later bar gets a tempo change.
        bpm = juce::jlimit (1, 300, bpm);
        if (proc.rhythmTempoAt (tab.cursor))   // Rhythm on: the tempo of the rhythm at the cursor
        {
            const int flag = proc.rhythmPartAt (tab.cursor);
            if (std::abs (proc.rhythmParts()[(size_t) flag].rhythm.bpm - bpm) > 1.0e-6)
            {
                pushUndo();
                proc.setRhythmBpm (flag, bpm);
                if (onRhythmChanged) onRhythmChanged();
            }
            tempoBox.setText (juce::String (bpm), juce::dontSendNotification);
            statusLabel.setText ("Tempo " + juce::String (bpm) + (proc.rhythmParts().size() > 1 ? ": the tempo of the rhythm " + proc.rhythmFlagName (flag) + "."
                                                                  : juce::String (": the rhythm's tempo, here and in the Polyrhythm tab.")), juce::dontSendNotification);
            tab.repaint();
            return;
        }
        const int bar = proc.phrase.barAt (tab.cursor);
        const double first = proc.params.getRawParameterValue (ParamIDs::internalBpm)->load();
        if (bar <= 0)
        {
            if (auto* p = proc.params.getParameter (ParamIDs::internalBpm))
                p->setValueNotifyingHost (p->convertTo0to1 ((float) bpm));
            proc.phrase.setTempoFrom (0, bpm, bpm);
        }
        else if (std::abs (proc.phrase.bpmAt (bar, first) - bpm) > 1.0e-6)
        {
            pushUndo();
            proc.phrase.setTempoFrom (bar, bpm, first);
        }
        proc.phraseChanged();
        tab.repaint();
        tempoBox.setText (juce::String (bpm), juce::dontSendNotification);
        if (! proc.phrase.tempos.empty() || bar > 0)
            statusLabel.setText ("Tempo " + juce::String (bpm) + " from " + (bar == 0 && proc.phrase.pickupBeats > 0.0 ? juce::String ("the pickup")
                                 : "bar " + juce::String (proc.phrase.barNumber (bar))) + (proc.phrase.tempos.empty() ? "." : " until the next change."),
                                 juce::dontSendNotification);
    }

    double PhrasePanel::tempoNow() const
    {
        return proc.rhythmTempoAt (0.0) ? proc.rhythmParts().front().rhythm.bpm
                                        : (double) proc.params.getRawParameterValue (ParamIDs::internalBpm)->load();
    }

    double PhrasePanel::tempoAtCursor() const
    {
        if (proc.rhythmTempoAt (tab.cursor)) return proc.rhythmParts()[(size_t) proc.rhythmPartAt (tab.cursor)].rhythm.bpm;
        return proc.phrase.bpmAt (proc.phrase.barAt (tab.cursor), proc.params.getRawParameterValue (ParamIDs::internalBpm)->load());
    }

    void PhrasePanel::strumNow (int pick)
    {
        // By the tempos Play has: under the tab the rhythms' (the phrase's own ones come back after).
        auto own = proc.phrase.tempos;
        proc.phrase.tempos = heardPhrase().tempos;
        strumChords (proc.phrase, selectedIndices(), pick, strumMs.getValue(), tempoNow());
        proc.phrase.tempos = std::move (own);
    }

    Phrase PhrasePanel::heardPhrase() const
    {
        double first = 0.0;
        return proc.heardPhrase (first);
    }

    void PhrasePanel::tapTempo()
    {
        // The average of the last (up to 8) taps, as a whole number of BPM; a 2 s pause starts again.
        const double now = juce::Time::getMillisecondCounterHiRes();
        if (! taps.empty() && now - taps.back() > 2000.0) taps.clear();
        taps.push_back (now);
        if (taps.size() > 8) taps.erase (taps.begin());
        if (taps.size() < 2)
        {
            statusLabel.setText ("Tap tempo: keep tapping in time.", juce::dontSendNotification);
            return;
        }
        const double each = (taps.back() - taps.front()) / (double) (taps.size() - 1);
        const int bpm = juce::jlimit (1, 300, (int) std::lround (60000.0 / each));
        setTempo (bpm);
        statusLabel.setText ("Tempo " + juce::String (bpm) + " BPM (from " + juce::String ((int) taps.size()) + " taps).", juce::dontSendNotification);
    }

    void PhrasePanel::nudgeSelection (int direction, const juce::ModifierKeys& mods)
    {
        // Left / Right, < >: the first selected note goes to the next grid line (the others keep their distance to it):
        // the grid you see (by the zoom); Shift = 64ths, Alt = 16ths.
        const auto idx = selectedIndices();
        if (idx.empty()) return;
        const double step = mods.isShiftDown() ? 1.0 / 16.0 : mods.isAltDown() ? 0.25 : tab.lineStep();
        double first = 1.0e9;
        for (int i : idx) first = std::min (first, proc.phrase.notes[(size_t) i].start);
        moveSelection (tab.lineNext (first, direction, step) - first);
    }

    void PhrasePanel::stepLength (int direction)
    {
        // Shorter / Longer: the note's end goes to the previous / next grid line you see (a tuplet note: one of its
        // own notes); the other selected notes change as much.
        const auto idx = selectedIndices();
        if (idx.empty())
        {
            statusLabel.setText ("Select a note first (click it; drag a box over a chord to change all its notes).", juce::dontSendNotification);
            return;
        }
        const int shownIndex = tab.selected >= 0 && std::find (idx.begin(), idx.end(), tab.selected) != idx.end() ? tab.selected : idx.front();
        const auto& n = proc.phrase.notes[(size_t) shownIndex];
        const double end = n.start + n.length;
        const double target = tupletPlaceOf (n) > 0.0
            ? n.start + nextTupletLength (n.length, tupletPlaceOf (n),
                                          shortestLengthOf (n, proc.phrase.meterAt (proc.phrase.barAt (n.start)).beatUnit), direction)
            : tab.lineNext (end, direction);
        lengthenSelection (target - end);
    }

    double PhrasePanel::stepBeats() const
    {
        if (const auto* slot = slotAt (tab.cursor)) return slot->length;   // a block of the rhythm to write into
        const int id = juce::jlimit (1, 10, stepBox.getSelectedId());
        return id == 6 ? barLengthAt (proc.phrase, tab.cursor) : kStepBeats[id - 1];   // 1 bar: by the time signature at the cursor
    }

    void PhrasePanel::pushUndo()
    {
        proc.rememberStep (1);   // Play & Write's place in the tab row
    }

    void PhrasePanel::undo()
    {
        if (onUndo) onUndo();
    }

    void PhrasePanel::redo()
    {
        if (onRedo) onRedo();
    }

    void PhrasePanel::restorePhrase (const std::string& text)
    {
        proc.phrase = phraseFromText (text);
        // The rhythms' bars belong to the phrase's step: the box follows what is put back.
        if (const auto& r = proc.phrase.rhythmBars; r.on()) proc.rhythmBarsFrom = r.source;
        else if (proc.isRhythmLinked()) proc.rhythmBarsFrom = -2;
        tab.selected = -1;
        tab.selection.clear();
        insertMode = false;
        commit();
    }

    void PhrasePanel::showWriteState()
    {
        // No clicks, keys or edit buttons reach the tab while Write mode is off (Play, Undo and the neck still work).
        const bool on = writeToggle.getToggleState();
        tabViewport.setAlpha (on ? 1.0f : 0.5f);
        tabViewport.setEnabled (on);
        for (auto* b : { &deleteButton, &cutButton, &copyButton, &pasteButton, &earlierButton, &laterButton, &pitchUpButton,
                         &pitchDownButton, &shorterButton, &longerButton, &tapRhythmButton })
            b->setEnabled (on);
    }

    void PhrasePanel::commit()
    {
        // One note per string at a time: two notes on one string that start together would both sound (one MIDI
        // channel per string). Keep the selected one (just written or moved), else the newest; the other goes.
        {
            auto& notes = proc.phrase.notes;
            std::vector<int> order ((size_t) notes.size());
            for (int i = 0; i < (int) order.size(); ++i) order[(size_t) i] = i;
            std::sort (order.begin(), order.end(), [&] (int a, int b)
                       { const auto& x = notes[(size_t) a]; const auto& y = notes[(size_t) b];
                         return x.string != y.string ? x.string < y.string : x.start != y.start ? x.start < y.start : a < b; });
            std::vector<bool> gone (notes.size(), false);
            auto chosen = [&] (int i) { return i == tab.selected || tab.isSelected (i); };
            for (size_t k = 0; k + 1 < order.size(); ++k)
            {
                int a = order[k];
                for (size_t m = k + 1; m < order.size(); ++m)
                {
                    const int b = order[m];
                    if (notes[(size_t) b].string != notes[(size_t) a].string
                        || std::abs (notes[(size_t) b].start - notes[(size_t) a].start) > 1.0e-6) break;
                    if (gone[(size_t) a] || gone[(size_t) b]) continue;
                    const bool keepA = chosen (a) && ! chosen (b);
                    gone[(size_t) (keepA ? b : a)] = true;
                    if (! keepA) a = b;
                }
            }
            if (std::find (gone.begin(), gone.end(), true) != gone.end())
            {
                std::vector<int> newIndex (notes.size(), -1);
                std::vector<NoteEvent> kept;
                for (size_t i = 0; i < notes.size(); ++i)
                    if (! gone[i]) { newIndex[i] = (int) kept.size(); kept.push_back (notes[i]); }
                notes = std::move (kept);
                auto remap = [&] (int i) { return i >= 0 && i < (int) newIndex.size() ? newIndex[(size_t) i] : -1; };
                tab.selected = remap (tab.selected);
                std::vector<int> sel;
                for (int i : tab.selection) if (const int j = remap (i); j >= 0) sel.push_back (j);
                tab.selection = sel;
            }
        }
        proc.phrase.sort();
        proc.phraseChanged();
        refresh();
    }

    NoteEvent PhrasePanel::noteFromControls (FretPos pos) const
    {
        NoteEvent n;
        n.string    = pos.string;
        n.fret      = pos.fret;
        n.start     = tab.cursor;
        n.length    = stepBeats();
        n.velocity  = (int) velocity.getValue();
        n.technique = boxTechnique();
        n.pick      = juce::jlimit (0, 2, pickBox.getSelectedId() - 1);
        // Bends and slides come from the Bend / Slide buttons (applyArmedBend / applyArmedSlide), not from here.
        n.vibrato       = vibratoToggle.getToggleState();
        n.vibratoDepth  = vibDepth.getValue();
        n.vibratoRateHz = vibRate.getValue();
        n.vibratoShape  = juce::jlimit (1, 3, vibShapeBox.getSelectedId()) - 1;
        n.vibratoPerBeat = kVibPerBeat[(size_t) juce::jlimit (1, (int) std::size (kVibPerBeat), vibSyncBox.getSelectedId()) - 1];
        n.tremolo       = kTremoloPicks[(size_t) juce::jlimit (1, (int) std::size (kTremoloPicks), tremoloBox.getSelectedId()) - 1];
        n.letRing       = letRingToggle.getToggleState();
        n.palmMute      = palmMuteToggle.getToggleState();
        n.accent        = accentToggle.getToggleState();
        return n;
    }

    void PhrasePanel::toggleKeyTechnique (Technique t)
    {
        // The Technique box shows it and the notes written next use it. The same key again = back to Normal; another of
        // A / D / S takes over (one at a time). Not sent on: the selected note (the one just written) keeps its technique.
        const bool off = boxTechnique() == t;
        techniqueBox.setSelectedId ((int) (off ? Technique::Normal : t) + 1, juce::dontSendNotification);
        memory.captureAll();
        const juce::String name (techniqueName (t));
        statusLabel.setText (off ? name + " off: the next notes are normal."
                                 : name + " on: every note you write now is a " + name.toLowerCase() + ". The same key again turns it off.",
                             juce::dontSendNotification);
    }

    void PhrasePanel::toggleKeyPick (int pick)
    {
        // Like A / D / S, but notes selected by hand get it too (a chord: its strum direction). The same key again = none.
        const bool chosen = selectionByHand && ! tab.selection.empty()
                         && tab.selected >= 0 && tab.selected < (int) proc.phrase.notes.size();
        const int now = chosen ? proc.phrase.notes[(size_t) tab.selected].pick : pickBox.getSelectedId() - 1;
        const bool off = now == pick;
        pickBox.setSelectedId ((off ? 0 : pick) + 1, juce::dontSendNotification);
        memory.captureAll();
        if (chosen) applyControlsToSelected();
        const juce::String name (pick == 1 ? "Down stroke" : "Up stroke");
        statusLabel.setText (name + (off ? " off" : " on") + (chosen ? " for the selected notes and the next ones" : " for the next notes")
                             + (off ? " (no sign; a chord strums down)." : pick == 2 ? " (a chord strums up). The same key again turns it off."
                                                                                     : " (a chord strums down). The same key again turns it off."),
                             juce::dontSendNotification);
    }

    Technique PhrasePanel::boxTechnique() const
    {
        // Nothing chosen (e.g. "Palm mute" remembered from before it became a switch) = Normal.
        const int id = techniqueBox.getSelectedId();
        return id >= 1 && id <= (int) Technique::NumTechniques ? (Technique) (id - 1) : Technique::Normal;
    }

    void PhrasePanel::loadControlsFrom (const NoteEvent& n)
    {
        loadingControls = true;
        techniqueBox.setSelectedId ((int) n.technique + 1, juce::dontSendNotification);
        pickBox.setSelectedId (n.pick + 1, juce::dontSendNotification);
        velocity.setValue (n.velocity, juce::dontSendNotification);

        vibratoToggle.setToggleState (n.vibrato, juce::dontSendNotification);
        double widest = 0.0;   // a drawn width curve: its widest point
        for (const auto& b : n.vibratoCurve) widest = std::max (widest, b.semitones);
        vibDepth.setValue (widest > 0.0 ? widest : n.vibratoDepth, juce::dontSendNotification);
        vibRate.setValue (n.vibratoRateHz, juce::dontSendNotification);
        vibShapeBox.setSelectedId (n.vibratoShape + 1, juce::dontSendNotification);
        int sync = 1, trem = 1;
        for (int i = 0; i < (int) std::size (kVibPerBeat); ++i) if (std::abs (kVibPerBeat[i] - n.vibratoPerBeat) < 1.0e-9) sync = i + 1;
        for (int i = 0; i < (int) std::size (kTremoloPicks); ++i) if (kTremoloPicks[i] == n.tremolo) trem = i + 1;
        vibSyncBox.setSelectedId (sync, juce::dontSendNotification);
        vibRate.setEnabled (sync == 1);
        tremoloBox.setSelectedId (trem, juce::dontSendNotification);
        letRingToggle.setToggleState (n.letRing, juce::dontSendNotification);
        palmMuteToggle.setToggleState (n.palmMute, juce::dontSendNotification);
        accentToggle.setToggleState (n.accent, juce::dontSendNotification);
        loadingControls = false;
    }

    void PhrasePanel::setKeyAtCursor()
    {
        if (loadingControls) return;
        const int bar = proc.phrase.barAt (tab.cursor);
        const int id = keyBox.getSelectedId();
        KeyChange k;
        k.bar = bar;
        k.automatic = id <= 1;
        k.minor = id >= 15;
        k.fifths = k.automatic ? 0 : (k.minor ? id - 15 : id - 2) - 6;

        pushUndo();
        auto& keys = proc.phrase.keys;
        keys.erase (std::remove_if (keys.begin(), keys.end(), [bar] (const KeyChange& c) { return c.bar == bar; }), keys.end());
        keys.push_back (k);
        std::sort (keys.begin(), keys.end(), [] (const KeyChange& a, const KeyChange& b) { return a.bar < b.bar; });
        // A part with the same key as the part before is no change (and Auto at bar 1 is the start anyway).
        KeyChange before;
        std::vector<KeyChange> kept;
        for (const auto& c : keys)
        {
            if (! sameKey (c, before)) kept.push_back (c);
            before = c;
        }
        keys = kept;
        commit();
        statusLabel.setText ("Key from bar " + juce::String (proc.phrase.barNumber (bar)) + ": " + keyChoiceName (k)
                             + (k.automatic ? " (guessed from the notes of this part)." : "."), juce::dontSendNotification);
    }

    void PhrasePanel::applyControlsToSelected()
    {
        if (loadingControls || tab.selected < 0 || tab.selected >= (int) proc.phrase.notes.size())
            return;

        // The controls show the selected note: what differs from it now is what was just changed. Only that goes to
        // every selected note (each keeps its other settings; bends and slides are not in the controls).
        const auto shown = proc.phrase.notes[(size_t) tab.selected];
        const auto c = noteFromControls ({ shown.string, shown.fret });
        const bool technique = c.technique != shown.technique, pick = c.pick != shown.pick, velocity = c.velocity != shown.velocity,
                   vibrato = c.vibrato != shown.vibrato, depth = c.vibratoDepth != shown.vibratoDepth,
                   rate = c.vibratoRateHz != shown.vibratoRateHz, ring = c.letRing != shown.letRing,
                   shape = c.vibratoShape != shown.vibratoShape, sync = c.vibratoPerBeat != shown.vibratoPerBeat,
                   tremolo = c.tremolo != shown.tremolo, mute = c.palmMute != shown.palmMute, accent = c.accent != shown.accent;
        if (! (technique || pick || velocity || vibrato || depth || rate || ring || shape || sync || tremolo || mute || accent))
            return;

        pushUndo();
        for (int i : selectedIndices())
        {
            auto& n = proc.phrase.notes[(size_t) i];
            if (technique) n.technique = c.technique;
            if (pick)      n.pick = c.pick;
            if (velocity)  n.velocity = c.velocity;
            if (vibrato)   n.vibrato = c.vibrato;
            if (depth)
            {
                // A drawn width curve keeps its shape: it is scaled so its widest point is the new width.
                double widest = 0.0;
                for (const auto& b : n.vibratoCurve) widest = std::max (widest, b.semitones);
                if (widest > 0.0)
                    for (auto& b : n.vibratoCurve) b.semitones *= c.vibratoDepth / widest;
                n.vibratoDepth = c.vibratoDepth;
            }
            if (rate || sync) n.vibratoCycles = 0;   // a speed chosen: by the speed again, not a count of waves
            if (rate)      n.vibratoRateHz = c.vibratoRateHz;
            if (ring)      n.letRing = c.letRing;
            if (shape)     n.vibratoShape = c.vibratoShape;
            if (sync)      n.vibratoPerBeat = c.vibratoPerBeat;
            if (tremolo)   n.tremolo = c.tremolo;
            if (mute)      n.palmMute = c.palmMute;
            if (accent)    n.accent = c.accent;
        }
        // A pick stroke on a chord is its strum direction too (the whole chord, the time from the Strum slider).
        if (pick)
            strumNow (c.pick);
        proc.phraseChanged();
        tab.repaint();
    }

    void PhrasePanel::writeNote (FretPos pos, double at, bool stack)
    {
        const bool rewrite = at >= 0.0; // a guitar note moved to another string: put it back where it was written
        auto& notes = proc.phrase.notes;
        // One written note clicked in the tab view: this note replaces it (same spot and length); the next ones insert.
        std::optional<NoteEvent> replacing;
        if (! rewrite && writeToggle.getToggleState() && selectionByHand && tab.selection.size() == 1
            && tab.selected >= 0 && tab.selected < (int) notes.size())
        {
            replacing = notes[(size_t) tab.selected];
            tab.cursor = replacing->start;
        }

        auto n = noteFromControls (pos);
        if (rewrite) n.start = at;
        if (replacing) n.length = replacing->length;
        else if (const auto* slot = slotAt (n.start))   // a block of the rhythm to write into: its length and tuplets
        {
            n.length = slot->length;
            setTupletChain (n, slot->chain);
        }

        if (replacing)
        {
            pushUndo();
            notes.erase (std::remove_if (notes.begin(), notes.end(), [&] (const NoteEvent& m)
                         { return m.string == replacing->string && m.fret == replacing->fret && std::abs (m.start - replacing->start) < 1e-9; }),
                         notes.end());
            insertMode = true;
            roomMadeAt = replacing->start;
        }
        else if (insertMode && ! rewrite && std::abs (tab.cursor - roomMadeAt) > 1.0e-9)
        {
            pushUndo();
            makeRoom (tab.cursor, stepBeats());
            roomMadeAt = tab.cursor;
        }
        else
        {
            if (std::any_of (notes.begin(), notes.end(), [&] (const NoteEvent& m)
                             { return m.string == n.string && m.fret == n.fret && std::abs (m.start - n.start) < 1e-9; }))
                return; // already there (the same click twice)
            pushUndo();
        }
        // Bend: the note before may bend to this pitch instead (then no new note). Slide: the note before slides into it.
        std::optional<NoteEvent> bent;
        if (bendArmed != 0 && ! rewrite)
            bent = applyArmedBend (n);
        else if (slideArmed != 0 && ! rewrite)
            applyArmedSlide (n);
        if (! bent)
        {
            notes.push_back (n);
            loadControlsFrom (n);    // the controls show the new (selected) note
        }
        proc.phrase.sort();

        // Select the new note (or the bent one) so it can be edited right away.
        const auto& chosen = bent ? *bent : n;
        for (int i = 0; i < (int) notes.size(); ++i)
        {
            const auto& m = notes[(size_t) i];
            if (m.string == chosen.string && m.fret == chosen.fret && std::abs (m.start - chosen.start) < 1e-9)
                tab.selected = i;
        }

        tab.selection = { tab.selected };
        selectionByHand = false;   // Backspace now goes one step back, not "delete the selection"
        // Guitar: chord: the cursor stays, so guitar notes stack into one chord (until Enter / Next step). Clicks always move.
        if (! stack && ! rewrite)
        {
            const double next = replacing ? -1.0 : slotAfter (tab.cursor);   // the rhythm's next block
            tab.cursor = replacing ? replacing->start + replacing->length : next >= 0.0 ? next : tab.cursor + stepBeats();
            if (tab.cursor >= proc.phrase.lengthBeats - 1e-9)
            {
                if (proc.phrase.barCount() < kMaxBars) addBar (proc.phrase);   // past the end: one more bar
                else tab.cursor = 0.0;
            }
        }
        commit();
        if (replacing)
            statusLabel.setText ("Replaced. Insert is on: the next notes push everything after them to the right (all strings). "
                                 "Click an empty place in the tab view to stop.", juce::dontSendNotification);
    }

    void PhrasePanel::makeRoom (double at, double beats)
    {
        // Every note from "at" on (all strings) moves right; the phrase grows (whole bars, up to kMaxBars) to hold them.
        double end = 0.0;
        for (auto& m : proc.phrase.notes)
        {
            if (m.start >= at - 1.0e-9)
            {
                m.start += beats;
                shiftTuplets (m, beats);
            }
            end = std::max (end, m.start + m.length);
        }
        if (end > proc.phrase.lengthBeats)
            growToHold (proc.phrase, end);
    }

    void PhrasePanel::nextStep()
    {
        // An armed slide with no note: the notes ending at the cursor slide out.
        if (slideArmed != 0)
        {
            std::vector<NoteEvent*> ending;
            for (auto& m : proc.phrase.notes)
                if (m.start < tab.cursor - 1e-9 && std::abs (m.start + m.length - tab.cursor) < 1.0e-3)
                    ending.push_back (&m);
            if (! ending.empty())
            {
                pushUndo();
                for (auto* m : ending)
                {
                    m->slide = slideArmed > 0 ? SlideType::SlideOutUp : SlideType::SlideOutDown;
                    m->slideDistance = 3;
                    m->slideStart = 1.0 - 0.25 * std::abs (slideArmed);   // slower = the glide starts earlier
                }
                slideArmed = 0;
                updateArmedButtons();
                proc.phraseChanged();
            }
        }

        if (insertMode && std::abs (tab.cursor - roomMadeAt) > 1.0e-9)   // Insert: a rest pushes the rest to the right too
        {
            pushUndo();
            makeRoom (tab.cursor, stepBeats());
            roomMadeAt = tab.cursor;   // the rest's spot (the next note, after it, makes room again)
            proc.phraseChanged();
        }
        const double step = stepBeats(), next = slotAfter (tab.cursor);   // a rest is one block of the rhythm to write into
        tab.cursor = next >= 0.0 ? next : tab.cursor + step;
        if (tab.cursor >= proc.phrase.lengthBeats - 1e-9)
        {
            if (proc.phrase.barCount() < kMaxBars) addBar (proc.phrase);   // past the end: one more bar
            else tab.cursor = 0.0;
            proc.phraseChanged();
        }
        refresh();
    }

    namespace
    {
        // Rhythm...: the Polyrhythm tab's step editor in a pop-up.
        // On notes: their rhythm. Every change is written into the phrase at once, always from the notes as they were when
        // it opened (or the Steps box last changed), so the notes keep their pitches. More or fewer steps on top move the
        // notes after them (all strings). Its own Undo / Redo while it is open; one Undo step in the app for all of it.
        // With no notes: a rhythm to write into from the cursor; the next notes written go into its blocks.
        class RhythmPopup : public juce::Component, public RhythmTreeSource
        {
        public:
            RhythmPopup (Phrase& p, std::vector<int> chosen, double beat)
                : phrase (p), original (p), base (p), atOpen (std::move (chosen)), beatLength (beat)
            {
                title.setFont (juce::FontOptions (14.0f, juce::Font::bold));
                addAndMakeVisible (title);
                for (int k = 1; k <= 8; ++k) stepBox.addItem ("Steps of " + juce::String (k) + (k == 1 ? " beat" : " beats"), k);
                stepBox.setTooltip ("Steps\nHow long the blocks on top are, in beats of the time signature. Longer steps hold "
                                    "tuplets over several beats: steps of 2 beats split in 3 = quarter-note triplets; 5 in "
                                    "steps of 2 = five 8ths in the time of four; 5 in steps of 3 = five quarters in the time of three.");
                stepBox.onChange = [this] { rebuild(); };
                addAndMakeVisible (stepBox);
                orderToggle.setToggleState (inOrder, juce::dontSendNotification);
                orderToggle.setTooltip ("Notes in order\nOn: the selected notes (a chord counts as one) go onto the notes of the "
                                        "rhythm one after another, each as long as its block. Make a beat 3 parts and the next "
                                        "3 notes become a triplet, 5 parts = a quintuplet; notes that find no block are left out "
                                        "(the status line says how many), blocks after the last note stay empty.\n"
                                        "Off: each block keeps its own note; a block split in parts plays its note in each part "
                                        "(a note repeated as a triplet), and notes that rang over other notes (a bass under a "
                                        "melody) keep ringing.");
                orderToggle.onClick = [this]
                {
                    inOrder = orderToggle.getToggleState();
                    if (at > 0) write();
                };
                addAndMakeVisible (orderToggle);
                undoButton.setTooltip ("Undo (Ctrl + Z here)\nThe change before, in this window.");
                redoButton.setTooltip ("Redo (Ctrl + Y here)\nThe change you took back.");
                resetButton.setTooltip ("Reset\nThe notes as they were when this window opened.");
                doneButton.setTooltip ("Done (Esc)\nCloses this window. The notes stay as they are now; one Ctrl + Z in the tab takes "
                                       "all the changes back.");
                theme::primary (doneButton);
                undoButton.onClick = [this] { step (-1); };
                redoButton.onClick = [this] { step (1); };
                resetButton.onClick = [this] { reset(); };
                doneButton.onClick = [this] { if (auto* box = findParentComponentOfClass<juce::CallOutBox>()) box->dismiss(); };
                for (auto* b : { &undoButton, &redoButton, &resetButton, &doneButton }) addAndMakeVisible (b);
                addAndMakeVisible (tree);
                setWantsKeyboardFocus (true);
                juce::Desktop::getInstance().addGlobalMouseListener (&wheelPass);
            }

            ~RhythmPopup() override { juce::Desktop::getInstance().removeGlobalMouseListener (&wheelPass); }

            // On notes: the first tree (steps of a beat, or as long as the longest tuplet); false = it cannot be shown
            // (error says why).
            bool start (juce::String& error)
            {
                title.setText ("Rhythm of the selected notes", juce::dontSendNotification);
                std::string why;
                if (! rhythmOfNotes (phrase, atOpen, sel, &why)) { error = why; return false; }
                stepBox.setSelectedId (juce::jlimit (1, 8, (int) std::lround (sel.stepBeats / beatLength)), juce::dontSendNotification);
                history = { sel.steps };
                at = 0;
                current = sel.notes;
                layout();
                return true;
            }

            // No notes: a rhythm to write into from `from` (the one made before, or one block of a beat).
            void startWriting (double from, int beatUnit, std::vector<PolyNode> steps, int beatsPerStep)
            {
                writing = true;
                title.setText ("Rhythm to write into", juce::dontSendNotification);
                orderToggle.setVisible (false);
                resetButton.setButtonText ("Clear");
                resetButton.setTooltip ("Clear\nNo rhythm to write into: the next notes go by the Step box again.");
                doneButton.setTooltip ("Done (Esc)\nCloses this window. The next notes you write go into the blocks, one after "
                                       "another (Enter = a rest = one block left empty); the tab view marks the blocks still to "
                                       "fill. After the last one, notes go by the Step box again.");
                sel.from = from;
                sel.beatUnit = beatUnit;
                sel.stepBeats = beatsPerStep * beatLength;
                sel.steps = steps.empty() ? std::vector<PolyNode> (1) : steps;
                stepBox.setSelectedId (juce::jlimit (1, 8, beatsPerStep), juce::dontSendNotification);
                history = { sel.steps };
                at = 0;
                layout();
            }

            std::function<void()> beforeFirstChange;                           // the app's Undo step
            // The phrase changed: these notes are the selection's now (cut: other notes ringing into them end there).
            // Returns them after the phrase was sorted.
            std::function<std::vector<int> (std::vector<int>, bool)> changed;
            // Writing: the rhythm to write into changed (no steps = none), its steps' length.
            std::function<void (const std::vector<PolyNode>&, double)> rhythmChanged;
            std::function<void (const juce::String&)> say;                     // the status line
            // The mouse wheel outside this window (the window blocks those events; they still reach global listeners).
            std::function<void (const juce::MouseEvent&, const juce::MouseWheelDetails&)> onWheelOutside;

            // ---- The step editor's source
            bool hasTree() const override { return true; }
            std::vector<PolyNode> treeSteps() const override { return history[(size_t) at]; }
            bool storeTree (std::vector<PolyNode> steps) override
            {
                if (depthOf (steps) > kMaxPolyDepth || leavesOf (steps) > 256 || (int) steps.size() > kMaxPolyPulses)
                {
                    say ("Too many parts (" + juce::String (kMaxPolyPulses) + " steps, 256 blocks, groups 8 deep at most).");
                    return false;
                }
                history.resize ((size_t) at + 1);
                history.push_back (steps);
                ++at;
                write();
                return true;
            }
            double treeBeats() const override { return sel.stepBeats * (double) history[(size_t) at].size(); }
            juce::Colour treeColour() const override { return theme::accent; }
            juce::String hintText() const override
            {
                return writing ? "Alt + click = split a block, Shift + click = one more beside it, click = a rest (left empty). Ctrl + Z / Y: undo / redo here."
                               : "Alt + click = split it, click a note = rest / note again, Shift + click = one more beside it. Ctrl + Z / Y: undo / redo here.";
            }
            juce::String wholeName() const override { return writing ? "Rhythm" : "Selection"; }
            juce::String stepName() const override { return std::abs (sel.stepBeats - beatLength) < 1.0e-9 ? "Beat" : "Step"; }
            bool usesChance() const override { return false; }
            bool splitKeepsRests() const override { return true; }
            bool ringsOn (int hit) const override
            {
                if (writing) return false;
                const auto leaves = rhythmLeaves (history[(size_t) at], sel.from, sel.stepBeats, sel.beatUnit);
                if (hit < 0 || hit >= (int) leaves.size()) return false;
                const double t = leaves[(size_t) hit].at;
                for (int i : current)
                    if (i >= 0 && i < (int) phrase.notes.size())
                        if (const auto& n = phrase.notes[(size_t) i]; n.start < t - 1.0e-6 && n.start + n.length > t + 1.0e-6) return true;
                return false;
            }
            juce::String hitName (int hit) const override
            {
                const auto leaves = rhythmLeaves (history[(size_t) at], sel.from, sel.stepBeats, sel.beatUnit);
                if (writing || hit < 0 || hit >= (int) leaves.size())
                {
                    // Writing: the how-manyth note goes here.
                    int count = 0;
                    for (int k = 0; k <= hit && k < (int) leaves.size(); ++k) count += leaves[(size_t) k].rest ? 0 : 1;
                    return juce::String (count);
                }
                // The frets of its notes, as they are written.
                auto has = [this] (int tag) { return tag >= 0 && tag < (int) sel.tagNotes.size() && ! sel.tagNotes[(size_t) tag].empty(); };
                int src = -1;
                if (inOrder)
                {
                    int count = 0;
                    for (int k = 0; k < hit; ++k) count += leaves[(size_t) k].rest ? 0 : 1;
                    for (int t = 0; t < (int) sel.tagNotes.size() && src < 0; ++t)
                        if (has (t) && count-- == 0) src = t;
                    if (src < 0) return "-";   // no note left for it
                }
                else
                {
                    for (int k = 0; k <= hit; ++k)
                        if (! leaves[(size_t) k].rest) src = has (leaves[(size_t) k].tag) ? leaves[(size_t) k].tag : src;
                    for (int k = hit + 1; src < 0 && k < (int) leaves.size(); ++k)
                        if (has (leaves[(size_t) k].tag)) src = leaves[(size_t) k].tag;
                    if (src < 0) return juce::String (hit + 1);
                }
                auto column = sel.tagNotes[(size_t) src];
                std::sort (column.begin(), column.end(), [this] (int a, int b) { return base.notes[(size_t) a].string > base.notes[(size_t) b].string; });
                juce::StringArray frets;
                for (int i : column) frets.add (juce::String (base.notes[(size_t) i].fret));
                return frets.joinIntoString ("+");
            }
            juce::String hitTooltip (int hit, bool rest, double beats, int) const override
            {
                if (writing)
                    return rest ? "Rest\nLeft empty while you write: the cursor jumps over it. Click: a block to write into again."
                                : "Block " + hitName (hit) + "\nThe " + hitName (hit) + ". note you write goes here (" + juce::String (beats, 3)
                                  + " beats). Click: a rest (left empty). Alt + click: split it; Alt + right click: one part fewer; "
                                    "Shift + click: one more beside it; Shift + right click: remove it.";
                if (rest)
                    return juce::String (ringsOn (hit) ? "Rings on" : "Rest") + "\nNo new note starts here"
                         + (ringsOn (hit) ? " (the note before still sounds)." : ".") + " Lasts " + juce::String (beats, 3)
                         + " beats. Click: a note here again.\nAlt + click: split it into 2 rests; Shift + click: one more part "
                           "beside it; Shift + right click: remove it (its group shares the time).";
                return "Note " + hitName (hit) + " (frets)\nLasts " + juce::String (beats, 3) + " beats. Click: no new note here "
                       "(a rest; click again and it comes back).\nAlt + click: split it into 2 (Notes in order: the next notes move "
                       "in; off: the note is played in each part), click again for 3, 4 ... up to 31; Alt + right click: one part "
                       "fewer.\nShift + click: one more part beside it; Shift + right click: remove it (its group shares the time). "
                       "On a step on top: one more step / remove it, and the notes after the selection move along.";
            }
            juce::String tooltipText() const override
            {
                return writing
                    ? "Rhythm to write into\nThe rhythm the next notes you write go into, from the cursor: split the beat into 3 "
                      "for a triplet, a part of it again for a tuplet inside a tuplet; rests are left empty."
                    : "Step editor\nThe selected notes' rhythm as blocks: steps on top, groups above their parts. Alt + click a "
                      "block splits it into even parts (3 in a beat = a triplet); split a triplet's note again for a tuplet inside "
                      "a tuplet. The tab view (a box with the number over every tuplet) and the sheet music follow at once; one "
                      "Ctrl + Z in the tab takes it all back.";
            }
            void treeClicked() override { grabKeyboardFocus(); }
            void treeResized() override { layout(); }

            bool keyPressed (const juce::KeyPress& k) override
            {
                const bool ctrl = k.getModifiers().isCommandDown();
                const int code = k.getKeyCode();
                if (ctrl && (code == 'Z' || code == 'z') && ! k.getModifiers().isShiftDown()) { step (-1); return true; }
                if (ctrl && (code == 'Y' || code == 'y' || code == 'Z' || code == 'z')) { step (1); return true; }
                if (code == juce::KeyPress::backspaceKey && ! tree.zoomed().empty())
                {
                    auto up = tree.zoomed();
                    up.pop_back();
                    tree.zoomTo (up);
                    return true;
                }
                return false;
            }

            void resized() override
            {
                auto r = getLocalBounds().reduced (10);
                auto top = r.removeFromTop (26);
                title.setBounds (top.removeFromLeft (200));
                stepBox.setBounds (top.removeFromLeft (140));
                top.removeFromLeft (8);
                if (orderToggle.isVisible())
                {
                    orderToggle.setBounds (top.removeFromLeft (124));
                    top.removeFromLeft (4);
                }
                undoButton.setBounds (top.removeFromLeft (56));
                top.removeFromLeft (4);
                redoButton.setBounds (top.removeFromLeft (56));
                top.removeFromLeft (4);
                resetButton.setBounds (top.removeFromLeft (56));
                doneButton.setBounds (top.removeFromRight (76));
                r.removeFromTop (8);
                tree.setBounds (r.removeFromTop (tree.heightFor()));
            }

        private:
            static int depthOf (const std::vector<PolyNode>& nodes)
            {
                int d = 0;
                for (const auto& n : nodes) if (! n.parts.empty()) d = std::max (d, 1 + depthOf (n.parts));
                return d;
            }
            static int leavesOf (const std::vector<PolyNode>& nodes)
            {
                int n = 0;
                for (const auto& node : nodes) n += node.parts.empty() ? 1 : leavesOf (node.parts);
                return n;
            }

            void layout()
            {
                constexpr int width = 800;
                if (tree.getWidth() != width - 20) tree.setSize (width - 20, 10);
                setSize (width, 10 + 26 + 8 + tree.heightFor() + 10);
                resized();
                undoButton.setEnabled (at > 0);
                redoButton.setEnabled (at + 1 < (int) history.size());
            }

            // The tree now shown, written into the phrase (the first one: the notes as they were).
            void write()
            {
                const auto& steps = history[(size_t) at];
                if (writing)
                {
                    if (rhythmChanged) rhythmChanged (steps, sel.stepBeats);
                    tree.repaint();
                    layout();
                    return;
                }
                if (! changedOnce && beforeFirstChange) beforeFirstChange();
                changedOnce = true;
                phrase = base;
                // More or fewer steps on top: the notes after the selection (all strings) move along.
                const double moved = ((double) steps.size() - (double) sel.steps.size()) * sel.stepBeats;
                if (std::abs (moved) > 1.0e-9)
                    for (int i = 0; i < (int) phrase.notes.size(); ++i)
                        if (auto& n = phrase.notes[(size_t) i]; n.start >= sel.end() - 1.0e-9
                            && std::find (sel.notes.begin(), sel.notes.end(), i) == sel.notes.end())
                        {
                            n.start += moved;
                            shiftTuplets (n, moved);
                        }
                int leftOut = 0;
                const auto made = at == 0 ? sel.notes : writeRhythm (phrase, sel, steps, inOrder, &leftOut);
                if (changed) current = changed (made, at > 0);
                if (leftOut > 0)
                    say (juce::String (leftOut) + (leftOut == 1 ? " note" : " notes") + " found no block and were left out: split a "
                         "block (Alt + click) or add one (Shift + click) to make room.");
                tree.repaint();
                layout();
            }

            void step (int direction)
            {
                const int next = at + direction;
                if (next < 0 || next >= (int) history.size()) return;
                at = next;
                write();
            }

            // The Steps box: the notes as they are now, in steps of that length (writing: the same blocks, longer steps).
            void rebuild()
            {
                if (writing)
                {
                    sel.stepBeats = stepBox.getSelectedId() * beatLength;
                    write();
                    return;
                }
                RhythmSelection next;
                std::string why;
                if (! rhythmOfNotes (phrase, current, next, &why, stepBox.getSelectedId() * beatLength))
                {
                    say (why);
                    stepBox.setSelectedId (juce::jlimit (1, 8, (int) std::lround (sel.stepBeats / beatLength)), juce::dontSendNotification);
                    return;
                }
                base = phrase;
                sel = next;
                history = { sel.steps };
                at = 0;
                tree.layerChanged();
                layout();
            }

            void reset()
            {
                if (writing)
                {
                    if (rhythmChanged) rhythmChanged ({}, sel.stepBeats);
                    if (auto* box = findParentComponentOfClass<juce::CallOutBox>()) box->dismiss();
                    return;
                }
                if (! changedOnce) return;
                phrase = original;
                if (changed) current = changed (atOpen, false);
                base = phrase;
                RhythmSelection next;
                if (rhythmOfNotes (phrase, current, next, nullptr, stepBox.getSelectedId() * beatLength)
                    || rhythmOfNotes (phrase, current, next))
                    sel = next;
                history = { sel.steps };
                at = 0;
                tree.layerChanged();
                layout();
            }

            Phrase& phrase;                    // the app's phrase
            const Phrase original;             // as it was when this opened (Reset)
            Phrase base;                       // what every change is written from
            const std::vector<int> atOpen;     // the selected notes then
            RhythmSelection sel;
            std::vector<int> current;          // the selection's notes now
            std::vector<std::vector<PolyNode>> history;
            int at = 0;
            bool changedOnce = false, writing = false;
            static inline bool inOrder = true; // Notes in order (kept while the app runs)
            const double beatLength;           // one beat of the time signature (quarter notes)
            juce::Label title;
            juce::ComboBox stepBox;
            juce::ToggleButton orderToggle { "Notes in order" };
            juce::TextButton undoButton { "Undo" }, redoButton { "Redo" }, resetButton { "Reset" }, doneButton { "Done" };
            RhythmTreeView tree { *this };
            struct WheelPass : juce::MouseListener
            {
                explicit WheelPass (RhythmPopup& o) : owner (o) {}
                void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
                {
                    if (owner.onWheelOutside && e.eventComponent != nullptr && e.eventComponent->isCurrentlyBlockedByAnotherModalComponent())
                        owner.onWheelOutside (e, w);
                }
                RhythmPopup& owner;
            } wheelPass { *this };
        };
    }

    void PhrasePanel::showRhythmEditor (std::vector<int> idx)
    {
        idx.erase (std::remove_if (idx.begin(), idx.end(), [this] (int i) { return i < 0 || i >= (int) proc.phrase.notes.size(); }), idx.end());
        double first = idx.empty() ? tab.cursor : 1.0e18;
        for (int i : idx) first = std::min (first, proc.phrase.notes[(size_t) i].start);
        const auto meter = proc.phrase.meterAt (proc.phrase.barAt (first));
        const double beat = 4.0 / meter.beatUnit;
        auto popup = std::make_unique<RhythmPopup> (proc.phrase, idx, beat);
        juce::Component::SafePointer<PhrasePanel> safe (this);
        if (idx.empty())
        {
            // A rhythm to write into: the one made before (the cursor is in it), else one beat from the cursor.
            const bool again = ! slotSteps.empty() && tab.cursor >= slotFrom - 1.0e-9
                            && tab.cursor < slotFrom + slotStep * (double) slotSteps.size() - 1.0e-9;
            popup->startWriting (again ? slotFrom : tab.cursor, meter.beatUnit, again ? slotSteps : std::vector<PolyNode> {},
                                 again ? juce::jmax (1, (int) std::lround (slotStep / beat)) : 1);
            popup->rhythmChanged = [safe, from = again ? slotFrom : tab.cursor] (const std::vector<PolyNode>& steps, double step)
            {
                if (safe != nullptr) safe->setWriteRhythm (steps, from, step);
            };
        }
        else
        {
            juce::String error;
            if (! popup->start (error))
            {
                statusLabel.setText (error, juce::dontSendNotification);
                return;
            }
        }
        popup->beforeFirstChange = [safe] { if (safe != nullptr) safe->pushUndo(); };
        popup->changed = [safe] (std::vector<int> made, bool cut) -> std::vector<int>
        {
            if (safe == nullptr) return {};
            auto& notes = safe->proc.phrase.notes;
            // A note on the same string that still rings when one of these starts ends there.
            if (cut)
                for (int i : made)
                    for (int o = 0; o < (int) notes.size(); ++o)
                        if (std::find (made.begin(), made.end(), o) == made.end() && notes[(size_t) o].string == notes[(size_t) i].string
                            && notes[(size_t) o].start < notes[(size_t) i].start - 1.0e-9
                            && notes[(size_t) o].start + notes[(size_t) o].length > notes[(size_t) i].start + 1.0e-9)
                            safe->cutNote (notes[(size_t) o], notes[(size_t) i].start - notes[(size_t) o].start);
            std::vector<NoteEvent> marked;
            double end = 0.0;
            for (const auto& n : notes) end = std::max (end, n.start + n.length);   // notes after it may have moved
            for (int i : made)
                if (i >= 0 && i < (int) notes.size()) marked.push_back (notes[(size_t) i]);
            if (end > safe->proc.phrase.lengthBeats) growToHold (safe->proc.phrase, end);
            safe->commit();
            safe->selectMatching (marked);
            safe->selectionByHand = true;
            return safe->tab.selection;
        };
        popup->say = [safe] (const juce::String& text) { if (safe != nullptr) safe->statusLabel.setText (text, juce::dontSendNotification); };
        // Ctrl + wheel over the tab view still zooms it while the window is open (the page does not scroll: the window
        // would no longer sit next to the tab view).
        popup->onWheelOutside = [safe] (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
        {
            if (safe == nullptr || ! (e.mods.isCommandDown() || e.mods.isCtrlDown())) return;
            auto& tab = safe->tab;
            if (e.eventComponent == &tab || tab.isParentOf (e.eventComponent))
                tab.mouseWheelMove (e.getEventRelativeTo (&tab), w);
        };

        // Next to the whole tab view (above or below it, where there is room), so the notes stay in view while they change.
        auto* top = getTopLevelComponent();
        juce::CallOutBox::launchAsynchronously (std::move (popup), top->getLocalArea (&tab, tab.getLocalBounds()), top);
    }

    void PhrasePanel::setWriteRhythm (std::vector<PolyNode> steps, double from, double step)
    {
        slotSteps = std::move (steps);
        slotFrom = from;
        slotStep = step;
        writeSlots.clear();
        nextSlot = 0;
        if (! slotSteps.empty())
        {
            writeSlots = rhythmLeaves (slotSteps, from, step, proc.phrase.meterAt (proc.phrase.barAt (from)).beatUnit);
            while (nextSlot < writeSlots.size() && writeSlots[nextSlot].rest) ++nextSlot;
            if (nextSlot >= writeSlots.size()) writeSlots.clear();
        }
        if (writeSlots.empty()) slotSteps.clear();
        else
        {
            tab.cursor = writeSlots[nextSlot].at;
            int count = 0;
            for (const auto& s : writeSlots) count += s.rest ? 0 : 1;
            statusLabel.setText ("Rhythm to write into: the next " + juce::String (count) + " notes go into its blocks (Enter = a "
                                 "rest = a block left empty).", juce::dontSendNotification);
        }
        tab.pendingSlots.clear();
        for (size_t k = nextSlot; k < writeSlots.size(); ++k)
            if (! writeSlots[k].rest) tab.pendingSlots.push_back ({ writeSlots[k].at, writeSlots[k].length });
        if (tab.onCursorMoved) tab.onCursorMoved();
        tab.repaint();
    }

    const RhythmLeaf* PhrasePanel::slotAt (double beat) const
    {
        for (const auto& s : writeSlots)
            if (! s.rest && std::abs (s.at - beat) < 1.0e-6) return &s;
        return nullptr;
    }

    double PhrasePanel::slotAfter (double at)
    {
        for (size_t k = 0; k < writeSlots.size(); ++k)
        {
            if (writeSlots[k].rest || std::abs (writeSlots[k].at - at) > 1.0e-6) continue;
            for (size_t j = k + 1; j < writeSlots.size(); ++j)
                if (! writeSlots[j].rest)
                {
                    nextSlot = j;
                    tab.pendingSlots.clear();
                    for (size_t m = j; m < writeSlots.size(); ++m)
                        if (! writeSlots[m].rest) tab.pendingSlots.push_back ({ writeSlots[m].at, writeSlots[m].length });
                    return writeSlots[j].at;
                }
            // The last block: the rhythm is written.
            const double end = writeSlots.back().at + writeSlots.back().length;
            writeSlots.clear();
            slotSteps.clear();
            tab.pendingSlots.clear();
            statusLabel.setText ("The rhythm is written: the next notes go by the Step box again.", juce::dontSendNotification);
            return end;
        }
        return -1.0;
    }

    void PhrasePanel::deleteStepBack()
    {
        // Like Backspace in text: every note (all strings) that starts in the step before the cursor goes, notes that
        // ring into it end where it starts, then the cursor moves back one step. Later notes stay where they are.
        const double from = std::max (0.0, tab.cursor - stepBeats());
        auto& notes = proc.phrase.notes;
        auto inStep = [&] (const NoteEvent& n) { return n.start >= from - 1e-9 && n.start < tab.cursor - 1e-9; };
        auto ringsInto = [&] (const NoteEvent& n) { return n.start < from - 1e-9 && n.start + n.length > from + 1.0e-3; };
        if (std::any_of (notes.begin(), notes.end(), [&] (const NoteEvent& n) { return inStep (n) || ringsInto (n); }))
        {
            pushUndo();
            // A note that slid into a deleted one stops sliding (the slide goes with its target).
            for (auto& m : notes)
                if (m.slide == SlideType::SlideTo && ! inStep (m))
                    for (const auto& gone : notes)
                        if (inStep (gone) && gone.string == m.string && gone.fret == m.slideToFret
                            && std::abs (m.start + m.length - gone.start) < 1.0e-3)
                            m.slide = SlideType::None;
            for (auto& m : notes)
                if (ringsInto (m))
                    cutNote (m, from - m.start);
            notes.erase (std::remove_if (notes.begin(), notes.end(), inStep), notes.end());
        }
        tab.cursor = from;
        tab.selection.clear();
        tab.selected = -1;
        commit();
    }

    void PhrasePanel::cutNote (NoteEvent& m, double keep)
    {
        // The note ends after "keep" beats. A bend move that was added for the cut part (Bend button: it ends where the
        // cut starts and holds to the end) is taken back, so Backspace undoes a written bend.
        if (! m.bend.empty())
        {
            std::vector<BendPoint> beats;   // positions in beats
            for (const auto& b : m.bend) beats.push_back ({ b.position * m.length, b.semitones });
            if (beats.back().position > keep + 1.0e-3)
            {
                size_t k = beats.size();
                const double last = beats.back().semitones;
                while (k > 0 && std::abs (beats[k - 1].semitones - last) < 1.0e-6) --k;   // the hold at the end value
                if (k > 0 && beats[k].position >= keep - 1.0e-3)                        // its move ends at the cut
                    beats.resize (k);
            }
            std::vector<BendPoint> kept;
            for (size_t i = 0; i < beats.size(); ++i)
            {
                if (beats[i].position <= keep + 1.0e-6) { kept.push_back (beats[i]); continue; }
                const auto& a = beats[i - (i > 0 ? 1 : 0)];
                const double t = beats[i].position > a.position ? (keep - a.position) / (beats[i].position - a.position) : 1.0;
                kept.push_back ({ keep, a.semitones + (beats[i].semitones - a.semitones) * std::clamp (t, 0.0, 1.0) });
                break;
            }
            const bool flat = std::all_of (kept.begin(), kept.end(), [] (const BendPoint& b) { return std::abs (b.semitones) < 1.0e-6; });
            m.bend.clear();
            if (! flat)
                for (const auto& b : kept) m.bend.push_back ({ b.position / keep, b.semitones });
        }
        m.length = keep;
    }

    NoteEvent* PhrasePanel::noteEndingAt (int string, double beat)
    {
        NoteEvent* found = nullptr;
        for (auto& m : proc.phrase.notes)
            if (m.string == string && m.start < beat - 1e-9 && std::abs (m.start + m.length - beat) < 1.0e-3
                && (found == nullptr || m.start > found->start))
                found = &m;
        return found;
    }

    void PhrasePanel::armSlide (int direction)
    {
        if (! writeToggle.getToggleState())
        {
            editSelectedSlide (direction);
            return;
        }
        if (slideArmed != 0 && (slideArmed > 0) == (direction > 0))
            slideArmed = std::abs (slideArmed) >= 4 ? 0 : slideArmed + direction;   // again = slower, after the slowest = off
        else
            slideArmed = direction;
        bendArmed = 0;
        updateArmedButtons();
    }

    void PhrasePanel::armBend (int direction)
    {
        if (! writeToggle.getToggleState())
        {
            // Write mode off: take the bend off the selected note.
            if (tab.selected < 0 || tab.selected >= (int) proc.phrase.notes.size() || proc.phrase.notes[(size_t) tab.selected].bend.empty())
            {
                statusLabel.setText ("Bends are written in Write mode. With Write mode off, Bend removes the bend of the "
                                     "selected note.", juce::dontSendNotification);
                return;
            }
            pushUndo();
            proc.phrase.notes[(size_t) tab.selected].bend.clear();
            commit();
            statusLabel.setText ("Bend removed.", juce::dontSendNotification);
            return;
        }
        if (bendArmed != 0 && (bendArmed > 0) == (direction > 0))
            bendArmed = std::abs (bendArmed) >= 4 ? 0 : bendArmed + direction;   // again = slower, after the slowest = off
        else
            bendArmed = direction;
        slideArmed = 0;
        updateArmedButtons();
    }

    void PhrasePanel::updateArmedButtons()
    {
        static const char* speeds[] = { "fast", "medium", "slow", "slowest" };
        const int level = std::abs (slideArmed);
        const juce::String speed = level > 0 ? speeds[level - 1] : "";
        slideUpButton.setButtonText (slideArmed > 0 ? "Up: " + speed : juce::String ("Slide up"));
        slideDownButton.setButtonText (slideArmed < 0 ? "Down: " + speed : juce::String ("Slide down"));
        slideUpButton.setToggleState (slideArmed > 0, juce::dontSendNotification);
        slideDownButton.setToggleState (slideArmed < 0, juce::dontSendNotification);
        const juce::String bendSpeed = bendArmed != 0 ? speeds[std::abs (bendArmed) - 1] : "";
        bendUpButton.setButtonText (bendArmed > 0 ? "Bend: " + bendSpeed : juce::String ("Bend up"));
        bendDownButton.setButtonText (bendArmed < 0 ? "Release: " + bendSpeed : juce::String ("Bend down"));
        bendUpButton.setToggleState (bendArmed > 0, juce::dontSendNotification);
        bendDownButton.setToggleState (bendArmed < 0, juce::dontSendNotification);

        if (bendArmed > 0)
            statusLabel.setText ("Bend up (" + bendSpeed + "): click the pitch the note before should bend up to. No note "
                                 "before: the clicked pitch is played a whole step lower and bent up into. Press again = slower.",
                                 juce::dontSendNotification);
        else if (bendArmed < 0)
            statusLabel.setText ("Bend down (" + bendSpeed + "): click the pitch the bent note before should come back down to. "
                                 "No bent note before: the clicked note starts bent a whole step and comes down. Press again = slower.",
                                 juce::dontSendNotification);
        else if (slideArmed != 0)
            statusLabel.setText ("The next note you write slides " + juce::String (slideArmed > 0 ? "up" : "down") + " (" + speed
                                 + "): from the note just before it on the same string, else in from "
                                 + (slideArmed > 0 ? "below" : "above") + ". Enter instead of a note = the note before slides out. "
                                 "Press again = slower.", juce::dontSendNotification);
        else
            statusLabel.setText ("No bend or slide for the next note.", juce::dontSendNotification);
    }

    void PhrasePanel::applyArmedSlide (NoteEvent& n)
    {
        // The note on the same string that ends where n starts slides into it (n is its own note: "10/12");
        // with none, n slides in from nowhere. More presses = a longer glide.
        const int level = std::abs (slideArmed);
        if (auto* before = noteEndingAt (n.string, n.start); before != nullptr && before->fret != n.fret)
        {
            before->slide = SlideType::SlideTo;
            before->slideToFret = n.fret;
            before->slideStart = 1.0 - 0.25 * level;   // fast: the last quarter of the note glides; slowest: all of it
            before->slidePicked = slidePickToggle.getToggleState();
        }
        else
        {
            n.slide = slideArmed > 0 ? SlideType::SlideInBelow : SlideType::SlideInAbove;
            n.slideDistance = 3;
            n.slideInLength = 0.2 * level;             // share of the note the glide takes
        }
        slideArmed = 0;
        updateArmedButtons();
    }

    void PhrasePanel::editSelectedSlide (int direction)
    {
        // Write mode off: the slide INTO the selected note (from the note just before it, else in from nowhere).
        // Each press is slower; after the slowest it is removed.
        if (tab.selected < 0 || tab.selected >= (int) proc.phrase.notes.size())
        {
            statusLabel.setText ("Select a note first (or turn on Write mode to slide into the next note you write).",
                                 juce::dontSendNotification);
            return;
        }
        static const char* speeds[] = { "fast", "medium", "slow", "slowest" };
        pushUndo();
        auto& n = proc.phrase.notes[(size_t) tab.selected];
        juce::String what;
        if (auto* before = noteEndingAt (n.string, n.start); before != nullptr && before->fret != n.fret)
        {
            int level = before->slide == SlideType::SlideTo && before->slideToFret == n.fret
                      ? juce::jlimit (1, 4, (int) std::lround ((1.0 - before->slideStart) / 0.25)) : 0;
            level = level >= 4 ? 0 : level + 1;
            before->slide = level > 0 ? SlideType::SlideTo : SlideType::None;
            before->slideToFret = n.fret;
            before->slideStart = 1.0 - 0.25 * level;
            before->slidePicked = slidePickToggle.getToggleState();
            what = level > 0 ? "The note before slides into it (" + juce::String (speeds[level - 1]) + ")" : juce::String ("No slide into it");
        }
        else
        {
            const auto type = direction > 0 ? SlideType::SlideInBelow : SlideType::SlideInAbove;
            int level = n.slide == type ? juce::jlimit (1, 4, (int) std::lround (n.slideInLength / 0.2)) : 0;
            level = level >= 4 ? 0 : level + 1;
            n.slide = level > 0 ? type : SlideType::None;
            n.slideDistance = 3;
            n.slideInLength = 0.2 * level;
            what = level > 0 ? "It slides in from " + juce::String (direction > 0 ? "below" : "above") + " (" + speeds[level - 1] + ")"
                             : juce::String ("No slide in");
        }
        commit();
        statusLabel.setText (what + ". Press again = slower; after the slowest it is removed.", juce::dontSendNotification);
    }

    std::optional<NoteEvent> PhrasePanel::applyArmedBend (NoteEvent& n)
    {
        // The note before (same string, ends at the cursor) bends up to n's pitch (Bend up), or comes back down to it
        // (Bend down): it rings one Step longer and n is not written. When the note before cannot (none, or the pitch
        // is the wrong way), n bends on its own: up = fretted a whole step lower and bent up into it; down = starts
        // bent a whole step and comes down to it.
        const bool up = bendArmed > 0;
        const int level = std::abs (bendArmed);
        bendArmed = 0;
        updateArmedButtons();
        auto* before = noteEndingAt (n.string, n.start);
        const double now = before == nullptr || before->bend.empty() ? 0.0 : before->bend.back().semitones;
        const double target = before == nullptr ? 0.0 : n.fret - before->fret;
        if (before == nullptr || ! (up ? target > now + 0.25 && target <= 4.0 : target < now - 0.25 && target >= 0.0))
        {
            if (up && n.fret < 2)
            {
                statusLabel.setText ("No bend: on its own, Bend up plays the note 2 frets lower and bends it up, so it needs "
                                     "fret 2 or higher. The note was written as it is.", juce::dontSendNotification);
                return std::nullopt;
            }
            if (up) n.fret -= 2;
            n.bend = up ? std::vector<BendPoint> { { 0.0, 0.0 }, { 0.2 * level, 2.0 }, { 1.0, 2.0 } }
                        : std::vector<BendPoint> { { 0.0, 2.0 }, { 0.2 * level, 0.0 }, { 1.0, 0.0 } };
            return std::nullopt;
        }

        // Re-pick: the string is picked again while bent (a new note on the same fret, starting at the bent pitch).
        // Up: the note before bends up by its end, the new note is held there. Down: the new note comes back down.
        if (slidePickToggle.getToggleState())
        {
            if (up)
            {
                const double len = before->length;
                std::vector<BendPoint> beats;
                if (before->bend.empty()) beats.push_back ({ 0.0, 0.0 });
                for (const auto& b : before->bend) beats.push_back ({ b.position * len, b.semitones });
                if (beats.size() >= 2 && std::abs (beats.back().semitones - beats[beats.size() - 2].semitones) < 1.0e-6)
                    beats.pop_back();
                const double last = beats.back().position;
                const double moveStart = last + (len - last) * (1.0 - 0.25 * level);
                if (moveStart > last + 1.0e-6) beats.push_back ({ moveStart, now });
                beats.push_back ({ len, target });
                before->bend.clear();
                for (const auto& b : beats) before->bend.push_back ({ b.position / len, b.semitones });
                n.bend = { { 0.0, target }, { 1.0, target } };
            }
            else
                n.bend = { { 0.0, now }, { 0.2 * level, target }, { 1.0, target } };
            n.fret = before->fret;
            if (std::all_of (n.bend.begin(), n.bend.end(), [] (const BendPoint& b) { return std::abs (b.semitones) < 1.0e-6; }))
                n.bend.clear();   // released all the way: a plain note
            return std::nullopt;
        }

        addBendMove (*before, target, n.length, level);
        return *before;
    }

    void PhrasePanel::addBendMove (NoteEvent& note, double target, double extra, int level)
    {
        // In beats: the bend so far (without its hold at the end), then a hold, then the move to "target", arriving
        // where the note ended; then the new pitch rings "extra" beats more. Slower (level 1..4) = the move starts earlier.
        const double now = note.bend.empty() ? 0.0 : note.bend.back().semitones;
        const double oldLength = note.length, total = oldLength + extra;
        std::vector<BendPoint> beats;
        if (note.bend.empty()) beats.push_back ({ 0.0, 0.0 });
        for (const auto& b : note.bend) beats.push_back ({ b.position * oldLength, b.semitones });
        if (beats.size() >= 2 && std::abs (beats.back().semitones - beats[beats.size() - 2].semitones) < 1.0e-6)
            beats.pop_back();
        const double last = beats.back().position;
        const double moveStart = last + (oldLength - last) * (1.0 - 0.25 * level);
        if (moveStart > last + 1.0e-6) beats.push_back ({ moveStart, now });
        beats.push_back ({ oldLength, target });
        if (extra > 1.0e-9) beats.push_back ({ total, target });

        note.bend.clear();
        for (const auto& b : beats) note.bend.push_back ({ b.position / total, b.semitones });
        note.length = total;
    }

    void PhrasePanel::quarterBend (int direction)
    {
        // The note just written (or selected) bends a quarter step further up / down from where its bend is now, picked
        // once; in Write mode it rings one Step longer and the cursor moves on, like the Bend buttons.
        auto& notes = proc.phrase.notes;
        if (tab.selected < 0 || tab.selected >= (int) notes.size())
        {
            statusLabel.setText ("Write or select a note first: Bend 1/4 bends it a quarter step further.", juce::dontSendNotification);
            return;
        }
        auto& note = notes[(size_t) tab.selected];
        const double now = note.bend.empty() ? 0.0 : note.bend.back().semitones;
        const double target = now + 0.5 * direction;
        if (target < -1.0e-9 || target > 4.0 + 1.0e-9)
        {
            statusLabel.setText (target < 0.0 ? "It is not bent up: a string can only be pushed higher (write it lower and bend it)."
                                              : "No more: bends go up to 2 whole steps.", juce::dontSendNotification);
            return;
        }
        pushUndo();
        const bool write = writeToggle.getToggleState() && std::abs (note.start + note.length - tab.cursor) < 1.0e-6;
        addBendMove (note, target, write ? stepBeats() : 0.0, 1);
        if (write)
        {
            tab.cursor = note.start + note.length;
            if (tab.cursor >= proc.phrase.lengthBeats - 1e-9)
                addBar (proc.phrase);
        }
        const auto changed = note;
        commit();
        selectMatching ({ changed });
        statusLabel.setText ("Bent to " + bendAmountText (target) + " (" + juce::String (target, 1) + " half steps). Shift + click "
                             "= a quarter step back down.", juce::dontSendNotification);
    }

    FretPos PhrasePanel::freeSpot (FretPos pos, double beat) const
    {
        // A string that already has a note on this beat: the same pitch on another free string (the nearest fret).
        // The tracker only guesses the string, and the same note can be played on several strings.
        auto used = [&] (int string)
        {
            return std::any_of (proc.phrase.notes.begin(), proc.phrase.notes.end(), [&] (const NoteEvent& m)
                                { return m.string == string && std::abs (m.start - beat) < 1e-9; });
        };
        if (! used (pos.string)) return pos;
        FretPos best = pos;
        int bestDistance = 1000;
        for (auto spot : proc.instrument.positionsOf (proc.instrument.tuning()[(size_t) pos.string] + pos.fret))
            if (! used (spot.string) && std::abs (spot.fret - pos.fret) < bestDistance)
            {
                best = spot;
                bestDistance = std::abs (spot.fret - pos.fret);
            }
        return best; // no free string: it stays on its own string (never replaces a note)
    }

    void PhrasePanel::guitarNote (int string, int fret, double seconds, int movedFrom)
    {
        if (! writeToggle.getToggleState() || proc.recordingGuitar.load() || string < 0 || string >= proc.instrument.numStrings()
            || fret < 0 || fret > kNumFrets)
            return;
        const int pitch = proc.instrument.tuning()[(size_t) string] + fret;

        // Poly moved a note to another string (it ended the old one at the same moment): move the written note too.
        // A real unison on two strings keeps both notes ringing, so it never comes here.
        if (movedFrom >= 0)
            for (auto it = recentGuitar.rbegin(); it != recentGuitar.rend(); ++it)
                if (it->pitch == pitch && it->trackerString == movedFrom && seconds - it->seconds < 0.3)
                {
                    auto& notes = proc.phrase.notes;
                    const auto old = it->spot;
                    const double start = it->start;
                    notes.erase (std::remove_if (notes.begin(), notes.end(), [&] (const NoteEvent& m)
                                 { return m.string == old.string && m.fret == old.fret && std::abs (m.start - start) < 1e-9; }),
                                 notes.end());
                    const auto spot = stacking() ? freeSpot ({ string, fret }, start) : FretPos { string, fret };
                    *it = { pitch, string, spot, start, seconds };
                    writeNote (spot, start);
                    return;
                }

        const auto spot = stacking() ? freeSpot ({ string, fret }, tab.cursor) : FretPos { string, fret };
        recentGuitar.push_back ({ pitch, string, spot, tab.cursor, seconds });
        if (recentGuitar.size() > 16) recentGuitar.erase (recentGuitar.begin());
        writeNote (spot, -1.0, stacking());
    }

    void PhrasePanel::addChordFromBuilder (bool oneStep)
    {
        if (chordBuilder.empty())
        {
            statusLabel.setText ("Shift + click notes on the fretboard first.", juce::dontSendNotification);
            return;
        }

        pushUndo();
        Voicing v { std::vector<int> ((size_t) proc.instrument.numStrings(), kMuted) };
        for (auto p : chordBuilder)
            if (p.string < proc.instrument.numStrings())
                v.frets[(size_t) p.string] = p.fret;

        // The chord rings to the next half bar / the end of its bar (by its time signature), plus 1 or 3 bars for 2 / 4
        // bars; the cursor goes there.
        const int choice = chordStepBox.getSelectedId();
        const int barIndex = proc.phrase.barAt (tab.cursor);
        const double barFrom = proc.phrase.barStart (barIndex), half = proc.phrase.barBeats (barIndex) / 2;
        const int extraBars = choice == 3 ? 1 : choice == 4 ? 3 : 0;
        const double ringTo = choice == 5 ? barFrom + (std::floor ((tab.cursor - barFrom) / half + 1.0e-9) + 1.0) * half
                                          : proc.phrase.barStart (barIndex + 1 + extraBars);
        const double length = oneStep || choice == 2 ? stepBeats() : ringTo - tab.cursor;
        if (insertMode && std::abs (tab.cursor - roomMadeAt) > 1.0e-9)   // Insert: the chord pushes the rest to the right
        {
            makeRoom (tab.cursor, length);
            roomMadeAt = tab.cursor;
        }
        const double bpm = tempoAtCursor();
        // The Pick box: Up strums from the high string, None and Down from the low one.
        const int pick = juce::jlimit (0, 2, pickBox.getSelectedId() - 1);
        const double chordAt = tab.cursor;
        proc.phrase.addChord (v, tab.cursor, length, (int) velocity.getValue(), pick != 2,
                              strumMs.getValue(), bpm, boxTechnique());
        for (auto& m : proc.phrase.notes)
            if (m.group == proc.phrase.nextGroup - 1)
            {
                m.palmMute = palmMuteToggle.getToggleState();
                m.accent = accentToggle.getToggleState();
                m.pick = pick;
                if (oneStep)   // Add chord in a rhythm to write into: the chord is one block
                    if (const auto* slot = slotAt (tab.cursor)) setTupletChain (m, slot->chain);
            }

        const double next = oneStep ? slotAfter (tab.cursor) : -1.0;
        tab.cursor = next >= 0.0 ? next : tab.cursor + length;
        if (tab.cursor >= proc.phrase.lengthBeats - 1e-9)
        {
            if (proc.phrase.barCount() < kMaxBars)   // past the end: the phrase grows to hold the chord and one more bar
                proc.phrase.lengthBeats = std::min (proc.phrase.barStart (kMaxBars), proc.phrase.barStart (proc.phrase.barAt (tab.cursor) + 1));
            else tab.cursor = 0.0;
        }

        // Shift + drag on a collected note: that string bends or slides while the others ring on (an oblique bend).
        // Each move takes one Step, as on a single note; the rest of the chord rings until the last move is done.
        const int group = proc.phrase.nextGroup - 1;
        const double after = tab.cursor;
        double chordEnd = chordAt + length;
        std::vector<int> moved;
        selectionByHand = false;   // the moves write after the chord, they replace nothing
        for (const auto& [pos, moves] : chordMoves)
            if (std::find (chordBuilder.begin(), chordBuilder.end(), pos) != chordBuilder.end())
            {
                writeMoves (pos.string, pos.fret, chordAt, moves, true);
                chordEnd = std::max (chordEnd, tab.cursor);
                moved.push_back (pos.string);
            }
        if (! moved.empty())
        {
            for (auto& m : proc.phrase.notes)
                if (m.group == group && std::find (moved.begin(), moved.end(), m.string) == moved.end())
                    m.length = std::max (m.length, chordEnd - chordAt);
            tab.cursor = std::max (after, chordEnd);
            growToHold (proc.phrase, tab.cursor + stepBeats());
        }
        else
            tab.cursor = after;

        chordBuilder.clear();
        chordMoves.clear();
        shapes.clear();
        prevShapeButton.setEnabled (false);
        nextShapeButton.setEnabled (false);
        commit();
    }

    // -----------------------------------------------------------------------
    void PhrasePanel::recommend()
    {
        // The chords before the cursor (all of them when the cursor is at the start).
        std::vector<ChordSpan> before;
        for (const auto& s : tab.chords)
            if (s.start < tab.cursor - 1.0e-9 || tab.cursor <= 1.0e-9)
                before.push_back (s);
        std::vector<Chord> chords;
        for (const auto& tc : parseTimedProgression (chordsForReharm (before), Key {}))
            chords.push_back (tc.chord);

        ideas.clear();
        if (chords.empty())
        {
            ideaStrip.chords.clear();
            ideaStrip.title = "Next chord ideas: press Recommend";
            ideaStrip.repaint();
            statusLabel.setText ("Write a chord or two first (Shift + click and Add chord, or the guitar in Write mode with 'Guitar: chord'), "
                                 "then press Recommend.", juce::dontSendNotification);
            return;
        }

        const auto keys = guessKeys (chords);
        ideaKey = keys.front().key;
        for (auto& idea : pickIdeas (nextChordIdeas (chords, ideaKey), 4, ideaRound, spice.getValue() / 100.0))
            ideas.push_back ({ idea.chord, 4.0, true, idea.reason, {} });

        ideaStrip.chords = ideas;
        ideaStrip.key = ideaKey;
        ideaStrip.selected = -1;
        ideaKeyText = "key " + juce::String (ideaKey.name())
                    + (keys[1].score >= keys[0].score - 1.0 ? " (or " + juce::String (keys[1].key.name()) + ")" : juce::String())
                    + ", solo with " + scaleText (scalesForKey (ideaKey).back());
        ideaStrip.title = "After " + juce::String (chordNameInKey (chords.back(), ideaKey)) + ":  " + ideaKeyText
                        + "  -  click to hear (again = other shape), double-click to write it at the cursor";
        ideaStrip.repaint();
        updateTonnetz();
    }

    void PhrasePanel::selectIdea (int index)
    {
        if (index < 0 || index >= (int) ideas.size())
            return;
        ideaStrip.selected = index;
        ideaStrip.repaint();
        chooseChord (ideas[(size_t) index].chord);
    }

    Voicing PhrasePanel::chordBefore() const
    {
        // The last note before the cursor, and the notes of its chord (same group, or the same start).
        Voicing v { std::vector<int> ((size_t) proc.instrument.numStrings(), kMuted) };
        const NoteEvent* last = nullptr;
        for (const auto& n : proc.phrase.notes)
            if (n.start < tab.cursor - 1.0e-9)
                last = &n;   // notes are sorted by start: this ends with the last one before the cursor
        if (last == nullptr)
            return v;
        for (const auto& n : proc.phrase.notes)
            if (n.string >= 0 && n.string < (int) v.frets.size()
                && (last->group >= 0 ? n.group == last->group : std::abs (n.start - last->start) < 1.0e-6))
                v.frets[(size_t) n.string] = n.fret;
        return v;
    }

    void PhrasePanel::chooseChord (const Chord& chord)
    {
        // Every shape, the one the hand reaches most easily from the chord before the cursor first.
        shapes = voicingsFrom (chord, chordBefore(), proc.instrument, VoicingOptions {});
        const Key key = ideas.empty() ? Key {} : ideaKey;
        shapeTitle = juce::String (chordNameInKey (chord, key)) + ":  ";
        if (const auto scales = scalesForChord (chord, key); ! scales.empty())
            shapeTitle << "solo over it with " << scaleText (scales.front()) << "  -  ";
        if (! ideas.empty()) shapeTitle << ideaKeyText << "  -  ";
        showShape (0);
    }

    void PhrasePanel::showShape (int which)
    {
        prevShapeButton.setEnabled (shapes.size() > 1);
        nextShapeButton.setEnabled (shapes.size() > 1);
        if (shapes.empty())
        {
            chordBuilder.clear();   // no shape for this chord: the one before must not stay on the neck
            chordMoves.clear();
            board.setMarks (marks());
            return;
        }
        shapeIndex =(which % (int) shapes.size() + (int) shapes.size()) % (int) shapes.size();
        chordBuilder = shapes[(size_t) shapeIndex].positions();
        chordMoves.clear();
        board.setMarks (marks());
        ideaStrip.title = shapeTitle + "shape " + juce::String (shapeIndex + 1) + " of " + juce::String ((int) shapes.size())
                        + (shapeIndex == 0 ? " (the smoothest move)" : "") + "  -  double-click to write it";
        ideaStrip.repaint();

        // Hear it.
        proc.allLiveNotesOff();
        for (auto p : chordBuilder)
            proc.liveNoteOn (p.string, p.fret);
        const int token = ++ideaToken;
        juce::Component::SafePointer<PhrasePanel> safe (this);
        const int strings = proc.instrument.numStrings();
        juce::Timer::callAfterDelay (1400, [safe, token, strings]
        {
            if (safe == nullptr || safe->ideaToken != token) return;
            for (int s = 0; s < strings; ++s)
                safe->proc.liveNoteOff (s);
        });
    }

    void PhrasePanel::writeIdea (int index)
    {
        // The shape shown stays (the player may have picked another one); a new idea starts with the smoothest.
        if (index != ideaStrip.selected || shapes.empty())
            selectIdea (index);
        writeChosen();
    }

    void PhrasePanel::writeChosen()
    {
        if (chordBuilder.empty())
            return;
        addChordFromBuilder();
        ideaRound = 0;
        recommend();   // ideas for the chord after it
    }

    void PhrasePanel::updateTonnetz()
    {
        // The same chords Recommend looks at: the ones before the cursor (all of them when it is at the start).
        std::vector<ChordSpan> before;
        for (const auto& s : tab.chords)
            if (s.start < tab.cursor - 1.0e-9 || tab.cursor <= 1.0e-9)
                before.push_back (s);
        tonnetz.path.clear();
        for (const auto& tc : parseTimedProgression (chordsForReharm (before), Key {}))
            tonnetz.path.push_back (tc.chord);
        tonnetz.ideas.clear();
        for (const auto& tc : ideas) tonnetz.ideas.push_back (tc.chord);
        tonnetz.key = ! ideas.empty() ? ideaKey : tonnetz.path.empty() ? Key {} : guessKeys (tonnetz.path).front().key;
        tonnetz.spice = spice.getValue() / 100.0;
        tonnetz.repaint();
    }

    void PhrasePanel::writeChords (const std::vector<std::pair<Voicing, double>>& chords, bool replace)
    {
        if (chords.empty())
            return;
        pushUndo();
        if (replace)
        {
            proc.phrase.clear();
            tab.cursor = 0.0;
        }
        const double bpm = tempoNow();
        double beat = tab.cursor;
        for (const auto& [v, beats] : chords)
        {
            proc.phrase.addChord (v, beat, beats, 96, true, 20.0, bpm);
            beat += beats;
        }
        if (replace)
            proc.phrase.lengthBeats = proc.phrase.barStart (std::max (1, proc.phrase.barAt (beat - 1.0e-6) + 1));
        else
        {
            // The cursor goes after the chords; the phrase grows so the cursor stays inside it (up to kMaxBars).
            tab.cursor = beat;
            proc.phrase.lengthBeats = std::min (proc.phrase.barStart (kMaxBars), std::max (proc.phrase.lengthBeats, proc.phrase.barStart (proc.phrase.barAt (beat) + 1)));
            tab.cursor = std::min (tab.cursor, proc.phrase.lengthBeats - stepBeats());
        }
        commit();
        statusLabel.setText (juce::String ((int) chords.size()) + (replace ? " chords written (the phrase was replaced; Undo brings it back)"
                                                                            : " chords added at the cursor"), juce::dontSendNotification);
    }

    void PhrasePanel::writeSong (const SongPhrase& song, const juce::String& name)
    {
        pushUndo();
        if (auto* p = proc.params.getParameter (ParamIDs::internalBpm))
            p->setValueNotifyingHost (p->convertTo0to1 ((float) song.firstBpm));
        proc.loopStart = 0.0;
        proc.loopEnd = 0.0;
        tab.cursor = 0.0;
        restorePhrase (phraseToText (song.phrase));
        updateLoopButton();
        juce::String status (juce::String (song.written) + " chords of \"" + name + "\" written at their real times (the phrase was replaced; Undo brings it back)");
        if (! song.phrase.tempos.empty()) status << ". The tempo follows the recording";
        if (song.leftOut > 0) status << ". Left out: " << song.leftOut << " (no shape on this tuning, or past bar " << kMaxBars << ")";
        statusLabel.setText (status + ".", juce::dontSendNotification);
    }

    void PhrasePanel::writePolyrhythm (const Polyrhythm& poly, int cycles, bool asHeard, bool accents)
    {
        // From the cursor's bar line: each cycle becomes a bar (its time signature), the rhythm's tempo the phrase's.
        pushUndo();
        const double firstBpm = proc.params.getRawParameterValue (ParamIDs::internalBpm)->load();
        const auto r = writePolyrhythmAt (proc.phrase, proc.instrument, poly, tab.cursor, cycles, firstBpm, asHeard, accents);
        if (r.firstBpm > 0.0)   // written from bar 1: its tempo is the Tempo setting
            if (auto* p = proc.params.getParameter (ParamIDs::internalBpm))
                p->setValueNotifyingHost (p->convertTo0to1 ((float) juce::jlimit (1.0, 300.0, r.firstBpm)));
        // The cursor goes after it; the phrase grows so the cursor stays inside it (up to kMaxBars).
        growToHold (proc.phrase, r.end);
        tab.cursor = std::min (r.end, proc.phrase.lengthBeats - stepBeats());
        commit();
        juce::String status (juce::String (r.added) + " notes written (" + juce::String (polyName (poly)) + ", "
                             + juce::String (cycles) + (cycles == 1 ? " cycle" : " cycles")
                             + (asHeard ? ", as heard" : ", every hit") + (accents && polyHasAccents (poly) ? ", with accents" : ", no accents") + ", from bar " + juce::String (proc.phrase.barNumber (proc.phrase.barAt (r.start))) + ")");
        if (r.meters) status << ". The bars got the rhythm's time signatures";
        if (r.metersImpossible) status << ". A cycle is no time signature, so the bars stayed as they were";
        if (r.tempos) status << ". The rhythm's tempo was written as tempo changes";
        if (proc.isRhythmLinked()) status << ". The Rhythm switch is still on: turn it off, or you hear the rhythm twice";
        if (! r.skipped.empty())
        {
            status << ". Left out (no free string, and every string has a hit at the same moment): layer";
            status << (r.skipped.size() == 1 ? " " : "s ");
            for (size_t k = 0; k < r.skipped.size(); ++k)
                status << (k > 0 ? ", " : "") << (r.skipped[k] + 1);
        }
        statusLabel.setText (status + ".", juce::dontSendNotification);
    }

    void PhrasePanel::retimeSelection (const Polyrhythm& poly, int cycles, bool accents)
    {
        const auto selection = selectedIndices();
        if (selection.empty())
        {
            statusLabel.setText ("Re-time selection: select the notes first (click, Ctrl + click or drag a box), then press it "
                                 "again in the Polyrhythm tab.", juce::dontSendNotification);
            return;
        }
        Phrase changed = proc.phrase;
        std::vector<NoteEvent> written;
        const int count = polyRetimeNotes (changed, selection, poly, cycles, &written, accents);
        if (count == 0)
        {
            statusLabel.setText ("Re-time selection: no layer is aimed at these notes (see 'To tab' in the Polyrhythm tab), "
                                 "or the layers have no hits.", juce::dontSendNotification);
            return;
        }
        pushUndo();
        proc.phrase = changed;
        double end = 0.0;
        for (const auto& n : written) end = std::max (end, n.start + n.length);
        growToHold (proc.phrase, end);
        commit();
        selectMatching (written);
        statusLabel.setText (juce::String (count) + " notes re-timed to " + juce::String (polyName (poly)) + " ("
                             + juce::String (cycles) + (cycles == 1 ? " cycle" : " cycles") + "). Undo takes it back.",
                             juce::dontSendNotification);
    }

    // -----------------------------------------------------------------------
    void PhrasePanel::fretPressed (FretPos pos, const juce::ModifierKeys& mods)
    {
        dragWrite = {};
        if (mods.isShiftDown())
        {
            // Into the chord builder (one note per string). A press on a note already in it takes it out on release,
            // unless the press drags: then the drag is that note's bend or slide (written with the chord).
            shiftPressWasIn = std::find (chordBuilder.begin(), chordBuilder.end(), pos) != chordBuilder.end();
            if (! shiftPressWasIn)
            {
                chordBuilder.erase (std::remove_if (chordBuilder.begin(), chordBuilder.end(),
                                                    [&] (FretPos p) { return p.string == pos.string; }), chordBuilder.end());
                chordMoves.erase (std::remove_if (chordMoves.begin(), chordMoves.end(),
                                                  [&] (const auto& c) { return c.first.string == pos.string; }), chordMoves.end());
                chordBuilder.push_back (pos);
            }
            dragWrite.string = pos.string;
            dragWrite.fret = pos.fret;
            dragWrite.forChord = true;
            shiftChord = true;
            board.setMarks (marks());
        }
        if (! mods.isShiftDown() && writeToggle.getToggleState())
        {
            const size_t before = proc.phrase.notes.size();
            writeNote (pos);
            // A drag from here bends it or slides it to another fret (on release). Not when a Bend button changed it.
            if (tab.selected >= 0 && tab.selected < (int) proc.phrase.notes.size())
                if (const auto& n = proc.phrase.notes[(size_t) tab.selected];
                    n.string == pos.string && n.fret == pos.fret && n.bend.empty() && proc.phrase.notes.size() >= before)
                {
                    dragWrite.string = pos.string;
                    dragWrite.fret = pos.fret;
                    dragWrite.start = n.start;
                }
        }

        proc.liveNoteOn (pos.string, pos.fret);
        liveString = pos.string;
        tab.grabKeyboardFocus();   // Backspace, Enter, / and \ keep working after a click on the neck
    }

    namespace
    {
        // A bend in tab words, to the nearest quarter step: "1/4", "1/2", "full", "1 1/2", "2".
        juce::String bendAmountText (double semitones)
        {
            const int quarters = (int) std::lround (semitones * 2.0);   // quarter steps (a half step = 2)
            const int whole = quarters / 4, rest = quarters % 4;
            if (rest == 0) return whole == 1 ? juce::String ("full") : juce::String (whole);
            const char* parts[] = { "", "1/4", "1/2", "3/4" };
            return (whole > 0 ? juce::String (whole) + " " : juce::String()) + parts[rest];
        }
    }

    std::vector<int> PhrasePanel::Turns::path() const
    {
        // A move starts half a step / fret away from the press; it turns when the drag comes back by 0.6.
        std::vector<double> points;
        double extreme = 0.0;
        int dir = 0;
        for (double v : samples)
        {
            if (dir == 0) { if (std::abs (v) >= 0.5) { dir = v > 0.0 ? 1 : -1; extreme = v; } }
            else if ((v - extreme) * dir > 0.0) extreme = v;
            else if ((extreme - v) * dir > 0.6) { points.push_back (extreme); dir = -dir; extreme = v; }
        }
        if (dir != 0) points.push_back (extreme);

        std::vector<int> out { 0 };
        for (double v : points)
            if (const int r = (int) std::lround (v); r != out.back()) out.push_back (r);
        return out;
    }

    void PhrasePanel::DragWrite::add (double bend, double slide)
    {
        if (runs.empty())
        {
            if (std::abs (slide) < 0.5 && std::abs (bend) < 0.5) return;   // not moved yet
            runs.push_back ({ std::abs (slide) >= 0.5 && std::abs (slide) >= std::abs (bend), 0, 0.0, {} });
        }
        else if (const auto& r = runs.back(); std::abs ((r.slide ? bend : slide) - r.otherRest) >= (r.slide ? 0.7 : 0.5))
        {
            // The other kind of move began: a new run from where that one rested, this one rests where it is now.
            runs.push_back ({ ! r.slide, (int) std::lround (r.otherRest), r.slide ? slide : bend, {} });
        }
        auto& r = runs.back();
        r.turns.add ((r.slide ? slide : bend) - r.base);
    }

    std::vector<PhrasePanel::NeckMove> PhrasePanel::DragWrite::moves() const
    {
        std::vector<NeckMove> out;
        for (const auto& r : runs)
        {
            const auto path = r.turns.path();
            for (size_t k = 1; k < path.size(); ++k) out.push_back ({ r.slide, r.base + path[k], r.base + path[k - 1] });
        }
        return out;
    }

    juce::String PhrasePanel::movesText (const std::vector<NeckMove>& moves, int fret) const
    {
        auto name = [] (int v) { return v == 0 ? juce::String ("the note") : v > 0 ? bendAmountText (v) : bendAmountText (-v) + " below"; };
        juce::String text;
        for (const auto& m : moves)
        {
            juce::String move;
            if (m.slide) move = "slide to " + juce::String (juce::jlimit (0, kNumFrets, fret + m.to));
            else
            {
                const int v = juce::jlimit (-4, 4, m.to);
                move = m.from == 0 ? (v > 0 ? "bend " + name (v) : "down to " + name (v))
                                   : v > m.from ? "up to " + name (v) : v == 0 ? juce::String ("release") : "back to " + name (v);
            }
            text << (text.isEmpty() ? "" : ", ") << move;
        }
        return text;
    }

    void PhrasePanel::fretDragged (FretPos start, double bend, double slide)
    {
        dragWrite.add (bend, slide);
        // While a slide runs, the bend stays where it rested (a hand drifting up or down does not bend the sound),
        // and while a bend runs, the fret stays where the slide stopped.
        if (! dragWrite.runs.empty())
        {
            const auto& r = dragWrite.runs.back();
            (r.slide ? bend : slide) = (double) std::lround (r.otherRest);
        }
        proc.liveBend (start.string, bend + slide);

        // Show what a release would write: every move of the drag, in order (up and down = a bend in half steps, picked
        // once; along the string = slides from fret to fret; one drag may chain them).
        FretboardComponent::DragHint hint { start.string, start.fret + slide, (float) bend, {} };
        const auto moves = dragWrite.moves();
        hint.label = movesText (moves, start.fret);
        if (! moves.empty() && dragWrite.forChord) hint.label = "in the chord: " + hint.label;
        if (start.fret == 0 && ! moves.empty() && ! moves.front().slide && moves.front().to < 0)
            hint.label = "an open string cannot bend down";
        board.setDragHint (hint);
    }

    void PhrasePanel::fretReleased (FretPos)
    {
        proc.liveNoteOff (liveString);
        liveString = -1;
        board.setDragHint ({});

        const auto d = dragWrite;
        dragWrite = {};
        const auto moves = d.moves();
        if (d.forChord)
        {
            // A collected chord note: its moves are kept for it (written with the chord); a plain click on a note
            // already collected takes it out.
            const FretPos pos { d.string, d.fret };
            chordMoves.erase (std::remove_if (chordMoves.begin(), chordMoves.end(),
                                              [&] (const auto& c) { return c.first.string == pos.string; }), chordMoves.end());
            if (! moves.empty())
            {
                chordMoves.push_back ({ pos, moves });
                statusLabel.setText ("String " + juce::String (pos.string + 1) + " in the chord: " + movesText (moves, pos.fret)
                                     + ". The other notes ring while it moves.", juce::dontSendNotification);
            }
            else if (shiftPressWasIn)
                chordBuilder.erase (std::remove (chordBuilder.begin(), chordBuilder.end(), pos), chordBuilder.end());
            board.setMarks (marks());
            return;
        }
        // Write mode: the drag becomes the written note's bend moves and slides from fret to fret (one Step each).
        if (d.string < 0 || ! writeToggle.getToggleState() || moves.empty())
            return;
        writeMoves (d.string, d.fret, d.start, moves, true);
        commit();
    }

    void PhrasePanel::writeMoves (int string, int fret, double start, const std::vector<NeckMove>& moves, bool pressed)
    {
        const double step = stepBeats();
        int curFret = fret;
        double curStart = start;
        auto current = [&]() -> NoteEvent*
        {
            for (auto& n : proc.phrase.notes)
                if (n.string == string && n.fret == curFret && std::abs (n.start - curStart) < 1e-9) return &n;
            return nullptr;
        };
        for (size_t i = 0; i < moves.size();)
        {
            if (moves[i].slide)
            {
                // 10 -> 12 -> 10: the note slides to 12 and back, picked once (unless Re-pick is on); from the end of
                // the note it is on.
                const int to = juce::jlimit (0, kNumFrets, fret + moves[i].to);
                ++i;
                if (to == curFret) continue;
                if (const auto* n = current()) tab.cursor = n->start + n->length;
                slideArmed = to > curFret ? 2 : -2;   // medium speed
                bendArmed = 0;
                const double at = tab.cursor;
                writeNote ({ string, to });
                curFret = to;
                curStart = at;
                pressed = false;
                continue;
            }

            // A run of bends on the note it is on.
            std::vector<int> path { moves[i].from };
            while (i < moves.size() && ! moves[i].slide) path.push_back (moves[i++].to);
            auto* n = current();
            if (n == nullptr) return;
            // Below the pressed pitch (only right at the press): the note is fretted that much lower and starts bent up
            // to it (a pre-bend). A note reached by a slide cannot bend below itself.
            for (auto& v : path) v = juce::jlimit (pressed ? -std::min (4, curFret) : 0, 4, v);
            path.erase (std::unique (path.begin(), path.end()), path.end());
            if (path.size() < 2) continue;
            const int low = -*std::min_element (path.begin(), path.end());
            for (auto& v : path) v += low;
            const int count = (int) path.size() - 1;
            // Moves k .. k + c - 1 as a bend curve: each takes the start of its Step, then the pitch holds.
            auto curve = [&] (int from, int c)
            {
                std::vector<BendPoint> beats { { 0.0, (double) path[(size_t) from] } };
                for (int k = 0; k < c; ++k)
                {
                    if (k > 0) beats.push_back ({ k * step, (double) path[(size_t) (from + k)] });
                    beats.push_back ({ (k + 0.35) * step, (double) path[(size_t) (from + k + 1)] });
                }
                beats.push_back ({ c * step, (double) path[(size_t) (from + c)] });
                std::vector<BendPoint> out;
                for (const auto& b : beats) out.push_back ({ b.position / (c * step), b.semitones });
                if (std::all_of (out.begin(), out.end(), [] (const BendPoint& b) { return b.semitones == 0.0; })) out.clear();
                return out;
            };
            // Part of the note's own undo step (written on press). Re-pick: each move after the first is picked again.
            n->fret -= low;
            curFret = n->fret;
            const bool repick = slidePickToggle.getToggleState();
            n->length = (repick ? 1 : count) * step;
            n->bend = curve (0, repick ? 1 : count);
            std::vector<NoteEvent> extra;
            for (int k = 1; repick && k < count; ++k)
            {
                NoteEvent again = *n;
                again.start = n->start + k * step;
                again.technique = Technique::Normal;
                again.bend = curve (k, 1);
                extra.push_back (again);
            }
            tab.cursor = curStart + count * step;
            if (! extra.empty())
            {
                curStart = extra.back().start;   // later moves go on from the last picked one
                proc.phrase.notes.insert (proc.phrase.notes.end(), extra.begin(), extra.end());
            }
            while (tab.cursor >= proc.phrase.lengthBeats - 1e-9 && proc.phrase.barCount() < kMaxBars)
                addBar (proc.phrase);
            pressed = false;
        }
    }

    std::vector<FretboardComponent::Mark> PhrasePanel::marks() const
    {
        std::vector<FretboardComponent::Mark> m;
        for (auto p : chordBuilder)
            m.push_back ({ p, theme::chordTone, {}, false });

        if (tab.selected >= 0 && tab.selected < (int) proc.phrase.notes.size())
        {
            // The selected note's dot, unless that spot is collected for a chord (its ring would be hidden under it).
            const auto& n = proc.phrase.notes[(size_t) tab.selected];
            const FretPos at { n.string, n.fret };
            if (std::find (chordBuilder.begin(), chordBuilder.end(), at) == chordBuilder.end())
                m.push_back ({ at, theme::accent, {}, true });
        }
        return m;
    }

    void PhrasePanel::refresh()
    {
        loadingControls = true;
        rhythmToggle.setToggleState (proc.isRhythmLinked(), juce::dontSendNotification);   // saved with the project
        rhythmVolume.setValue (proc.rhythmLevel.load() * 100.0, juce::dontSendNotification);
        shownBars = proc.barsVersion;
        tab.cursor = std::min (tab.cursor, std::max (0.0, proc.phrase.lengthBeats - 1.0 / 64.0));   // shorter: its own bars are back
        fillBarsFrom();
        const int barCount = juce::jlimit (1, kMaxBars, proc.phrase.barCount() - (proc.phrase.pickupBeats > 0.0 ? 1 : 0));
        barsBox.setSelectedId (barCount, juce::dontSendNotification);
        if (barsBox.getSelectedId() == 0) barsBox.setText (juce::String (barCount) + " bars", juce::dontSendNotification);   // not in the list
        const int cursorBar = proc.phrase.barAt (tab.cursor);
        const auto meter = proc.phrase.meterAt (cursorBar);   // the time signature at the cursor
        for (int i = 0; i < (int) timeChoices().size(); ++i)
            if (timeChoices()[(size_t) i].beats == meter.beatsPerBar && timeChoices()[(size_t) i].unit == meter.beatUnit)
                timeBox.setSelectedId (i + 1, juce::dontSendNotification);
        // Pickup: none, or whole steps of the first time signature (8ths in x/4 and x/2, its own unit in x/8 and x/16).
        {
            const auto first = proc.phrase.meterAt (0);
            pickupStep = first.beatUnit <= 4 ? 0.5 : 4.0 / first.beatUnit;
            const juce::String unitName = first.beatUnit == 16 ? "sixteenth" : "eighth";
            pickupBox.clear (juce::dontSendNotification);
            pickupBox.addItem ("No pickup", 1);
            for (int k = 1; k * pickupStep < first.barBeats() - 1.0e-9; ++k)
            {
                juce::String text;
                if (first.beatUnit <= 4 && k % 2 == 0) text = juce::String (k / 2) + (k == 2 ? " beat" : " beats");
                else text = juce::String (k) + " " + unitName + (k == 1 ? "" : "s");
                pickupBox.addItem ("Pickup: " + text, k + 1);
            }
            pickupBox.setSelectedId ((int) std::lround (proc.phrase.pickupBeats / pickupStep) + 1, juce::dontSendNotification);
        }
        // Groups: the usual one first, then every other way in twos and threes (for 5+ beats, or any x/8 and x/16).
        {
            groupChoices.clear();
            const auto usual = MeterChange { 0, meter.beatsPerBar, meter.beatUnit, {} }.beatGroups();
            const bool own = ! proc.phrase.rhythmBars.on();   // the rhythm's bars are only shown here
            if (own && (meter.beatUnit >= 8 || meter.beatsPerBar >= 5))
            {
                std::vector<int> now;
                std::vector<std::vector<int>> all;
                groupings (meter.beatsPerBar, now, all);
                for (const auto& g : all) if (g != usual) groupChoices.push_back (g);
            }
            groupsBox.clear (juce::dontSendNotification);
            const bool singles = std::all_of (usual.begin(), usual.end(), [] (int x) { return x == 1; });
            groupsBox.addItem (singles ? juce::String ("Usual") : "Usual (" + groupsText (usual) + ")", 1);
            for (size_t i = 0; i < groupChoices.size(); ++i) groupsBox.addItem (groupsText (groupChoices[i]), (int) i + 2);
            int id = 1;
            for (size_t i = 0; i < groupChoices.size(); ++i) if (groupChoices[i] == meter.groups) id = (int) i + 2;
            groupsBox.setSelectedId (id, juce::dontSendNotification);
            groupsBox.setEnabled (! groupChoices.empty());
            if (! own)
            {
                timeBox.setText (juce::String (meter.beatsPerBar) + "/" + juce::String (meter.beatUnit), juce::dontSendNotification);
                groupsBox.setText (meter.groups.empty() ? groupsBox.getItemText (0) : groupsText (meter.groups), juce::dontSendNotification);
            }
            timeBox.setEnabled (own);
            pickupBox.setEnabled (own);
        }
        keyBox.setSelectedId (keyChoiceId (proc.phrase.keyAt (cursorBar)), juce::dontSendNotification);
        loadingControls = false;

        stepIdBefore = stepBox.getSelectedId();
        vibRate.setEnabled (vibSyncBox.getSelectedId() <= 1);
        tab.chords = chordTimeline (proc.phrase, proc.instrument);
        updateTonnetz();
        // Zoom. "Auto" (the start): short phrases fill the width, long ones scroll.
        const float fit = (tabViewport.getWidth() - kTabLeft * 2) / (float) std::max (1.0, proc.phrase.lengthBeats);
        tab.pxPerBeat = autoFit ? std::max (kPxPerBeat, fit) : juce::jlimit (1.0f, 2100.0f, kPxPerBeat * zoom);   // up to ~130 px for a 64th
        tabContent.setSize ((int) (kTabLeft * 2 + proc.phrase.lengthBeats * tab.pxPerBeat), juce::jmax (60, tabViewport.getHeight() - 12));
        placeTab();

        statusLabel.setText (juce::String ((int) proc.phrase.notes.size()) + " notes   cursor: bar "
                             + (cursorBar == 0 && proc.phrase.pickupBeats > 0.0 ? juce::String ("pickup") : juce::String (proc.phrase.barNumber (cursorBar))) + ", beat " + juce::String (std::max (0.0, tab.cursor - proc.phrase.barStart (cursorBar)) + 1.0, 2),
                             juce::dontSendNotification);

        board.setMarks (marks());
    }

    void PhrasePanel::placeTab()
    {
        // The tab view covers just the visible part of the whole tab and draws from where the view starts.
        const int x = tabViewport.getViewPositionX();
        tab.setBounds (x, 0, std::max (1, tabViewport.getViewWidth()), tabContent.getHeight());
        tab.viewX = (float) x;
        tab.repaint();
        sections.repaint();
    }

    bool PhrasePanel::wantsOneAtATime() const
    {
        return isShowing() && writeToggle.getToggleState() && ! proc.recordingGuitar.load();
    }

    void PhrasePanel::timerTick()
    {
        if (curve.isVisible()) curve.update();
        // Shift let go after Shift + clicks: in Write mode the collected chord is written, like Add chord (not while the
        // mouse still holds a note on the neck: its drag is a bend or slide of the chord).
        if (shiftChord && liveString < 0 && ! juce::ModifierKeys::getCurrentModifiersRealtime().isShiftDown())
        {
            shiftChord = false;
            if (writeToggle.getToggleState() && ! chordBuilder.empty())
                addChordFromBuilder (true);
        }
        playButton.setButtonText (proc.isInternalPlaying() ? "Stop" : "Play");
        // The rhythm was changed (its own tab, the flag): its names in the box, and the bars.
        if (shownBars != proc.barsVersion) refresh();
        else if (shownRhythm != proc.rhythmVersion() && ! barsFromBox.isPopupActive()) fillBarsFrom();
        if (! tempoBox.isBeingEdited())
            tempoBox.setText (juce::String ((int) std::lround (tempoAtCursor())), juce::dontSendNotification);

        if (proc.isCountingIn())
        {
            juce::String counts;
            for (int i = 1; i <= proc.countInBeat.load(); ++i) counts << (i > 1 ? "  " : "") << i;
            statusLabel.setText ("Count-in:  " + counts + "  ...",
                                 juce::dontSendNotification);
        }
        else if (tapping.on)
        {
            // A Tap key let go: its next press is a tap again (auto-repeat while held is not).
            const auto keys = tapKeys();
            for (int i = 0; i < 2; ++i)
                if (tapping.held[(size_t) i] && (i >= keys.length() || ! juce::KeyPress::isKeyCurrentlyDown ((int) keys[i])))
                    tapping.held[(size_t) i] = false;
            // Play was stopped by hand (two ticks in a row: the count-in hands over to Play within one audio block)
            tapping.stoppedTicks = proc.isInternalPlaying() ? 0 : tapping.stoppedTicks + 1;
            if (tapping.stoppedTicks >= 2)
                endTapRhythm (false);
            else if (proc.isInternalPlaying())
            {
                if (tapping.next == 0)
                    statusLabel.setText ("Tap rhythm: tap " + keys.substring (0, 1) + (keys.length() > 1 ? " / " + keys.substring (1) : juce::String())
                                         + " (or click the tab) for each of the " + juce::String ((int) tapping.steps.size()) + " steps. Esc stops.",
                                         juce::dontSendNotification);
            }
        }
        else if (proc.recordingGuitar.load())
        {
            drainRecording();
            statusLabel.setText (recordStarted ? "Recording... " + juce::String (recorder.notesSoFar()) + " notes so far."
                                               : "Recording... waiting for your first note.", juce::dontSendNotification);
        }
        followPlay();
        if (proc.playheadBeat.load() >= 0)
            tab.repaint();
        const double at = proc.playheadBeat.load();   // the section you are in is brighter
        if (const int now = proc.phrase.sectionAt (at >= 0.0 ? at : tab.cursor); now != sectionShown)
        {
            sectionShown = now;
            sections.repaint();
        }
    }

    void PhrasePanel::followPlay()
    {
        const double beat = proc.playheadBeat.load();
        const int viewX = tabViewport.getViewPositionX(), w = tabViewport.getViewWidth();
        if (beat < 0.0) { followWaits = false; followedX = viewX; return; }
        const int x = (int) (kTabLeft + beat * tab.pxPerBeat);
        const bool inView = x >= viewX && x <= viewX + w;
        const bool scrolled = viewX != followedX;   // by hand, since the last tick
        if (inView) followWaits = false;
        else if (scrolled) followWaits = true;
        followedX = viewX;
        // Not under the mouse while it holds something.
        if (followWaits || w < 60 || juce::ModifierKeys::currentModifiers.isAnyMouseButtonDown()) return;
        // What plays (the loop section, or the whole phrase) ends inside the view: no page to turn.
        const double end = proc.loopEnd.load() > proc.loopStart.load() + 1.0e-6 && proc.isInternalPlaying() ? proc.loopEnd.load() : proc.phrase.lengthBeats;
        const bool more = kTabLeft + end * tab.pxPerBeat > (double) (viewX + w);
        if (! inView || (more && x > viewX + w * 9 / 10))
        {
            tabViewport.setViewPosition (std::max (0, x - w / 10), 0);
            followedX = tabViewport.getViewPositionX();
        }
    }

    void PhrasePanel::togglePlay()
    {
        if (playButton.onClick) playButton.onClick();
    }

    // -----------------------------------------------------------------------
    // The rhythm flags' menu
    // -----------------------------------------------------------------------
    void PhrasePanel::openRhythmFlag (int flag)
    {
        if (flag != proc.phrase.openRhythm)
        {
            pushUndo();
            proc.openRhythm (flag);
            if (onRhythmChanged) onRhythmChanged();
            refresh();
        }
        if (onEditRhythm) onEditRhythm();
    }

    void PhrasePanel::chooseRhythm (int flag, const std::string& name, const std::string& text)
    {
        pushUndo();
        proc.setRhythmOf (flag, name, text);
        if (onRhythmChanged) onRhythmChanged();
        refresh();
        statusLabel.setText ("Rhythm at bar " + juce::String (proc.phrase.barNumber (proc.phrase.barAt (proc.phrase.rhythms[(size_t) flag].at + 1.0e-6)))
                             + ": " + proc.rhythmFlagName (flag) + ".", juce::dontSendNotification);
    }

    void PhrasePanel::addRhythmFlag (const std::string& name, const std::string& text)
    {
        pushUndo();
        const int flag = proc.addRhythm (tab.playMark, name, text);
        if (flag < 0) { proc.dropLastStep(); return; }
        if (onRhythmChanged) onRhythmChanged();
        refresh();
        statusLabel.setText (proc.rhythmFlagName (flag) + " plays from bar " + juce::String (proc.phrase.barNumber (proc.phrase.barAt (tab.playMark + 1.0e-6)))
                             + " on. Click its flag to change it.", juce::dontSendNotification);
    }

    void PhrasePanel::removeRhythmFlag (int flag)
    {
        pushUndo();
        proc.removeRhythm (flag);
        if (onRhythmChanged) onRhythmChanged();
        refresh();
    }

    void PhrasePanel::showRhythmMenu (int flag, juce::Rectangle<int> area)
    {
        const auto& flags = proc.phrase.rhythms;
        if (flag < 0 || flag >= (int) flags.size()) return;
        const auto choices = rhythmChoices ? rhythmChoices() : std::vector<PolyrhythmPanel::RhythmChoice> {};
        constexpr int chooseId = 1000, addId = 5000;
        auto fill = [&choices] (juce::PopupMenu& m, int firstId)
        {
            bool own = false, builtIn = false;
            for (int i = 0; i < (int) choices.size(); ++i)
            {
                const auto& c = choices[(size_t) i];
                if (c.own && ! own)           { m.addSectionHeader ("My presets"); own = true; }
                if (! c.own && ! builtIn)     { m.addSectionHeader ("Rhythms"); builtIn = true; }
                m.addItem (firstId + i, c.name);
            }
        };
        juce::PopupMenu m, choose, add;
        fill (choose, chooseId);
        add.addItem (4, "The same as this one (a copy to change)");
        fill (add, addId);
        const int bar = proc.phrase.barNumber (proc.phrase.barAt (tab.playMark + 1.0e-6));
        const bool room = (int) flags.size() < kMaxRhythmFlags
                       && std::none_of (flags.begin(), flags.end(), [this] (const auto& f) { return std::abs (f.at - tab.playMark) < 1.0 / 16.0 - 1.0e-9; });
        m.addSectionHeader (proc.rhythmFlagName (flag));
        m.addItem (1, "Edit in the Polyrhythm tab");
        m.addSubMenu ("Choose another rhythm here", choose);
        m.addItem (2, "Rename...");
        m.addSeparator();
        if (room) m.addSubMenu ("Add a rhythm at bar " + juce::String (bar) + " (where you last clicked)", add);
        else      m.addItem (5, "To add a rhythm: click its place in the tab first, then a flag", false);
        m.addSeparator();
        m.addItem (3, flags.size() == 1 ? "Turn Rhythm off" : "Remove this rhythm");

        juce::Component::SafePointer<PhrasePanel> safe (this);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea (area), [safe, flag, choices] (int id)
        {
            if (safe == nullptr || id == 0 || flag >= (int) safe->proc.phrase.rhythms.size()) return;
            auto& p = safe->proc;
            if (id == 1) safe->openRhythmFlag (flag);
            else if (id == 2)
                safe->askName ("Name of this rhythm", p.rhythmFlagName (flag), [safe, flag] (juce::String name)
                {
                    if (safe == nullptr || flag >= (int) safe->proc.phrase.rhythms.size()) return;
                    safe->pushUndo();
                    safe->proc.phrase.rhythms[(size_t) flag].name = name.toStdString();
                    if (safe->onRhythmChanged) safe->onRhythmChanged();
                    safe->tab.repaint();
                });
            else if (id == 3) safe->removeRhythmFlag (flag);
            else if (id == 4 && flag < (int) p.rhythmParts().size()) safe->addRhythmFlag (p.phrase.rhythms[(size_t) flag].name, polyToText (p.rhythmParts()[(size_t) flag].rhythm));
            else if (id >= addId && id - addId < (int) choices.size())
                safe->addRhythmFlag (choices[(size_t) (id - addId)].name.toStdString(), choices[(size_t) (id - addId)].text);
            else if (id >= chooseId && id - chooseId < (int) choices.size())
                safe->chooseRhythm (flag, choices[(size_t) (id - chooseId)].name.toStdString(), choices[(size_t) (id - chooseId)].text);
        });
    }

    void PhrasePanel::askName (const juce::String& title, const juce::String& now, std::function<void (juce::String)> done)
    {
        auto* box = new juce::AlertWindow (title, {}, juce::MessageBoxIconType::NoIcon, this);
        box->addTextEditor ("name", now);
        box->getTextEditor ("name")->setInputRestrictions (40);
        box->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
        box->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        box->enterModalState (true, juce::ModalCallbackFunction::create ([box, done] (int result)
        {
            const auto name = box->getTextEditorContents ("name").trim();
            if (result == 1 && name.isNotEmpty()) done (name);
        }), true);
        box->getTextEditor ("name")->selectAll();
        box->getTextEditor ("name")->grabKeyboardFocus();
    }

    // -----------------------------------------------------------------------
    // Sections
    // -----------------------------------------------------------------------
    void PhrasePanel::addSection (double beat, const juce::String& name)
    {
        pushUndo();
        const auto& list = proc.phrase.sections;
        const double at = proc.phrase.barStart (proc.phrase.barAt (beat + 1.0e-6));
        auto taken = [&] (const juce::String& n)
        { return std::any_of (list.begin(), list.end(), [&] (const auto& s) { return std::abs (s.at - at) > 1.0e-6 && s.name == n.toStdString(); }); };
        auto unique = name;
        for (int k = 2; taken (unique); ++k) unique = name + " " + juce::String (k);
        proc.phrase.setSection (at, unique.toStdString());
        sections.repaint();
        statusLabel.setText (unique + " starts at bar " + juce::String (proc.phrase.barNumber (proc.phrase.barAt (at + 1.0e-6)))
                             + ". Click its name to go there, right-click for more.", juce::dontSendNotification);
    }

    void PhrasePanel::renameSection (int index, const juce::String& name)
    {
        if (index < 0 || index >= (int) proc.phrase.sections.size()) return;
        pushUndo();
        proc.phrase.sections[(size_t) index].name = name.toStdString();
        sections.repaint();
    }

    void PhrasePanel::removeSection (int index)
    {
        if (index < 0 || index >= (int) proc.phrase.sections.size()) return;
        pushUndo();
        proc.phrase.sections.erase (proc.phrase.sections.begin() + index);
        sections.repaint();
    }

    void PhrasePanel::loopSection (int index)
    {
        if (index < 0 || index >= (int) proc.phrase.sections.size()) return;
        proc.loopStart = proc.phrase.sections[(size_t) index].at;
        proc.loopEnd = proc.phrase.sectionEnd (index);
        updateLoopButton();
        tab.repaint();
    }

    void PhrasePanel::jumpToSection (int index)
    {
        if (index < 0 || index >= (int) proc.phrase.sections.size() || tapping.on || proc.recordingGuitar.load() || proc.isCountingIn()) return;
        const double at = proc.phrase.sections[(size_t) index].at;
        tab.selection.clear();
        tab.selected = -1;
        tab.boxSelected = false;
        selectionByHand = false;
        tab.cursor = tab.playMark = at;
        if (loopToggle.getToggleState()) loopSection (index);   // the loop goes along
        if (tab.onCursorMoved) tab.onCursorMoved();
        tabViewport.setViewPosition (std::max (0, (int) (at * tab.pxPerBeat)), 0);
        followedX = tabViewport.getViewPositionX();
        followWaits = false;
        if (proc.isInternalPlaying())   // Play goes on from there
        {
            proc.setInternalPlaying (false);
            proc.setInternalPlaying (true, at);
        }
    }

    void PhrasePanel::showSectionMenu (int index, double beat)
    {
        static const char* names[] = { "Intro", "Verse", "Pre-chorus", "Chorus", "Bridge", "Solo", "Riff", "Breakdown", "Outro" };
        const int bar = proc.phrase.barNumber (proc.phrase.barAt (beat + 1.0e-6));
        juce::PopupMenu m, add;
        auto& into = index >= 0 ? add : m;
        if (index < 0) m.addSectionHeader ("New section from bar " + juce::String (bar));
        for (int i = 0; i < (int) std::size (names); ++i) into.addItem (100 + i, names[i]);
        into.addItem (99, "My own name...");
        if (index >= 0)
        {
            const bool looped = proc.loopEnd.load() > proc.loopStart.load() && std::abs (proc.loopStart.load() - proc.phrase.sections[(size_t) index].at) < 1.0e-6;
            m.addSectionHeader (juce::String::fromUTF8 (proc.phrase.sections[(size_t) index].name.c_str()));
            m.addItem (1, looped ? "Stop looping it" : "Loop this section");
            m.addItem (2, "Rename...");
            m.addItem (3, "Start it at the cursor (bar " + juce::String (proc.phrase.barNumber (proc.phrase.barAt (tab.cursor + 1.0e-6))) + ")");
            m.addItem (4, "Remove it");
            m.addSeparator();
            m.addSubMenu ("New section from bar " + juce::String (bar), add);
        }
        juce::Component::SafePointer<PhrasePanel> safe (this);
        m.showMenuAsync (juce::PopupMenu::Options().withMousePosition(), [safe, index, beat] (int id)
        {
            if (safe == nullptr || id == 0) return;
            auto& list = safe->proc.phrase.sections;
            if (id >= 100) { safe->addSection (beat, names[id - 100]); return; }
            if (id == 99)
            {
                safe->askName ("Name of the new section", {}, [safe, beat] (juce::String name) { if (safe != nullptr) safe->addSection (beat, name); });
                return;
            }
            if (index >= (int) list.size()) return;
            if (id == 1)
            {
                if (safe->proc.loopEnd.load() > safe->proc.loopStart.load() && std::abs (safe->proc.loopStart.load() - list[(size_t) index].at) < 1.0e-6)
                {
                    safe->proc.loopStart = 0.0;
                    safe->proc.loopEnd = 0.0;
                    safe->updateLoopButton();
                    safe->tab.repaint();
                }
                else safe->loopSection (index);
            }
            if (id == 2)
                safe->askName ("Name of this section", juce::String::fromUTF8 (list[(size_t) index].name.c_str()),
                               [safe, index] (juce::String name) { if (safe != nullptr) safe->renameSection (index, name); });
            if (id == 3)
            {
                safe->pushUndo();
                const auto name = list[(size_t) index].name;
                list.erase (list.begin() + index);
                safe->proc.phrase.setSection (safe->proc.phrase.barStart (safe->proc.phrase.barAt (safe->tab.cursor + 1.0e-6)), name);
                safe->sections.repaint();
            }
            if (id == 4) safe->removeSection (index);
        });
    }

    // -----------------------------------------------------------------------
    juce::MidiFile PhrasePanel::buildMidiFile (bool accents)
    {
        constexpr int ppq = 960;
        double bpm = 120.0;
        Phrase phrase = proc.heardPhrase (bpm);
        auto parts = proc.rhythmParts();
        if (! accents)
        {
            for (auto& n : phrase.notes) n.accent = false;
            for (auto& part : parts) polyClearAccents (part.rhythm);
        }

        juce::MidiMessageSequence seq;
        if (! parts.empty()) seq.addEvent (juce::MidiMessage::textMetaEvent (3, "Guitar"), 0);
        // The tempo and every change (the rhythms' with their Speed up). A MIDI file holds 3.6 BPM at the slowest.
        for (const auto& t : heardTempos (proc.phrase, parts, proc.params.getRawParameterValue (ParamIDs::internalBpm)->load(), true))
            seq.addEvent (juce::MidiMessage::tempoMetaEvent (std::min (0xFFFFFF, (int) (60000000.0 / t.bpm))), std::round (t.beat * ppq));
        for (const auto& s : proc.phrase.sections)   // section names as markers
            if (s.at < proc.phrase.lengthBeats) seq.addEvent (juce::MidiMessage::textMetaEvent (6, juce::String::fromUTF8 (s.name.c_str())), std::round (s.at * ppq));
        seq.addEvent (juce::MidiMessage::timeSignatureMetaEvent (proc.phrase.beatsPerBar, proc.phrase.beatUnit), 0);
        for (const auto& m : proc.phrase.meters)   // and every change, at its bar
            seq.addEvent (juce::MidiMessage::timeSignatureMetaEvent (m.beatsPerBar, m.beatUnit), std::round (proc.phrase.barStart (m.bar) * ppq));

        proc.syncSettings();
        for (const auto& e : setupMessages (proc.midiSettings, proc.instrument.numStrings()))
            seq.addEvent (juce::MidiMessage (e.data, e.size), 0);

        for (const auto& e : renderPhrase (phrase, proc.instrument, proc.midiSettings, bpm))
            seq.addEvent (juce::MidiMessage (e.data, e.size), std::round (e.beat * ppq));

        seq.addEvent (juce::MidiMessage::endOfTrack(), proc.phrase.lengthBeats * ppq);
        seq.updateMatchedPairs();

        juce::MidiFile file;
        file.setTicksPerQuarterNote (ppq);
        file.addTrack (seq);

        // Rhythm on: its hits on a track of their own, as Play sends them.
        if (const auto hits = rhythmNotes (proc.phrase, parts, proc.rhythmLevel.load()); ! hits.empty())
        {
            juce::MidiMessageSequence rhythm;
            rhythm.addEvent (juce::MidiMessage::textMetaEvent (3, "Rhythm"), 0);
            for (const auto& h : hits)   // the ends first: at the same tick a note's end comes before the next start
                rhythm.addEvent (juce::MidiMessage::noteOff (h.channel, h.note), std::max (std::round (h.beat * ppq) + 1.0, std::round ((h.beat + h.length) * ppq)));
            for (const auto& h : hits)
                rhythm.addEvent (juce::MidiMessage::noteOn (h.channel, h.note, (juce::uint8) h.velocity), std::round (h.beat * ppq));
            rhythm.addEvent (juce::MidiMessage::endOfTrack(), proc.phrase.lengthBeats * ppq);
            rhythm.updateMatchedPairs();
            file.addTrack (rhythm);
        }
        return file;
    }

    juce::File PhrasePanel::writeTempMidi()
    {
        auto file = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("GuitarLab-phrase.mid");
        file.deleteFile();
        juce::FileOutputStream out (file);
        if (out.openedOk())
            buildMidiFile().writeTo (out);
        return file;
    }

    // -----------------------------------------------------------------------
    // Export
    // -----------------------------------------------------------------------
    TabExportInfo PhrasePanel::exportInfo (const juce::String& title) const
    {
        TabExportInfo info;
        info.title = title.toStdString();
        info.bpm = proc.currentBpm();
        return info;
    }

    void PhrasePanel::showExportMenu()
    {
        juce::PopupMenu m;
        m.addItem (1, "MIDI file (.mid) - for your DAW");
        const auto& parts = proc.rhythmParts();
        if (std::any_of (proc.phrase.notes.begin(), proc.phrase.notes.end(), [] (const NoteEvent& n) { return n.accent; })
            || std::any_of (parts.begin(), parts.end(), [] (const RhythmPart& part) { return polyHasAccents (part.rhythm); }))
            m.addItem (9, "MIDI file without accents (.mid) - accented notes and rhythm hits as loud as the others");
        m.addItem (2, "Text tab (.txt) - e|--3--5--|");
        m.addItem (3, "PDF tab (.pdf) - to print or share");
        m.addItem (7, "Sheet music + tab (.pdf) - notation with the tab under it");
        m.addItem (8, "Sheet music (.pdf) - notation only");
        m.addItem (4, "MusicXML (.musicxml) - MuseScore, Guitar Pro, Sibelius, Finale");
        m.addItem (6, "Guitar Pro 3 (.gp3) - Guitar Pro, TuxGuitar, Songsterr", proc.instrument.numStrings() <= 7);
        m.addSeparator();
        m.addItem (5, "Copy text tab to the clipboard");
        juce::Component::SafePointer<PhrasePanel> safe (this);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&exportButton), [safe] (int kind)
        {
            if (safe == nullptr || kind == 0) return;
            if (kind == 5)
            {
                juce::SystemClipboard::copyTextToClipboard (juce::String (phraseToTextTab (safe->heardPhrase(), safe->proc.instrument,
                                                                                         safe->exportInfo ("Guitar Lab phrase"))));
                safe->statusLabel.setText ("Text tab copied. Paste it anywhere with Ctrl + V.", juce::dontSendNotification);
                return;
            }
            safe->exportAs (kind);
        });
    }

    void PhrasePanel::exportAs (int kind)
    {
        static const char* extensions[] = { "", "mid", "txt", "pdf", "musicxml", "", "gp3", "pdf", "pdf", "mid" };
        static const char* what[] = { "", "a MIDI file", "text tab", "a PDF", "MusicXML", "", "a Guitar Pro 3 file", "sheet music", "sheet music", "a MIDI file" };
        const juce::String ext (extensions[kind]);
        chooser = std::make_unique<juce::FileChooser> ("Save the phrase as " + juce::String (what[kind]),
                                                       juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
                                                           .getChildFile ("GuitarLab phrase." + ext),
                                                       "*." + ext);
        chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                              [this, kind, ext] (const juce::FileChooser& fc)
        {
            auto file = fc.getResult();
            if (file == juce::File()) return;
            file = file.withFileExtension (ext);
            const auto info = exportInfo (file.getFileNameWithoutExtension());
            bool ok = false;
            file.deleteFile();
            if (kind == 1 || kind == 9)
            {
                juce::FileOutputStream out (file);
                ok = out.openedOk() && buildMidiFile (kind == 1).writeTo (out);
            }
            else
            {
                const Phrase phrase = heardPhrase();
                const std::string data = kind == 2 ? phraseToTextTab (phrase, proc.instrument, info)
                                       : kind == 3 ? phraseToPdf (phrase, proc.instrument, info)
                                       : kind == 6 ? phraseToGuitarPro3 (phrase, proc.instrument, info)
                                       : kind == 7 || kind == 8 ? phraseToSheetMusicPdf (phrase, proc.instrument, info, kind == 7)
                                                   : phraseToMusicXml (phrase, proc.instrument, info);
                juce::FileOutputStream out (file);
                ok = out.openedOk() && out.write (data.data(), data.size());
            }
            statusLabel.setText (ok ? "Saved " + file.getFileName() : juce::String ("Could not save the file."), juce::dontSendNotification);
        });
    }

    // -----------------------------------------------------------------------
    // Selected notes
    // -----------------------------------------------------------------------
    std::vector<int> PhrasePanel::selectedIndices() const
    {
        std::vector<int> out;
        for (int i : tab.selection)
            if (i >= 0 && i < (int) proc.phrase.notes.size()) out.push_back (i);
        if (out.empty() && tab.selected >= 0 && tab.selected < (int) proc.phrase.notes.size())
            out.push_back (tab.selected);
        std::sort (out.begin(), out.end());
        out.erase (std::unique (out.begin(), out.end()), out.end());
        return out;
    }

    void PhrasePanel::selectMatching (const std::vector<NoteEvent>& wanted)
    {
        // Indices change when the phrase is sorted: find the notes again by string, fret and start.
        tab.selection.clear();
        for (const auto& w : wanted)
            for (int i = 0; i < (int) proc.phrase.notes.size(); ++i)
            {
                const auto& n = proc.phrase.notes[(size_t) i];
                if (n.string == w.string && n.fret == w.fret && std::abs (n.start - w.start) < 1e-6 && ! tab.isSelected (i))
                {
                    tab.selection.push_back (i);
                    break;
                }
            }
        tab.selected = tab.selection.empty() ? -1 : tab.selection.front();
        if (tab.selected >= 0) loadControlsFrom (proc.phrase.notes[(size_t) tab.selected]);
        board.setMarks (marks());
        tab.repaint();
    }

    void PhrasePanel::selectAll()
    {
        insertMode = false;
        tab.selection.clear();
        for (int i = 0; i < (int) proc.phrase.notes.size(); ++i) tab.selection.push_back (i);
        tab.selected = tab.selection.empty() ? -1 : 0;
        selectionByHand = true;
        tab.repaint();
        statusLabel.setText (juce::String ((int) tab.selection.size()) + " notes selected.", juce::dontSendNotification);
    }

    void PhrasePanel::selectSide (int direction)
    {
        // From the selection: right = from its first note on, left = up to its last note; the selected notes and the notes
        // starting with them (all strings) stay selected. No selection: from the cursor, right = notes that start there or
        // later, left = notes that start before it (a note ringing over it counts as left). All strings.
        const auto& notes = proc.phrase.notes;
        double first = 1.0e9, last = -1.0e9;
        for (int i : tab.selection)
            if (i >= 0 && i < (int) notes.size())
            {
                first = std::min (first, notes[(size_t) i].start);
                last = std::max (last, notes[(size_t) i].start);
            }
        const bool fromSelection = last >= first;
        insertMode = false;
        tab.selection.clear();
        for (int i = 0; i < (int) notes.size(); ++i)
        {
            const double s = notes[(size_t) i].start;
            // Within 1/1000 beat = the same time (a slide's target note starts where the slide ends, Phrase.cpp).
            if (fromSelection ? (direction > 0 ? s >= first - 1.0e-3 : s <= last + 1.0e-3)
                              : (direction > 0 ? s >= tab.cursor - 1.0e-3 : s < tab.cursor - 1.0e-3))
                tab.selection.push_back (i);
        }
        if (! tab.isSelected (tab.selected)) tab.selected = tab.selection.empty() ? -1 : tab.selection.front();
        selectionByHand = true;
        tab.repaint();
        statusLabel.setText (juce::String ((int) tab.selection.size()) + " notes selected ("
                             + (direction > 0 ? "from " : fromSelection ? "up to " : "before ")
                             + (fromSelection ? "the selection" : "the cursor") + ").", juce::dontSendNotification);
    }

    void PhrasePanel::copySelection()
    {
        const auto idx = selectedIndices();
        if (idx.empty()) { statusLabel.setText ("Select notes first (click, Ctrl + click, or drag a box).", juce::dontSendNotification); return; }
        clipboard.clear();
        double first = 1e9;
        for (int i : idx) first = std::min (first, proc.phrase.notes[(size_t) i].start);
        for (int i : idx)
        {
            auto n = proc.phrase.notes[(size_t) i];
            n.start -= first;
            shiftTuplets (n, -first);   // a tuplet goes along with its notes
            clipboard.push_back (n);
        }
        statusLabel.setText ("Copied " + juce::String ((int) clipboard.size()) + " notes. Move the cursor and press Paste.",
                             juce::dontSendNotification);
    }

    void PhrasePanel::deleteSelection()
    {
        auto idx = selectedIndices();
        if (idx.empty()) return;
        pushUndo();
        for (auto it = idx.rbegin(); it != idx.rend(); ++it)
            proc.phrase.notes.erase (proc.phrase.notes.begin() + *it);
        tab.selection.clear();
        tab.selected = -1;
        commit();
    }

    void PhrasePanel::pasteClipboard()
    {
        if (clipboard.empty()) { statusLabel.setText ("Nothing copied yet.", juce::dontSendNotification); return; }
        pushUndo();

        // Copied notes all on one string go to the string row of the cursor (same frets), when it has one.
        int toString = tab.cursorString >= 0 && tab.cursorString < proc.instrument.numStrings() ? tab.cursorString : -1;
        for (const auto& n : clipboard)
            if (n.string != clipboard.front().string) toString = -1;

        // Notes selected by hand (box drag, Ctrl + click, Ctrl + A): they go, and the paste starts where the first of
        // them started (on their own strings). Otherwise it goes to the cursor.
        if (const auto idx = selectedIndices(); selectionByHand && ! tab.selection.empty() && ! idx.empty())
        {
            double first = 1.0e9;
            for (int i : idx) first = std::min (first, proc.phrase.notes[(size_t) i].start);
            for (auto it = idx.rbegin(); it != idx.rend(); ++it)   // from the back, so the indices stay right
                proc.phrase.notes.erase (proc.phrase.notes.begin() + *it);
            tab.selection.clear();
            tab.selected = -1;
            tab.cursor = first;
            toString = -1;
        }

        // Chords keep their own (new) group numbers.
        std::map<int, int> groups;
        std::vector<NoteEvent> pasted;
        double end = tab.cursor;
        for (auto n : clipboard)
        {
            n.start += tab.cursor;
            shiftTuplets (n, tab.cursor);
            if (toString >= 0) n.string = toString;
            if (n.group >= 0)
            {
                if (! groups.count (n.group)) groups[n.group] = proc.phrase.nextGroup++;
                n.group = groups[n.group];
            }
            end = std::max (end, n.start + n.length);
            pasted.push_back (n);
        }

        // Pasted notes win (one note per string at a time): a note already there that would still ring when a pasted
        // note on its string starts ends there; one that starts inside a pasted note goes.
        auto& notes = proc.phrase.notes;
        std::vector<bool> gone (notes.size(), false);
        for (size_t i = 0; i < notes.size(); ++i)
            for (const auto& p : pasted)
            {
                auto& m = notes[i];
                if (gone[i] || m.string != p.string
                    || m.start >= p.start + p.length - 1.0e-9 || p.start >= m.start + m.length - 1.0e-9)
                    continue;
                if (m.start >= p.start - 1.0e-9) gone[i] = true;
                else cutNote (m, p.start - m.start);
            }
        std::vector<NoteEvent> kept;
        for (size_t i = 0; i < notes.size(); ++i)
            if (! gone[i]) kept.push_back (notes[i]);
        notes = std::move (kept);
        notes.insert (notes.end(), pasted.begin(), pasted.end());
        // Make the phrase long enough.
        growInPowersOfTwo (proc.phrase, end);

        tab.cursor = std::min (end, proc.phrase.lengthBeats - stepBeats());
        commit();
        selectMatching (pasted);
        selectionByHand = false;   // pasting again repeats them after these (it does not replace them)
        statusLabel.setText ("Pasted " + juce::String ((int) pasted.size()) + " notes.", juce::dontSendNotification);
    }

    double PhrasePanel::moveSelection (double beats, bool undoStep)
    {
        const auto idx = selectedIndices();
        if (idx.empty()) return 0.0;
        double first = 1e9;
        for (int i : idx) first = std::min (first, proc.phrase.notes[(size_t) i].start);
        beats = std::max (beats, -first); // not before the start
        if (std::abs (beats) < 1e-9) return 0.0;

        if (undoStep) pushUndo();
        // Moved right into the notes after it (on its string): those and everything after them (all strings) move right
        // as far as it goes past them, like a longer note pushes them. The phrase grows to hold it all.
        if (beats > 0.0)
        {
            auto& notes = proc.phrase.notes;
            auto chosen = [&idx] (int i) { return std::find (idx.begin(), idx.end(), i) != idx.end(); };
            double push = 0.0, pushFrom = 1.0e9, end = 0.0;
            for (int i : idx)
            {
                const auto& n = notes[(size_t) i];
                const double nEnd = n.start + n.length;
                for (int k = 0; k < (int) notes.size(); ++k)
                    if (const auto& m = notes[(size_t) k]; ! chosen (k) && m.string == n.string
                        && m.start >= n.start - 1.0e-9 && m.start < nEnd + beats - 1.0e-9)
                    {
                        push = std::max (push, nEnd + beats - std::max (m.start, nEnd));
                        pushFrom = std::min (pushFrom, m.start);
                    }
                end = std::max (end, nEnd + beats);
            }
            for (int k = 0; k < (int) notes.size(); ++k)
            {
                auto& m = notes[(size_t) k];
                if (push > 1.0e-9 && ! chosen (k) && m.start >= pushFrom - 1.0e-9)
                {
                    m.start += push;
                    shiftTuplets (m, push);
                }
                end = std::max (end, m.start + m.length);
            }
            if (end > proc.phrase.lengthBeats)
                growToHold (proc.phrase, end);
        }
        std::vector<NoteEvent> moved;
        for (int i : idx)
        {
            auto& n = proc.phrase.notes[(size_t) i];
            n.start = std::min (n.start + beats, proc.phrase.lengthBeats - 0.05);
            shiftTuplets (n, beats);   // its tuplets go along
            moved.push_back (n);
        }
        // Moved left into the notes before it: those that ended where the selection started (all strings) now end where
        // it starts (the mirror of a longer note pushing the rest right). Notes that rang over it before keep their length.
        if (beats < 0.0)
        {
            const double newFirst = first + beats;
            for (int i = 0; i < (int) proc.phrase.notes.size(); ++i)
                if (auto& m = proc.phrase.notes[(size_t) i]; std::find (idx.begin(), idx.end(), i) == idx.end()
                    && m.start < newFirst - 1.0e-9 && m.start + m.length > newFirst + 1.0e-9 && m.start + m.length <= first + 1.0e-6)
                    cutNote (m, newFirst - m.start);
        }
        commit();
        selectMatching (moved);
        return beats;
    }

    void PhrasePanel::movedNotesWin()
    {
        // Like paste: a note on a moved note's string that still rings when it starts ends there; one that starts
        // inside it goes. Part of the move's undo step.
        auto& notes = proc.phrase.notes;
        const auto idx = selectedIndices();
        std::vector<NoteEvent> moved;
        for (int i : idx) moved.push_back (notes[(size_t) i]);
        std::vector<bool> gone (notes.size(), false);
        for (size_t i = 0; i < notes.size(); ++i)
            if (std::find (idx.begin(), idx.end(), (int) i) == idx.end())
                for (const auto& p : moved)
                {
                    auto& m = notes[i];
                    if (gone[i] || m.string != p.string
                        || m.start >= p.start + p.length - 1.0e-9 || p.start >= m.start + m.length - 1.0e-9)
                        continue;
                    if (m.start >= p.start - 1.0e-9) gone[i] = true;
                    else cutNote (m, p.start - m.start);
                }
        std::vector<NoteEvent> kept;
        for (size_t i = 0; i < notes.size(); ++i)
            if (! gone[i]) kept.push_back (notes[i]);
        notes = std::move (kept);
        commit();
        selectMatching (moved);
    }

    void PhrasePanel::scaleSelection (double ratio)
    {
        // The selected notes (and the rest of their chords) play "ratio" times as long, from where the selection starts:
        // half the Step = twice as fast. The notes after the selection move along: no overlap, no gap.
        auto idx = selectedIndices();
        auto& notes = proc.phrase.notes;
        for (size_t k = 0, count = idx.size(); k < count; ++k)
            if (const int group = notes[(size_t) idx[k]].group; group >= 0)
                for (int i = 0; i < (int) notes.size(); ++i)
                    if (notes[(size_t) i].group == group && std::find (idx.begin(), idx.end(), i) == idx.end())
                        idx.push_back (i);
        if (idx.empty() || std::abs (ratio - 1.0) < 1.0e-9) return;

        double from = 1.0e9, to = 0.0;
        std::map<int, double> chordStart;   // a strummed chord keeps its strum: it moves by its first note
        for (int i : idx)
        {
            const auto& n = notes[(size_t) i];
            from = std::min (from, n.start);
            to = std::max (to, n.start + n.length);
            if (n.group >= 0) chordStart[n.group] = chordStart.count (n.group) ? std::min (chordStart[n.group], n.start) : n.start;
        }
        const double shift = (to - from) * (ratio - 1.0);

        pushUndo();
        std::vector<NoteEvent> changed;
        double end = 0.0;
        for (int i = 0; i < (int) notes.size(); ++i)
        {
            auto& n = notes[(size_t) i];
            if (std::find (idx.begin(), idx.end(), i) != idx.end())
            {
                const double anchor = n.group >= 0 ? chordStart[n.group] : n.start;
                n.start = from + (anchor - from) * ratio + (n.start - anchor);
                n.length *= ratio;
                if (n.tuplet >= 2) { n.tupletFrom = from + (n.tupletFrom - from) * ratio; n.tupletSpan *= ratio; }
                for (auto& t : n.innerTuplets) { t.from = from + (t.from - from) * ratio; t.span *= ratio; }
                changed.push_back (n);
            }
            else if (n.start >= to - 1.0e-9)
            {
                n.start += shift;
                shiftTuplets (n, shift);
            }
            end = std::max (end, n.start + n.length);
        }
        if (end > proc.phrase.lengthBeats)   // longer than the phrase: it grows (whole bars, up to kMaxBars)
            growToHold (proc.phrase, end);
        commit();
        selectMatching (changed);
        selectionByHand = true;
        statusLabel.setText ("The selection now plays " + juce::String (ratio, 2) + " times as long ("
                             + (ratio < 1.0 ? "faster" : "slower") + "); the notes after it moved along. Ctrl + Z takes it back.",
                             juce::dontSendNotification);
    }

    void PhrasePanel::lengthenSelection (double beats, bool undoStep)
    {
        // Only the selected notes: each note of a chord has its own length (select the whole chord to change it all).
        const auto idx = selectedIndices();
        if (idx.empty())
        {
            statusLabel.setText ("Select a note first (click it; drag a box over a chord to change all its notes).", juce::dontSendNotification);
            return;
        }
        auto& notes = proc.phrase.notes;

        if (undoStep) pushUndo();   // a length drag on the tab view makes one undo step for the whole drag
        std::vector<NoteEvent> changed;
        double end = 0.0;
        // One note per string: a note that would grow into the next note on its string pushes that note and everything
        // after it (all strings) to the right, as far as it grows past it.
        double push = 0.0, pushFrom = 1.0e9;
        for (int i : idx)
        {
            const auto& n = notes[(size_t) i];
            double room = 1.0e9;
            for (const auto& m : notes)
                if (m.string == n.string && m.start > n.start + 1.0e-9) room = std::min (room, m.start - n.start);
            if (beats > 0.0 && n.length + beats > room + 1.0e-9)
            {
                push = std::max (push, n.length + beats - std::max (n.length, room));
                pushFrom = std::min (pushFrom, n.start + room);
            }
        }
        if (push > 0.0) makeRoom (pushFrom, push);
        const bool blocked = push > 0.0;

        for (int i : idx)
        {
            auto& n = notes[(size_t) i];
            // Never shorter than a 64th (a tuplet note: its own 64th, a triplet 64th).
            const double shortest = shortestLengthOf (n, proc.phrase.meterAt (proc.phrase.barAt (n.start)).beatUnit);
            n.length = std::max (shortest, n.length + beats);
            end = std::max (end, n.start + n.length);
            changed.push_back (n);
        }
        if (end > proc.phrase.lengthBeats)   // longer than the phrase: it grows (whole bars, up to kMaxBars)
            growToHold (proc.phrase, end);
        commit();
        selectMatching (changed);
        const auto& shown = changed.front();
        auto count = [] (double v) { return std::abs (v - std::round (v)) < 1.0e-6 ? juce::String ((int) std::lround (v)) : juce::String (v, 2); };
        statusLabel.setText ("Length: " + lengthWords (shown, proc.phrase.meterAt (proc.phrase.barAt (shown.start)).beatUnit)
                             + " = " + juce::String (shown.length, 4) + " beats"
                             + (blocked ? "   (the notes after it moved " + count (push * 64.0) + " 64ths later, on all strings)" : juce::String()),
                             juce::dontSendNotification);
    }

    void PhrasePanel::setSelectionFret (int fret, bool undoStep)
    {
        // Every selected note goes to this fret on its own string; a slide keeps its distance (8/10 -> 3/5).
        const auto idx = selectedIndices();
        if (idx.empty()) return;
        if (undoStep) pushUndo();
        auto& notes = proc.phrase.notes;
        // Slides into their own target note ("10/" + "12"): afterwards they aim at that note's (new) fret.
        std::vector<std::pair<size_t, size_t>> slides;   // sliding note, its target
        for (size_t i = 0; i < notes.size(); ++i)
            if (notes[i].slide == SlideType::SlideTo && slideTargetFollows (proc.phrase, notes[i]))
                for (size_t t = 0; t < notes.size(); ++t)
                    if (notes[t].string == notes[i].string && notes[t].fret == notes[i].slideToFret
                        && std::abs (notes[t].start - (notes[i].start + notes[i].length)) < 1.0e-3)
                        slides.push_back ({ i, t });
        std::vector<NoteEvent> changed;
        for (int i : idx)
        {
            auto& n = notes[(size_t) i];
            n.slideToFret = juce::jlimit (0, kNumFrets, n.slideToFret + fret - n.fret);
            n.fret = fret;
        }
        for (auto [i, t] : slides) notes[i].slideToFret = notes[t].fret;
        for (int i : idx) changed.push_back (notes[(size_t) i]);
        commit();
        selectMatching (changed);
        selectionByHand = true;
        statusLabel.setText ("Fret " + juce::String (fret) + " on " + juce::String ((int) changed.size()) + (changed.size() == 1 ? " note" : " notes")
                             + ". Type two digits quickly for frets 10 to 24.", juce::dontSendNotification);
    }

    void PhrasePanel::transposeSelection (int semitones)
    {
        const auto idx = selectedIndices();
        if (idx.empty()) return;
        for (int i : idx)
        {
            const int f = proc.phrase.notes[(size_t) i].fret + semitones;
            if (f < 0 || f > kNumFrets) { statusLabel.setText ("Cannot move past the nut or fret 24.", juce::dontSendNotification); return; }
        }
        pushUndo();
        std::vector<NoteEvent> moved;
        for (int i : idx)
        {
            auto& n = proc.phrase.notes[(size_t) i];
            n.fret += semitones;
            n.slideToFret = juce::jlimit (0, kNumFrets, n.slideToFret + semitones);
            moved.push_back (n);
        }
        commit();
        selectMatching (moved);
    }

    bool PhrasePanel::moveSelectionString (int direction, bool undoStep, bool samePitch)
    {
        const auto idx = selectedIndices();
        if (idx.empty()) return false;
        const auto& tuning = proc.instrument.tuning();
        for (int i : idx)
        {
            const auto& n = proc.phrase.notes[(size_t) i];
            const int s = n.string + direction;
            const int f = s < 0 || s >= proc.instrument.numStrings() ? -1
                        : samePitch ? n.fret + tuning[(size_t) n.string] - tuning[(size_t) s] : n.fret;
            if (f < 0 || f > kNumFrets) { statusLabel.setText ("That note cannot be played on the next string.", juce::dontSendNotification); return false; }
        }
        if (undoStep) pushUndo();
        std::vector<NoteEvent> moved;
        for (int i : idx)
        {
            auto& n = proc.phrase.notes[(size_t) i];
            const int s = n.string + direction;
            const int shift = samePitch ? tuning[(size_t) n.string] - tuning[(size_t) s] : 0;
            n.fret += shift;
            n.slideToFret = juce::jlimit (0, kNumFrets, n.slideToFret + shift);
            n.string = s;
            moved.push_back (n);
        }
        commit();
        selectMatching (moved);
        return true;
    }

    bool PhrasePanel::handleKey (const juce::KeyPress& k)
    {
        const auto mods = k.getModifiers();
        const bool ctrl = mods.isCommandDown() || mods.isCtrlDown();
        const int code = k.getKeyCode();
        if (tapping.on)
        {
            // Tap rhythm: a Tap key is a tap (holding it is one tap), Esc stops; other keys do nothing meanwhile.
            if (k == juce::KeyPress::escapeKey) { endTapRhythm (false); return true; }
            const auto keys = tapKeys();
            for (int i = 0; i < keys.length(); ++i)
                if (juce::CharacterFunctions::toUpperCase ((juce::juce_wchar) code) == keys[i] && ! ctrl)
                {
                    if (! tapping.held[(size_t) i])
                    {
                        tapping.held[(size_t) i] = true;
                        tapRhythm();
                    }
                    return true;
                }
            return true;
        }
        if (k == juce::KeyPress::deleteKey || k == juce::KeyPress::backspaceKey)
        {
            // Write mode: notes you selected (click, box drag, Ctrl + A) go; else one step back, like Backspace in text.
            if (writeToggle.getToggleState() && ! (selectionByHand && ! tab.selection.empty())) deleteStepBack();
            else deleteSelection();
            return true;
        }
        // Ctrl + R: the step editor for the selected notes' rhythm.
        if (ctrl && ! mods.isShiftDown() && (code == 'R' || code == 'r'))
        {
            showRhythmEditor (selectionByHand ? selectedIndices() : std::vector<int> {});
            return true;
        }
        if (ctrl && (code == 'C' || code == 'c')) { copySelection(); return true; }
        if (ctrl && (code == 'X' || code == 'x')) { copySelection(); deleteSelection(); return true; }
        if (ctrl && (code == 'V' || code == 'v')) { pasteClipboard(); return true; }
        if (ctrl && (code == 'A' || code == 'a')) { selectAll(); return true; }
        if (ctrl && (code == 'Z' || code == 'z')) { undo(); return true; }
        if (ctrl && (code == 'Y' || code == 'y')) { redo(); return true; }
        if (k == juce::KeyPress::returnKey && writeToggle.getToggleState()) { nextStep(); return true; }
        // Digits with notes selected by hand: they all go to that fret (two digits typed quickly = 10 .. 24).
        if (const auto ch = k.getTextCharacter(); ch >= '0' && ch <= '9' && ! ctrl && ! mods.isAltDown()
            && selectionByHand && ! tab.selection.empty())
        {
            const int digit = (int) (ch - '0');
            const auto now = juce::Time::getMillisecondCounter();
            const bool second = now - fretTypedAt < 800 && fretTyped >= 1 && fretTyped * 10 + digit <= kNumFrets;
            fretTyped = second ? fretTyped * 10 + digit : digit;
            fretTypedAt = now;
            setSelectionFret (fretTyped, ! second);   // the second digit is part of the first one's undo step
            return true;
        }
        // Digits with the cursor on a string (an empty place clicked): a note with that fret there, the cursor moves on.
        if (const auto ch = k.getTextCharacter(); ch >= '0' && ch <= '9' && ! ctrl && ! mods.isAltDown()
            && tab.cursorString >= 0 && tab.cursorString < proc.instrument.numStrings())
        {
            const int digit = (int) (ch - '0');
            const auto now = juce::Time::getMillisecondCounter();
            auto& notes = proc.phrase.notes;
            const auto typed = std::find_if (notes.begin(), notes.end(), [this] (const NoteEvent& m)
                { return m.string == typedNote.string && m.fret == typedNote.fret && std::abs (m.start - typedNote.start) < 1.0e-9; });
            if (now - fretTypedAt < 800 && typed != notes.end() && typed->fret >= 1 && typed->fret * 10 + digit <= kNumFrets)
            {
                typed->fret = typed->fret * 10 + digit;   // the second digit: 1 then 2 = 12 (the same note, same undo step)
                typedNote = *typed;
                commit();
                selectMatching ({ typedNote });
            }
            else
            {
                writeNote ({ tab.cursorString, digit });
                if (tab.selected >= 0 && tab.selected < (int) notes.size()) typedNote = notes[(size_t) tab.selected];
            }
            fretTypedAt = now;
            // Hear it.
            proc.liveNoteOn (typedNote.string, typedNote.fret);
            juce::Component::SafePointer<PhrasePanel> safe (this);
            juce::Timer::callAfterDelay (350, [safe, s = typedNote.string] { if (safe != nullptr) safe->proc.liveNoteOff (s); });
            return true;
        }
        if (k.getTextCharacter() == '/' && writeToggle.getToggleState())  { armSlide (1); return true; }
        if (k.getTextCharacter() == '\\' && writeToggle.getToggleState()) { armSlide (-1); return true; }
        if ((code == 'B' || code == 'b') && ! ctrl && writeToggle.getToggleState()) { armBend (mods.isShiftDown() ? -1 : 1); return true; }
        if ((code == 'Q' || code == 'q') && ! ctrl) { quarterBend (mods.isShiftDown() ? -1 : 1); return true; }
        if ((code == 'T' || code == 't') && ! ctrl) { tapTempo(); return true; }
        // Shift + A / D: everything left / right of the mouse (or the cursor).
        if ((code == 'A' || code == 'a') && ! ctrl && mods.isShiftDown()) { selectSide (-1); return true; }
        if ((code == 'D' || code == 'd') && ! ctrl && mods.isShiftDown()) { selectSide (1); return true; }
        // F: palm mute on / off for the selected notes and the next ones (like the switch).
        if ((code == 'F' || code == 'f') && ! ctrl && ! mods.isShiftDown())
        {
            palmMuteToggle.setToggleState (! palmMuteToggle.getToggleState(), juce::dontSendNotification);
            memory.captureAll();
            if (selectionByHand && ! tab.selection.empty()) applyControlsToSelected();
            statusLabel.setText (juce::String ("Palm mute ") + (palmMuteToggle.getToggleState() ? "on" : "off")
                                 + (selectionByHand && ! tab.selection.empty() ? " for the selected notes and the next ones."
                                                                               : " for the next notes.") + " F again switches it back.",
                                 juce::dontSendNotification);
            return true;
        }
        // W / E: down / up stroke for the selected notes and the next ones (toggles).
        if ((code == 'W' || code == 'w' || code == 'E' || code == 'e') && ! ctrl && ! mods.isShiftDown())
        {
            toggleKeyPick (code == 'W' || code == 'w' ? 1 : 2);
            return true;
        }
        // A / D / S in Write mode: hammer-on / pull-off / tap for the notes written next (toggles, one at a time).
        if ((code == 'A' || code == 'a' || code == 'D' || code == 'd' || code == 'S' || code == 's') && ! ctrl
            && writeToggle.getToggleState())
        {
            if (! mods.isShiftDown())
                toggleKeyTechnique (code == 'A' || code == 'a' ? Technique::HammerOn
                                  : code == 'D' || code == 'd' ? Technique::PullOff : Technique::Tap);
            return true;   // taken here so the DAW does not get them
        }
        if (code == juce::KeyPress::leftKey && ctrl)  { stepLength (-1); return true; }
        if (code == juce::KeyPress::rightKey && ctrl) { stepLength (1); return true; }
        if (code == juce::KeyPress::leftKey)  { nudgeSelection (-1, mods); return true; }
        if (code == juce::KeyPress::rightKey) { nudgeSelection (1, mods); return true; }
        if (code == juce::KeyPress::upKey)    { if (mods.isShiftDown()) moveSelectionString (-1); else transposeSelection (1); return true; }
        if (code == juce::KeyPress::downKey)  { if (mods.isShiftDown()) moveSelectionString (1); else transposeSelection (-1); return true; }
        return false;
    }

    void PhrasePanel::setZoom (float factor, double anchorBeat, int anchorOffset)
    {
        if (factor <= 0.0f)
        {
            // Fit: the whole phrase in the window
            const float fit = (tabViewport.getWidth() - kTabLeft * 2) / (float) std::max (1.0, proc.phrase.lengthBeats);
            zoom = std::max (0.02f, fit / kPxPerBeat);
        }
        else
            zoom = juce::jlimit (0.02f, 40.0f, factor);
        autoFit = false;

        // Buttons: keep the cursor in view. Ctrl + wheel: the view edge on the mouse's half stays where it is (mouse in the
        // left half: the left edge; right half: the right edge).
        const double cursorBeat = tab.cursor, oldPx = tab.pxPerBeat;
        const int viewW = tabViewport.getWidth(), oldViewX = tabViewport.getViewPositionX();
        const double leftBeat = anchorBeat - anchorOffset / oldPx, rightBeat = anchorBeat + (viewW - anchorOffset) / oldPx;
        refresh();
        auto xOf = [this] (double beat) { return (int) std::lround (kTabLeft + beat * tab.pxPerBeat); };
        int x = xOf (cursorBeat) - viewW / 2;
        if (anchorBeat >= 0.0)
            x = anchorOffset < viewW / 2 ? (oldViewX == 0 ? 0 : xOf (leftBeat)) : xOf (rightBeat) - viewW;
        tabViewport.setViewPosition (std::max (0, x), 0);
    }

    void PhrasePanel::updateLoopButton()
    {
        loopToggle.setToggleState (proc.loopEnd.load() > proc.loopStart.load(), juce::dontSendNotification);
    }

    // -----------------------------------------------------------------------
    void PhrasePanel::paint (juce::Graphics& g)
    {
        g.fillAll (theme::background);

        // The transport bar (play, record, tempo, playing switches, undo, export) across the whole width.
        g.setColour (juce::Colour (0xff121418));
        g.fillRect (commandArea);
        g.setColour (theme::outline);
        g.fillRect (commandArea.withHeight (1));
        g.fillRect (commandArea.withTop (commandArea.getBottom() - 1));
    }

    namespace
    {
        using FlowItem = std::pair<juce::Component*, int>;   // a control and its width

        // Lays groups of controls left to right; a group that does not fit starts the next row (a group is never split
        // or squeezed). Returns the rows used.
        int flowGroups (const std::vector<std::vector<FlowItem>>& groups, juce::Rectangle<int> area, bool apply,
                        int groupGap, int rowHeight = 28)
        {
            constexpr int itemGap = 4, rowGap = 6;
            int rows = 1, x = area.getX(), y = area.getY();
            for (const auto& group : groups)
            {
                int width = -itemGap;
                for (const auto& item : group) width += item.second + itemGap;
                if (x > area.getX() && x + width > area.getRight())   // does not fit: the next row
                {
                    ++rows;
                    x = area.getX();
                    y += rowHeight + rowGap;
                }
                for (const auto& [c, w] : group)
                {
                    if (apply) c->setBounds (x, y, w, rowHeight);
                    x += w + itemGap;
                }
                x += groupGap - itemGap;
            }
            return rows;
        }

        // A row of controls, each centred in a row of height `rowHeight` (round buttons are taller than the rest).
        struct TransportItem { juce::Component* c; int width, height; };

        int itemsWidth (const std::vector<TransportItem>& items, int gap)
        {
            int w = -gap;
            for (const auto& i : items) w += i.width + gap;
            return w;
        }

        void placeItems (const std::vector<TransportItem>& items, int x, int y, int rowHeight, int gap)
        {
            for (const auto& i : items)
            {
                i.c->setBounds (x, y + (rowHeight - i.height) / 2, i.width, i.height);
                x += i.width + gap;
            }
        }
    }

    int PhrasePanel::layoutTransport (juce::Rectangle<int> area, bool apply)
    {
        // Left: play and record, the tempo, the playing switches. Right: undo, clear and getting the phrase out.
        // One row when it fits, else the right part goes to a second row.
        constexpr int gap = 5, rowHeight = 48;
        const std::vector<TransportItem> left {
            { &playButton, 40, 40 }, { &recordButton, 40, 40 }, { &tempoBox, 52, 30 }, { &tapButton, 48, 30 },
            { &playFromCursorToggle, 92, 28 }, { &countInToggle, 76, 28 }, { &loopToggle, 98, 28 },
            { &metronomeToggle, 90, 28 }, { &rhythmToggle, 72, 28 }, { &tapBackingToggle, 74, 28 } };
        const std::vector<TransportItem> right {
            { &undoButton, 58, 30 }, { &clearButton, 58, 30 }, { &exportButton, 88, 32 }, { &dragArea, 146, 32 },
            { &toReharmButton, 118, 32 } };
        const int lw = itemsWidth (left, gap) + 3 * 10, rw = itemsWidth (right, gap) + 10; // + the wider gaps between groups
        const int rows = lw + 12 + rw <= area.getWidth() ? 1 : 2;
        if (apply)
        {
            // Wider gaps after Record guitar, after Tap, and after Clear.
            int x = area.getX();
            const int y = area.getY();
            placeItems ({ left[0], left[1] }, x, y, rowHeight, gap);
            x += 40 + gap + 40 + 16;
            placeItems ({ left[2], left[3] }, x, y, rowHeight, 4);
            x += 52 + 4 + 48 + 16;
            placeItems ({ left.begin() + 4, left.end() }, x, y, rowHeight, gap);

            const int ry = rows == 1 ? y : y + rowHeight + 4;
            int rx = rows == 1 ? area.getRight() - rw : area.getX();
            placeItems ({ right[0], right[1] }, rx, ry, rowHeight, 4);
            rx += 58 + 4 + 58 + 14;
            placeItems ({ right.begin() + 2, right.end() }, rx, ry, rowHeight, gap);
        }
        return rows;
    }

    int PhrasePanel::layoutEditRow (juce::Rectangle<int> area, bool apply)
    {
        // Editing the selection, moving it, tapping a rhythm, zooming.
        return flowGroups ({
            { { &deleteButton, 92 }, { &cutButton, 46 }, { &copyButton, 52 }, { &pasteButton, 54 } },
            { { &editLabel, 66 }, { &earlierButton, 28 }, { &laterButton, 28 }, { &pitchUpButton, 34 }, { &pitchDownButton, 34 },
              { &shorterButton, 64 }, { &longerButton, 60 } },
            { { &tapRhythmButton, 88 }, { &tapKeysBox, 40 } },
            { { &zoomLabel, 44 }, { &zoomOutButton, 30 }, { &zoomInButton, 30 }, { &zoomFitButton, 42 } },
        }, area, apply, 14);
    }

    int PhrasePanel::layoutInspector (juce::Rectangle<int> area, bool apply)
    {
        // One column, top to bottom: writing, the note, bends and slides, vibrato and tremolo, chords, the form of the
        // phrase, the views. Small captions sit over their boxes; thin lines (drawn in paint) split the groups.
        constexpr int row = 28, caption = 15, gap = 8;
        const int x = area.getX(), w = area.getWidth();
        int y = area.getY();
        std::vector<int> lines;

        auto cols = [&] (std::initializer_list<juce::Component*> items, int h)
        {
            const int n = (int) items.size(), cw = (w - (n - 1) * 6) / n;
            int i = 0;
            for (auto* c : items)
            {
                if (c != nullptr && apply) c->setBounds (x + i * (cw + 6), y, cw, h);
                ++i;
            }
            y += h + gap;
        };
        auto captions = [&] (std::initializer_list<juce::Label*> items)
        {
            if (apply)
                for (auto* l : items)
                    if (l != nullptr)
                    {
                        l->setFont (juce::FontOptions (12.0f));
                        l->setColour (juce::Label::textColourId, theme::textDim);
                        l->setJustificationType (juce::Justification::bottomLeft);
                        l->setBorderSize ({ 0, 1, 0, 0 });
                    }
            const int n = (int) items.size();
            const int cw = (w - (n - 1) * 6) / n;
            int i = 0;
            for (auto* l : items)
            {
                if (l != nullptr && apply) l->setBounds (x + i * (cw + 6), y, cw, caption);
                ++i;
            }
            y += caption + 3;
        };
        auto line = [&] { lines.push_back (y + 2); y += 5 + gap; };

        if (apply) writeToggle.setBounds (x + 32, y, w - 32, 26);   // the hide button sits before it
        y += 26 + gap;
        captions ({ &stepLabel, &snapLabel, nullptr });
        cols ({ &stepBox, &snapBox, &rhythmButton }, row);
        captions ({ &techniqueLabel, &pickLabel });
        cols ({ &techniqueBox, &pickBox }, row);
        captions ({ &velLabel });
        cols ({ &velocity, &accentToggle }, 26);
        cols ({ &bendUpButton, &bendDownButton, &bendQuarterButton }, row);
        cols ({ &slideUpButton, &slideDownButton, &slidePickToggle }, row);
        cols ({ &letRingToggle, &palmMuteToggle }, 26);
        line();
        cols ({ &vibratoToggle, &vibShapeBox, &vibSyncBox }, row);
        cols ({ &vibDepth }, 24);
        cols ({ &vibRate }, 24);
        captions ({ &tremoloLabel });
        cols ({ &tremoloBox }, row);
        line();
        captions ({ &strumLabel });
        cols ({ &strumMs }, 24);
        cols ({ &chordButton, &directionBox, &nextStepButton }, row);
        line();
        captions ({ &barsLabel, nullptr });
        cols ({ &barsBox, &pickupBox }, row);
        captions ({ &timeLabel, nullptr });
        cols ({ &timeBox, &groupsBox }, row);
        captions ({ &barsFromLabel });
        cols ({ &barsFromBox }, row);
        captions ({ &rhythmVolumeLabel });
        cols ({ &rhythmVolume }, 24);
        captions ({ &keyLabel });
        cols ({ &keyBox }, row);
        line();
        cols ({ &curveToggle, &tonnetzToggle }, 26);

        if (apply) inspectorBox.lines = lines;
        return y - gap - area.getY();
    }

    int PhrasePanel::heightFor (int width)
    {
        // The transport bar, then the left column (edit row, tab view, curve, ideas, Tonnetz) beside the settings panel.
        const int transport = layoutTransport ({ 20, 0, width - 40, 1000 }, false) == 1 ? 60 : 112;
        const int leftWidth = width - 40 - 16 - inspectorWidthNow();
        const int editRows = layoutEditRow ({ 0, 0, leftWidth, 1000 }, false);
        const int left = editRows * 34 + kSectionsHeight + tabViewHeight() + 22 + (curveToggle.getToggleState() ? kCurveHeight + 10 : 0)
                       + kIdeasHeight + (tonnetzToggle.getToggleState() ? 10 + kTonnetzHeight : 0);
        const int right = layoutInspector ({ 0, 0, kInspectorWidth - 28, 1000 }, false) + 28;
        return transport + 14 + std::max (left, right) + 16;
    }

    void PhrasePanel::resized()
    {
        auto r = getLocalBounds();
        vibratoLabel.setVisible (false);   // the Vibrato switch names its group in the settings panel
        showWriteState();
        tapKeysLabel.setVisible (false);   // the key box next to Tap rhythm has the same tooltip

        const int transportRows = layoutTransport ({ 20, 0, r.getWidth() - 40, 1000 }, false);
        commandArea = r.removeFromTop (transportRows == 1 ? 60 : 112);
        layoutTransport (commandArea.reduced (20, 6), true);

        r = r.withTrimmedTop (14).reduced (20, 0).withTrimmedBottom (16);
        const int inspectorH = layoutInspector ({ 0, 0, kInspectorWidth - 28, 1000 }, false) + 28;
        inspectorArea = r.removeFromRight (inspectorWidthNow()).withHeight (inspectorH);
        inspectorBox.setBounds (inspectorArea);
        inspectorInner.setBounds (0, 0, kInspectorWidth, inspectorH);
        inspectorInner.setVisible (inspectorPos < 1.0f);
        layoutInspector ({ 14, 14, kInspectorWidth - 28, inspectorH - 28 }, true);
        collapseButton.setBounds (4, 11, 32, 32);   // room for the symbol while it turns
        collapseButton.getProperties().set ("turn", inspectorPos);   // the symbol turns 90 degrees with the slide
        collapseButton.repaint();
        r.removeFromRight (16);

        // The left column: the edit row, then the tab view (it takes the height the rest does not need).
        const int editRows = layoutEditRow ({ 0, 0, r.getWidth(), 1000 }, false);
        layoutEditRow (r.removeFromTop (editRows * 34 - 6), true);
        r.removeFromTop (6);
        sections.setBounds (r.removeFromTop (kSectionsHeight));
        tabViewport.setBounds (r.removeFromTop (tabViewHeight()));
        statusLabel.setBounds (r.removeFromTop (22).withTrimmedTop (4));

        curve.setVisible (curveToggle.getToggleState());
        if (curveToggle.getToggleState())
        {
            r.removeFromTop (10);
            curve.setBounds (r.removeFromTop (kCurveHeight));
        }

        auto e = r.removeFromTop (kIdeasHeight);
        auto buttons = e.removeFromLeft (330).withTrimmedTop (18);
        auto top = buttons.removeFromTop (24);
        recommendButton.setBounds (top.removeFromLeft (100));
        top.removeFromLeft (4);
        shuffleButton.setBounds (top.removeFromLeft (76));
        top.removeFromLeft (4);
        chordStepBox.setBounds (top);
        buttons.removeFromTop (4);
        auto bottom = buttons.removeFromTop (24);
        spiceLabel.setBounds (bottom.removeFromLeft (40));
        spice.setBounds (bottom.removeFromLeft (110));
        bottom.removeFromLeft (4);
        prevShapeButton.setBounds (bottom.removeFromLeft (24));
        bottom.removeFromLeft (2);
        nextShapeButton.setBounds (bottom.removeFromLeft (24));

        tonnetz.setVisible (tonnetzToggle.getToggleState());
        if (tonnetzToggle.getToggleState())
        {
            r.removeFromTop (10);
            tonnetz.setBounds (r.removeFromTop (kTonnetzHeight));
        }

        e.removeFromLeft (4);
        ideaStrip.setBounds (e);

        if (inspectorMoving) placeTab();   // while the settings slide: only the tab view's width changes (smooth)
        else refresh();
        if (restoreViewX >= 0 && tabViewport.getWidth() > 0)
        {
            tabViewport.setViewPosition (restoreViewX, 0);
            restoreViewX = -1;
        }
    }

    // -----------------------------------------------------------------------
    // Curve strip
    // -----------------------------------------------------------------------
    namespace
    {
        const char* const kShapeNames[] { "Smooth (slow start and end)", "Straight", "Slow start", "Fast start" };
        const juce::Colour kVibratoColour { 0xffff7ab8 };   // pink: the vibrato's width curve and its points
    }

    NoteEvent* CurveStrip::note() const
    {
        const int i = owner.tab.selected;
        return i >= 0 && i < (int) owner.proc.phrase.notes.size() ? &owner.proc.phrase.notes[(size_t) i] : nullptr;
    }

    juce::Rectangle<float> CurveStrip::plot() const
    {
        return getLocalBounds().toFloat().withTrimmedLeft (46.0f).withTrimmedRight (14.0f).withTrimmedTop (24.0f).withTrimmedBottom (16.0f);
    }

    CurveStrip::Range CurveStrip::range (const NoteEvent& n) const
    {
        if (dragging != -1) return dragRange;
        double low = 0.0, high = 0.0;
        for (int k = 0; k <= 200; ++k)
        {
            const double pos = k / 200.0, st = bendSlideAt (n, pos, n.length), w = vibratoWidthAt (n, pos);
            // The vibrato's reach too: its width curve lies above (Up), below (Down) or both (Around).
            const double up = n.vibratoShape == 1 ? 0.5 * w : n.vibratoShape == 2 ? 0.0 : w;
            const double down = n.vibratoShape == 1 ? 0.5 * w : n.vibratoShape == 2 ? w : 0.0;
            low = std::min (low, st - down);
            high = std::max (high, st + up);
        }
        for (const auto& b : n.bend) { low = std::min (low, b.semitones); high = std::max (high, b.semitones); }
        // Room past the curve, so a point can go further without the strip changing its scale: 2 half steps above the
        // highest pitch (at 4, +5 and +6 show too), 1 below the note or 2 below a lower pitch.
        low = std::floor (low) - (low < 0.0 ? 2.0 : 1.0);
        high = std::ceil (high) + 2.0;
        if (high - low < 4.0) high = low + 4.0;
        return { low, high };
    }

    float CurveStrip::xOf (double pos) const
    {
        const auto r = plot();
        return r.getX() + (float) pos * r.getWidth();
    }

    float CurveStrip::yOf (double semitones, const Range& rg) const
    {
        const auto r = plot();
        return r.getBottom() - (float) ((semitones - rg.low) / (rg.high - rg.low)) * r.getHeight();
    }

    double CurveStrip::posAt (float x, const NoteEvent& n, bool fine) const
    {
        const auto r = plot();
        const double pos = juce::jlimit (0.0, 1.0, (double) (x - r.getX()) / std::max (1.0f, r.getWidth()));
        if (fine) return pos;
        const double grid = n.length >= 1.0 ? 1.0 / 16.0 : 1.0 / 32.0;   // beats: 64ths of a whole note, or finer for short notes
        const double beats = std::round (pos * n.length / grid) * grid;
        return juce::jlimit (0.0, 1.0, beats / std::max (1.0e-6, n.length));
    }

    double CurveStrip::semitonesAt (float y, const Range& rg, bool fine) const
    {
        const auto r = plot();
        const double st = rg.low + (double) (r.getBottom() - y) / std::max (1.0f, r.getHeight()) * (rg.high - rg.low);
        return fine ? std::round (st * 100.0) / 100.0 : std::round (st * 4.0) / 4.0;
    }

    juce::Rectangle<float> CurveStrip::pageTab (bool vibrato) const
    {
        const float right = (float) getWidth() - 14.0f;
        return vibrato ? juce::Rectangle<float> (right - 70.0f, 3.0f, 70.0f, 18.0f) : juce::Rectangle<float> (right - 70.0f - 4.0f - 56.0f, 3.0f, 56.0f, 18.0f);
    }

    double CurveStrip::secondsPerBeat (const NoteEvent& n) const
    {
        return 60.0 / std::max (1.0, owner.proc.playBpmAt (n.start));
    }

    double CurveStrip::pitchAt (const NoteEvent& n, double pos) const
    {
        return bendSlideAt (n, pos, n.length) + vibratoAt (n, pos, secondsPerBeat (n));
    }

    float CurveStrip::widthY (const NoteEvent& n, double pos, double width, bool lower, const Range& rg) const
    {
        const double base = bendSlideAt (n, pos, n.length);
        const double st = n.vibratoShape == 1 ? base + (lower ? -0.5 : 0.5) * width : n.vibratoShape == 2 ? base - width : base + width;
        return yOf (st, rg);
    }

    double CurveStrip::widthAt (const NoteEvent& n, double pos, float y, const Range& rg, bool fine) const
    {
        const auto r = plot();
        const double st = rg.low + (double) (r.getBottom() - y) / std::max (1.0f, r.getHeight()) * (rg.high - rg.low);
        const double base = bendSlideAt (n, pos, n.length);
        const double w = n.vibratoShape == 1 ? 2.0 * std::abs (st - base) : n.vibratoShape == 2 ? base - st : st - base;
        return juce::jlimit (0.0, 6.0, fine ? std::round (w * 100.0) / 100.0 : std::round (w * 4.0) / 4.0);
    }

    void CurveStrip::makeVibratoCurve (NoteEvent& n)
    {
        // From what it does now: nothing until the delay, then up to the Width over a quarter of the rest, then held.
        if (! n.vibrato) { n.vibrato = true; n.vibratoCurve.clear(); }
        if (! n.vibratoCurve.empty()) return;
        const double d = juce::jlimit (0.0, 0.9, n.vibratoDelay), w = juce::jlimit (0.1, 6.0, n.vibratoDepth);
        n.vibratoCurve = { { 0.0, 0.0, 1 } };
        if (d > 0.0) n.vibratoCurve.push_back ({ d, 0.0, 1 });
        n.vibratoCurve.push_back ({ d + 0.25 * (1.0 - d), w, 1 });
        n.vibratoCurve.push_back ({ 1.0, w, 1 });
        if (n.vibratoCycles == 0) n.vibratoCycles = 3;   // the owner's default: 3 waves over the note
    }

    int CurveStrip::hitAt (juce::Point<float> p) const
    {
        const auto* n = note();
        if (n == nullptr) return -1;
        const auto rg = range (*n);
        if (vibratoPage)
        {
            for (int k = (int) n->vibratoCurve.size() - 1; k >= 0; --k)
            {
                const auto& b = n->vibratoCurve[(size_t) k];
                for (bool lower : { false, true })
                    if ((! lower || n->vibratoShape == 1) && p.getDistanceFrom ({ xOf (b.position), widthY (*n, b.position, b.semitones, lower, rg) }) < 9.0f)
                        return k;
            }
            return -1;
        }
        for (int k = (int) n->bend.size() - 1; k >= 0; --k)
            if (p.getDistanceFrom ({ xOf (n->bend[(size_t) k].position), yOf (n->bend[(size_t) k].semitones, rg) }) < 9.0f) return k;
        if (n->slide != SlideType::None && p.y > plot().getBottom() - 18.0f)
        {
            const auto [from, to] = slideSpan (*n, n->length);
            const bool slideIn = n->slide == SlideType::SlideInBelow || n->slide == SlideType::SlideInAbove;
            if (std::abs (p.x - xOf (to)) < 8.0f) return -3;
            if (! slideIn && std::abs (p.x - xOf (from)) < 8.0f) return -2;
        }
        return -1;
    }

    juce::String CurveStrip::signature() const
    {
        juce::String now;
        if (const auto* n = note())
        {
            now << owner.tab.selected << ' ' << n->string << ' ' << n->fret << ' ' << n->start << ' ' << n->length << ' ' << (int) n->slide
                << ' ' << n->slideStart << ' ' << n->slideEnd << ' ' << n->slideInLength << ' ' << n->slideToFret << ' '
                << n->slideDistance << ' ' << n->slideShape;
            for (const auto& b : n->bend) now << ' ' << b.position << ' ' << b.semitones << ' ' << b.shape;
            now << " v " << (int) vibratoPage << ' ' << (int) n->vibrato << ' ' << n->vibratoDepth << ' ' << n->vibratoShape << ' '
                << n->vibratoWave << ' ' << n->vibratoCycles << ' ' << n->vibratoRateHz << ' ' << n->vibratoPerBeat;
            for (const auto& b : n->vibratoCurve) now << ' ' << b.position << ' ' << b.semitones << ' ' << b.shape;
        }
        return now;
    }

    double CurveStrip::playBeat() const
    {
        const double played = owner.proc.playheadBeat.load();
        if (played < 0.0) return -1.0;
        // The playhead of the last audio block plus the time since then (at most 0.2 s), at the tempo there.
        const double bpm = owner.proc.playBpmAt (played);
        const double ms = juce::jlimit (0.0, 200.0, juce::Time::getMillisecondCounterHiRes() - owner.proc.playheadMs.load());
        return played + ms / 60000.0 * bpm;
    }

    void CurveStrip::update()
    {
        // While playing, the playhead moves through the strip (and is cleared once when Play stops).
        const bool playing = owner.proc.playheadBeat.load() >= 0.0;
        if (signature() != shown || playing || wasPlaying) repaint();
        wasPlaying = playing;
    }

    void CurveStrip::paint (juce::Graphics& g)
    {
        g.setColour (theme::panel);
        g.fillRoundedRectangle (getLocalBounds().toFloat(), 6.0f);
        const auto* n = note();
        shown = {};
        g.setFont (juce::FontOptions (13.0f, juce::Font::bold));
        if (n == nullptr)
        {
            g.setColour (theme::textDim);
            g.drawText ("Curve: select a note to shape its bend or slide (double-click in here to add a bend point).",
                        getLocalBounds().reduced (12, 0), juce::Justification::centredLeft);
            return;
        }
        shown = signature();
        const auto r = plot();
        const auto rg = range (*n);

        // Title: which note, how long.
        g.setColour (theme::text);
        juce::String title ("Curve: string " + juce::String (n->string + 1) + ", fret " + juce::String (n->fret) + ", "
                            + juce::String (n->length, 3).trimCharactersAtEnd ("0").trimCharactersAtEnd (".") + " beats");
        if (n->slide != SlideType::None) title << "  |  " << juce::String (slideTypeName (n->slide)).toLowerCase();
        if (! n->bend.empty()) title << "  |  bend";
        if (n->vibrato)
        {
            title << "  |  vibrato: ";
            if (n->vibratoCycles > 0) title << n->vibratoCycles << (n->vibratoCycles == 1 ? " wave" : " waves");
            else if (n->vibratoPerBeat > 0.0) title << "in time";
            else title << juce::String (n->vibratoRateHz, 1) << " Hz";
            title << ", " << (n->vibratoWave == 1 ? "triangle" : n->vibratoWave == 2 ? "square" : "smooth")
                  << ", " << (n->vibratoShape == 1 ? "around" : n->vibratoShape == 2 ? "down" : "up")
                  << (n->vibratoCurve.empty() ? ", width " + juce::String (n->vibratoDepth, 2) : juce::String (", drawn width"));
        }
        g.drawText (title, juce::Rectangle<float> (12.0f, 3.0f, pageTab (false).getX() - 20.0f, 18.0f), juce::Justification::centredLeft);

        // The two pages: bend (and slide) points, or the vibrato's width curve.
        for (bool vib : { false, true })
        {
            const auto t = pageTab (vib);
            const bool on = vib == vibratoPage;
            g.setColour (on ? (vib ? kVibratoColour : theme::accent) : theme::panelLight);
            g.fillRoundedRectangle (t, 4.0f);
            g.setColour (on ? theme::onAccent : theme::textDim);
            g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
            g.drawText (vib ? "Vibrato" : "Bend", t, juce::Justification::centred);
        }

        // Pitch lines (half steps) and their names, the beat grid inside the note.
        g.setFont (juce::FontOptions (11.0f));
        const double step = rg.high - rg.low > 14.0 ? 2.0 : 1.0;
        for (double st = std::ceil (rg.low); st <= rg.high; st += step)
        {
            const float y = yOf (st, rg);
            g.setColour (st == 0.0 ? theme::textDim.withAlpha (0.6f) : theme::textDim.withAlpha (0.18f));
            g.drawHorizontalLine (juce::roundToInt (y), r.getX(), r.getRight());
            g.setColour (theme::textDim);
            g.drawText (st == 0.0 ? juce::String ("0") : (st > 0 ? "+" : "") + juce::String ((int) st),
                        juce::Rectangle<float> (4.0f, y - 7.0f, 38.0f, 14.0f), juce::Justification::centredRight);
        }
        const double grid = n->length >= 1.0 ? 0.25 : 1.0 / 32.0 * 4.0;
        const float gridPx = (float) (grid / std::max (1.0e-6, n->length)) * r.getWidth();
        if (gridPx >= 5.0f)
            for (double b = 0.0; b <= n->length + 1.0e-9; b += grid)
            {
                const double atBeat = n->start + b;
                const bool onBeat = std::abs (atBeat - std::round (atBeat)) < 1.0e-6;
                g.setColour (theme::textDim.withAlpha (onBeat ? 0.35f : 0.1f));
                g.drawVerticalLine (juce::roundToInt (xOf (b / n->length)), r.getY(), r.getBottom());
            }

        // The slide: its glide shaded, start and end marks at the bottom.
        if (n->slide != SlideType::None)
        {
            const auto [from, to] = slideSpan (*n, n->length);
            const auto slideColour = juce::Colour (0xff4fc3c8);
            g.setColour (slideColour.withAlpha (0.12f));
            g.fillRect (juce::Rectangle<float> (xOf (from), r.getY(), xOf (to) - xOf (from), r.getHeight()));
            const bool slideIn = n->slide == SlideType::SlideInBelow || n->slide == SlideType::SlideInAbove;
            for (int which : { -2, -3 })
            {
                if (which == -2 && slideIn) continue;
                const float x = xOf (which == -2 ? from : to);
                g.setColour (slideColour.withAlpha (hover == which || dragging == which ? 1.0f : 0.8f));
                g.drawVerticalLine (juce::roundToInt (x), r.getY(), r.getBottom());
                juce::Path mark;
                mark.addTriangle (x - 6.0f, r.getBottom() + 12.0f, x + 6.0f, r.getBottom() + 12.0f, x, r.getBottom() + 2.0f);
                g.fillPath (mark);
            }
        }

        // The vibrato's width curve (each wave touches it): a line above, below or both sides of the bend curve.
        if (n->vibrato)
            for (bool lower : { false, true })
            {
                if (lower && n->vibratoShape != 1) continue;
                juce::Path width;
                for (int k = 0; k <= 240; ++k)
                {
                    const double pos = k / 240.0;
                    const juce::Point<float> pt { xOf (pos), widthY (*n, pos, vibratoWidthAt (*n, pos), lower, rg) };
                    if (k == 0) width.startNewSubPath (pt);
                    else width.lineTo (pt);
                }
                g.setColour (kVibratoColour.withAlpha (vibratoPage ? 0.9f : 0.4f));
                if (vibratoPage) g.strokePath (width, juce::PathStrokeType (1.6f));
                else
                {
                    juce::Path dashed;
                    const float dashes[] { 5.0f, 4.0f };
                    juce::PathStrokeType (1.2f).createDashedStroke (dashed, width, dashes, 2);
                    g.fillPath (dashed);
                }
            }

        // The curve, as it sounds: bends, slides and the vibrato (fine enough to show every wave).
        juce::Path path;
        const int samples = std::max (240, (int) plot().getWidth());
        for (int k = 0; k <= samples; ++k)
        {
            const double pos = k / (double) samples;
            const juce::Point<float> pt { xOf (pos), yOf (pitchAt (*n, pos), rg) };
            if (k == 0) path.startNewSubPath (pt);
            else path.lineTo (pt);
        }
        g.setColour (theme::accent.withAlpha (vibratoPage ? 0.7f : 1.0f));
        g.strokePath (path, juce::PathStrokeType (vibratoPage ? 1.6f : 2.2f));

        // The playhead while Play passes through the note: a line, and a dot on the curve at the pitch sounding now.
        if (const double play = playBeat(); play >= n->start && play < n->start + n->length)
        {
            const double pos = (play - n->start) / n->length;
            const float x = xOf (pos);
            g.setColour (theme::sounding);
            g.fillRect (x - 1.0f, r.getY(), 2.0f, r.getHeight());
            g.fillEllipse (juce::Rectangle<float> (9.0f, 9.0f).withCentre ({ x, yOf (pitchAt (*n, pos), rg) }));
        }

        // The Vibrato page: the width curve's points (an Around vibrato: on both lines), and the width while dragging.
        if (vibratoPage)
        {
            for (int k = 0; k < (int) n->vibratoCurve.size(); ++k)
                for (bool lower : { false, true })
                {
                    if (lower && n->vibratoShape != 1) continue;
                    const auto& b = n->vibratoCurve[(size_t) k];
                    const float size = hover == k || dragging == k ? 13.0f : 10.0f;
                    const auto dot = juce::Rectangle<float> (size, size).withCentre ({ xOf (b.position), widthY (*n, b.position, b.semitones, lower, rg) });
                    g.setColour (kVibratoColour);
                    g.fillEllipse (dot);
                    g.setColour (theme::background);
                    g.drawEllipse (dot, 1.5f);
                }
            if (dragging >= 0 && dragging < (int) n->vibratoCurve.size())
            {
                const auto& b = n->vibratoCurve[(size_t) dragging];
                g.setColour (theme::text);
                g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
                g.drawText ("width " + juce::String (b.semitones, 2) + " at beat " + juce::String (b.position * n->length, 3),
                            juce::Rectangle<float> (xOf (b.position) + 10.0f, widthY (*n, b.position, b.semitones, false, rg) - 20.0f, 170.0f, 16.0f),
                            juce::Justification::centredLeft);
            }
            if (! n->vibrato || n->vibratoCurve.empty())
            {
                g.setColour (theme::textDim);
                g.setFont (juce::FontOptions (12.0f));
                g.drawText (n->vibrato ? "Double-click to draw this vibrato's width (it starts as 3 waves)."
                                       : "No vibrato on this note: double-click to add one and draw its width.",
                            r.reduced (8.0f, 4.0f), juce::Justification::topLeft);
            }
            return;   // bend points belong to the Bend page
        }

        // Bend points.
        for (int k = 0; k < (int) n->bend.size(); ++k)
        {
            const auto& b = n->bend[(size_t) k];
            const float size = hover == k || dragging == k ? 13.0f : 10.0f;
            const auto dot = juce::Rectangle<float> (size, size).withCentre ({ xOf (b.position), yOf (b.semitones, rg) });
            g.setColour (theme::accent);
            g.fillEllipse (dot);
            g.setColour (theme::background);
            g.drawEllipse (dot, 1.5f);
        }
        if (dragging >= 0 && dragging < (int) n->bend.size())
        {
            const auto& b = n->bend[(size_t) dragging];
            g.setColour (theme::text);
            g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
            g.drawText ((b.semitones > 0 ? "+" : "") + juce::String (b.semitones, 2) + " at beat " + juce::String (b.position * n->length, 3),
                        juce::Rectangle<float> (xOf (b.position) + 10.0f, yOf (b.semitones, rg) - 20.0f, 170.0f, 16.0f),
                        juce::Justification::centredLeft);
        }
    }

    void CurveStrip::edited (bool final)
    {
        if (final)
        {
            const auto* n = note();
            const NoteEvent copy = n != nullptr ? *n : NoteEvent();
            owner.commit();
            if (n != nullptr) owner.selectMatching ({ copy });
        }
        else
        {
            owner.proc.phraseChanged();
            owner.tab.repaint();
        }
        repaint();
    }

    void CurveStrip::mouseDown (const juce::MouseEvent& e)
    {
        for (bool vib : { false, true })
            if (pageTab (vib).contains (e.position))
            {
                vibratoPage = vib;
                hover = -1;
                repaint();
                return;
            }
        auto* n = note();
        if (n == nullptr) return;
        const int hit = hitAt (e.position);
        if (e.mods.isPopupMenu())
        {
            if (vibratoPage) vibratoMenu (hit);
            else shapeMenu (hit);
            return;
        }
        dragging = hit;
        dragRange = range (*n);
        undoPushed = false;
    }

    void CurveStrip::mouseDrag (const juce::MouseEvent& e)
    {
        auto* n = note();
        if (n == nullptr || dragging == -1) return;
        if (! undoPushed)
        {
            owner.pushUndo();
            undoPushed = true;
        }
        const bool fine = e.mods.isShiftDown();
        // A point stays inside the strip while dragged (the scale is fixed meanwhile); after the drag the strip makes room past it.
        const juce::Point<float> at { e.position.x, juce::jlimit (plot().getY(), plot().getBottom(), e.position.y) };
        if (vibratoPage)
        {
            if (dragging >= 0 && dragging < (int) n->vibratoCurve.size())
            {
                auto& c = n->vibratoCurve;
                const double lowPos = dragging > 0 ? c[(size_t) dragging - 1].position + 0.001 : 0.0;
                const double highPos = dragging + 1 < (int) c.size() ? c[(size_t) dragging + 1].position - 0.001 : 1.0;
                auto& b = c[(size_t) dragging];
                b.position = juce::jlimit (lowPos, highPos, posAt (e.position.x, *n, fine));
                b.semitones = widthAt (*n, b.position, at.y, dragRange, fine);
            }
        }
        else if (dragging >= 0 && dragging < (int) n->bend.size())
        {
            const double lowPos = dragging > 0 ? n->bend[(size_t) dragging - 1].position + 0.001 : 0.0;
            const double highPos = dragging + 1 < (int) n->bend.size() ? n->bend[(size_t) dragging + 1].position - 0.001 : 1.0;
            auto& b = n->bend[(size_t) dragging];
            b.position = juce::jlimit (lowPos, highPos, posAt (e.position.x, *n, fine));
            b.semitones = juce::jlimit (-12.0, 12.0, semitonesAt (at.y, dragRange, fine));
        }
        else if (dragging == -2 || dragging == -3)
        {
            const double pos = posAt (e.position.x, *n, fine);
            const auto [from, to] = slideSpan (*n, n->length);
            if (n->slide == SlideType::SlideInBelow || n->slide == SlideType::SlideInAbove)
                n->slideInLength = juce::jlimit (0.02, 1.0, pos);
            else if (dragging == -2)
            {
                n->slideStart = juce::jlimit (0.0, to - 0.02, pos);
                n->slideEnd = to;   // the end stays where it is
            }
            else
                n->slideEnd = juce::jlimit (from + 0.02, 1.0, pos);
        }
        edited (false);
    }

    void CurveStrip::mouseUp (const juce::MouseEvent&)
    {
        const bool changed = undoPushed;
        dragging = -1;
        undoPushed = false;
        if (changed) edited (true);
        else repaint();
    }

    void CurveStrip::mouseDoubleClick (const juce::MouseEvent& e)
    {
        auto* n = note();
        if (n == nullptr || hitAt (e.position) != -1 || pageTab (false).contains (e.position) || pageTab (true).contains (e.position)) return;
        const bool fine = e.mods.isShiftDown();
        const auto rg = range (*n);
        if (vibratoPage)
        {
            // A point on the width curve (a note without one gets it first, from what its vibrato does now).
            owner.pushUndo();
            makeVibratoCurve (*n);
            const double pos = posAt (e.position.x, *n, fine);
            BendPoint p { pos, widthAt (*n, pos, e.position.y, rg, fine), 0 };
            auto& c = n->vibratoCurve;
            if (auto same = std::find_if (c.begin(), c.end(), [&p] (const BendPoint& b) { return std::abs (b.position - p.position) < 1.0e-6; });
                same != c.end())
                same->semitones = p.semitones;
            else
                c.insert (std::find_if (c.begin(), c.end(), [&p] (const BendPoint& b) { return b.position > p.position; }), p);
            edited (true);
            return;
        }
        BendPoint p { posAt (e.position.x, *n, fine), juce::jlimit (-12.0, 12.0, semitonesAt (e.position.y, rg, fine)), 0 };
        owner.pushUndo();
        if (n->bend.empty())
        {
            if (p.position <= 0.0) p.position = 0.25;
            n->bend = { { 0.0, 0.0, 0 }, p };   // a bend from the note up (or down) to here
        }
        else
        {
            auto at = std::find_if (n->bend.begin(), n->bend.end(), [&p] (const BendPoint& b) { return b.position > p.position; });
            n->bend.insert (at, p);
        }
        edited (true);
    }

    void CurveStrip::mouseMove (const juce::MouseEvent& e)
    {
        const int now = hitAt (e.position);
        setMouseCursor (now >= 0 ? juce::MouseCursor::DraggingHandCursor
                                 : now < -1 ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::NormalCursor);
        if (now != hover)
        {
            hover = now;
            repaint();
        }
    }

    void CurveStrip::mouseExit (const juce::MouseEvent&)
    {
        hover = -1;
        repaint();
    }

    void CurveStrip::shapeMenu (int point)
    {
        auto* n = note();
        if (n == nullptr) return;
        juce::PopupMenu menu;
        if (point >= 0)
        {
            menu.addItem (1, n->bend.size() > 2 ? "Remove this point" : "Remove the bend");
            if (point > 0)
            {
                menu.addSectionHeader ("The move into this point");
                for (int s = 0; s < 4; ++s) menu.addItem (10 + s, kShapeNames[s], true, n->bend[(size_t) point].shape == s);
            }
        }
        else
        {
            if (n->slide != SlideType::None)
            {
                menu.addSectionHeader ("Slide");
                for (int s = 0; s < 4; ++s) menu.addItem (20 + s, kShapeNames[s], true, n->slideShape == s);
                menu.addItem (30, "Usual start and end");
            }
            if (! n->bend.empty()) menu.addItem (2, "Remove the bend");
            if (menu.getNumItems() == 0) return;
        }
        juce::Component::SafePointer<CurveStrip> safe (this);
        const int selected = owner.tab.selected;
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea ({ juce::Desktop::getMousePosition(), juce::Desktop::getMousePosition() }),
                            [safe, point, selected] (int id)
        {
            if (safe == nullptr || id == 0 || safe->owner.tab.selected != selected) return;
            auto* m = safe->note();
            if (m == nullptr) return;
            safe->owner.pushUndo();
            if (id == 1 && m->bend.size() > 2) m->bend.erase (m->bend.begin() + point);
            else if (id == 1 || id == 2) m->bend.clear();
            else if (id >= 10 && id < 14 && point > 0 && point < (int) m->bend.size()) m->bend[(size_t) point].shape = id - 10;
            else if (id >= 20 && id < 24) m->slideShape = id - 20;
            else if (id == 30)
            {
                m->slideEnd = 0.0;
                m->slideShape = 1;
            }
            safe->edited (true);
        });
    }

    void CurveStrip::vibratoMenu (int point)
    {
        auto* n = note();
        if (n == nullptr) return;
        juce::PopupMenu menu;
        if (point >= 0)
        {
            menu.addItem (1, n->vibratoCurve.size() > 2 ? "Remove this point" : "Remove the drawn width (back to the Width setting)");
            if (point > 0)
            {
                menu.addSectionHeader ("The move into this point");
                for (int s = 0; s < 4; ++s) menu.addItem (10 + s, kShapeNames[s], true, n->vibratoCurve[(size_t) point].shape == s);
            }
        }
        menu.addSectionHeader ("Waves over the note");
        for (int w : { 1, 2, 3, 4, 5, 6, 8, 10, 12, 16 })
            menu.addItem (100 + w, juce::String (w) + (w == 1 ? " wave" : " waves"), true, n->vibrato && n->vibratoCycles == w);
        menu.addItem (99, "By the speed setting (Hz or in time)", true, n->vibrato && n->vibratoCycles == 0);
        menu.addSectionHeader ("Wave");
        for (int w = 0; w < 3; ++w)
            menu.addItem (200 + w, w == 0 ? "Smooth (sine)" : w == 1 ? "Triangle (straight up and down)" : "Square (quick jumps, like a trill)",
                          true, n->vibrato && n->vibratoWave == w);
        menu.addSectionHeader ("Where it sits");
        for (int s = 0; s < 3; ++s)
            menu.addItem (300 + s, s == 0 ? "Up: from the note up to the curve" : s == 1 ? "Around: as far above the note as below"
                                                                                       : "Down: from the note down to the curve",
                          true, n->vibrato && n->vibratoShape == s);
        menu.addSeparator();
        if (! n->vibratoCurve.empty() && point < 0) menu.addItem (2, "Remove the drawn width (back to the Width setting)");
        if (n->vibrato) menu.addItem (3, "No vibrato on this note");
        juce::Component::SafePointer<CurveStrip> safe (this);
        const int selected = owner.tab.selected;
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea ({ juce::Desktop::getMousePosition(), juce::Desktop::getMousePosition() }),
                            [safe, point, selected] (int id)
        {
            if (safe == nullptr || id == 0 || safe->owner.tab.selected != selected) return;
            auto* m = safe->note();
            if (m == nullptr) return;
            safe->owner.pushUndo();
            auto& c = m->vibratoCurve;
            if (id == 1 && c.size() > 2 && point >= 0 && point < (int) c.size()) c.erase (c.begin() + point);
            else if (id == 1 || id == 2) c.clear();
            else if (id == 3) { m->vibrato = false; c.clear(); }
            else if (id >= 10 && id < 14 && point > 0 && point < (int) c.size()) c[(size_t) point].shape = id - 10;
            else
            {
                m->vibrato = true;
                if (id == 99) m->vibratoCycles = 0;
                else if (id > 100 && id <= 116) m->vibratoCycles = id - 100;
                else if (id >= 200 && id < 203) m->vibratoWave = id - 200;
                else if (id >= 300 && id < 303) m->vibratoShape = id - 300;
            }
            safe->edited (true);
        });
    }

    juce::String CurveStrip::getTooltip()
    {
        const auto* n = note();
        for (bool vib : { false, true })
            if (pageTab (vib).contains (getMouseXYRelative().toFloat()))
                return vib ? "Vibrato page\nDraw the vibrato's width over the note: every wave reaches the pink curve. "
                             "Right-click for the count of waves (3 by default), the wave (smooth, triangle, square) and where it "
                             "sits (up, around, down)."
                           : "Bend page\nBend points and the slide's start and end.";
        if (vibratoPage)
        {
            if (hover >= 0)
                return "Vibrato width point\nDrag: left / right = when, up / down = how wide (snaps to quarter steps; Shift = fine). "
                       "Right-click: remove it, the move into it, and the vibrato's waves, wave and place.";
            return "Vibrato\nThe pink curve is the vibrato's width over the note; every wave touches it (Up: above the note, "
                   "Down: below, Around: half of it each way). Double-click to add a point (the first one also turns vibrato "
                   "on and starts it as 3 waves). Drag the points. Right-click: waves over the note, the wave (smooth, "
                   "triangle, square), where it sits, or remove the drawn width.";
        }
        const juce::String how ("Curve\nThe selected note's pitch over its length (0 = its own pitch, +2 = a whole step up). ");
        if (n == nullptr) return how + "Select a note in the tab first.";
        if (hover >= 0)
            return "Bend point\nDrag: left / right = when, up / down = how far (snaps to the beat grid and quarter steps; Shift = fine). "
                   "Right-click: remove it, or how the move into it goes (smooth, straight, slow start, fast start).";
        if (hover < -1)
            return juce::String ("Slide ") + (hover == -2 ? "start" : "end") + "\nDrag left / right: where the glide "
                   + (hover == -2 ? "starts" : "ends") + ". Right-click: the slide's shape (straight, smooth, slow or fast start).";
        return how + "Double-click to add a bend point (on a note without a bend: a bend from its start up to there). "
                     "Drag the points; right-click for shapes. A slide shows its glide shaded, with marks at the bottom to drag.";
    }
}
