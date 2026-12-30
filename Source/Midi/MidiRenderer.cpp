#include "Midi/MidiRenderer.h"

#include <cmath>

namespace gl
{
    namespace
    {
        constexpr double kPi = 3.14159265358979323846;

        enum Order { OffOrder = 0, ControlOrder = 1, OnOrder = 2 };

        MidiEvent msg (double beat, int order, int status, int d1, int d2, int size = 3)
        {
            MidiEvent e;
            e.beat = beat;
            e.order = order;
            e.data[0] = (uint8_t) status;
            e.data[1] = (uint8_t) std::clamp (d1, 0, 127);
            e.data[2] = (uint8_t) std::clamp (d2, 0, 127);
            e.size = size;
            return e;
        }

        MidiEvent noteOn  (double b, int ch, int note, int vel) { return msg (b, OnOrder,  0x90 | (ch - 1), note, std::max (1, vel)); }
        MidiEvent noteOff (double b, int ch, int note)          { return msg (b, OffOrder, 0x80 | (ch - 1), note, 0); }
        MidiEvent cc      (double b, int ch, int num, int val)  { return msg (b, ControlOrder, 0xB0 | (ch - 1), num, val); }

        MidiEvent bendMsg (double b, int ch, int value)
        {
            return msg (b, ControlOrder, 0xE0 | (ch - 1), value & 0x7F, (value >> 7) & 0x7F);
        }

        // Registered parameter (RPN) message: 4 CCs.
        void rpn (std::vector<MidiEvent>& out, int ch, int paramMsb, int paramLsb, int valueMsb, int valueLsb)
        {
            out.push_back (cc (0, ch, 101, paramMsb));
            out.push_back (cc (0, ch, 100, paramLsb));
            out.push_back (cc (0, ch, 6,   valueMsb));
            out.push_back (cc (0, ch, 38,  valueLsb));
            out.push_back (cc (0, ch, 101, 127)); // "null" RPN so later data entry does nothing
            out.push_back (cc (0, ch, 100, 127));
        }

        // The bend curve at position 0..1: each part shaped as its end point says (smooth by default).
        double bendAt (const std::vector<BendPoint>& pts, double pos)
        {
            if (pts.empty())             return 0.0;
            if (pos <= pts.front().position) return pts.front().semitones;
            for (size_t i = 1; i < pts.size(); ++i)
            {
                if (pos <= pts[i].position)
                {
                    const auto& a = pts[i - 1];
                    const auto& b = pts[i];
                    const double span = b.position - a.position;
                    double t = span <= 0 ? 1.0 : (pos - a.position) / span;
                    return a.semitones + (b.semitones - a.semitones) * curveAt (b.shape, t);
                }
            }
            return pts.back().semitones;
        }

        bool isLegato (Technique t)
        {
            return t == Technique::HammerOn || t == Technique::PullOff || t == Technique::Tap;
        }

        bool hasMovingPitch (const NoteEvent& n)
        {
            return ! n.bend.empty() || n.slide != SlideType::None || n.vibrato;
        }

        // Pitch offset (semitones) at "pos" (0..1) of the note. secondsPerBeat = the tempo (vibrato speed in Hz).
        double pitchOffset (const NoteEvent& n, double pos, double secondsPerBeat, double lengthBeats)
        {
            return bendSlideAt (n, pos, lengthBeats) + vibratoAt (n, pos, secondsPerBeat);
        }
    }

    double vibratoWidthAt (const NoteEvent& n, double pos)
    {
        if (! n.vibrato) return 0.0;
        if (! n.vibratoCurve.empty()) return std::max (0.0, bendAt (n.vibratoCurve, pos));
        if (pos <= n.vibratoDelay) return 0.0;
        const double vibPos = (pos - n.vibratoDelay) / std::max (0.001, 1.0 - n.vibratoDelay);
        return n.vibratoDepth * std::min (1.0, vibPos * 4.0);   // fades in over its first quarter
    }

    double vibratoAt (const NoteEvent& n, double pos, double secondsPerBeat)
    {
        // A drawn curve covers the whole note (its width says where it shakes); else the waves start after the delay.
        const double from = n.vibratoCurve.empty() ? n.vibratoDelay : 0.0;
        if (! n.vibrato || pos <= from) return 0.0;
        const double span = std::max (0.001, 1.0 - from);
        const double vibPos = std::min (1.0, (pos - from) / span);
        // Whole waves to the end of the note, so it always ends on the note's own pitch: a count of waves, or by the
        // speed (which then moves a little to fit, at most half a wave over the note).
        const double vibBeats = span * n.length;
        const double waves = n.vibratoCycles > 0 ? (double) n.vibratoCycles
                           : n.vibratoPerBeat > 0.0 ? n.vibratoPerBeat * vibBeats : n.vibratoRateHz * vibBeats * secondsPerBeat;
        const double whole = std::max (1.0, std::round (waves));
        const double u = whole * vibPos - std::floor (whole * vibPos);   // where in its wave, 0..1
        // Up / Down: from the note (0) to the width (1) and back; Around: from +1/2 to -1/2 of it and back.
        const bool around = n.vibratoShape == 1;
        double w = 0.0;
        if (n.vibratoWave == 1)        // triangle: straight up and down
            w = around ? (u < 0.25 ? 2.0 * u : u < 0.75 ? 1.0 - 2.0 * u : 2.0 * u - 2.0) : 1.0 - std::abs (2.0 * u - 1.0);
        else if (n.vibratoWave == 2)   // square: quick jumps between the two pitches, held in between
            w = around ? 0.5 * std::clamp (8.0 * std::sin (2.0 * kPi * u), -1.0, 1.0)
                       : std::clamp (0.5 - 3.0 * std::cos (2.0 * kPi * u), 0.0, 1.0);
        else                           // smooth (sine)
            w = around ? 0.5 * std::sin (2.0 * kPi * u) : 0.5 * (1.0 - std::cos (2.0 * kPi * u));
        double width = vibratoWidthAt (n, pos);
        // Around with the Width setting crosses the note at full speed, so it gets smaller over its last half wave and
        // settles there (a drawn curve decides that itself).
        if (around && n.vibratoCurve.empty()) width *= std::min (1.0, (1.0 - vibPos) * whole * 2.0);
        return (n.vibratoShape == 2 ? -1.0 : 1.0) * width * w;
    }

    std::pair<double, double> slideSpan (const NoteEvent& n, double lengthBeats)
    {
        switch (n.slide)
        {
            case SlideType::SlideTo:   // the usual: up to the end of the note
            case SlideType::SlideOutDown:
            case SlideType::SlideOutUp:
                return { n.slideStart, n.slideEnd > n.slideStart ? n.slideEnd : 1.0 };
            case SlideType::SlideInBelow:
            case SlideType::SlideInAbove:   // set by the Slide buttons, else about half a beat at most
                return { 0.0, n.slideInLength > 0.0 ? n.slideInLength : std::min (0.25, 0.5 / std::max (0.25, lengthBeats)) };
            case SlideType::None:
                break;
        }
        return { 0.0, 0.0 };
    }

    double bendSlideAt (const NoteEvent& n, double pos, double lengthBeats)
    {
        double st = bendAt (n.bend, pos);
        if (n.slide == SlideType::None) return st;
        const auto [from, to] = slideSpan (n, lengthBeats);
        const double t = curveAt (n.slideShape, (pos - from) / std::max (0.001, to - from));   // 0 before, 1 after
        switch (n.slide)
        {
            case SlideType::SlideTo:      st += (n.slideToFret - n.fret) * t; break;
            case SlideType::SlideInBelow: st -= n.slideDistance * (1.0 - t); break;
            case SlideType::SlideInAbove: st += n.slideDistance * (1.0 - t); break;
            case SlideType::SlideOutDown: st -= n.slideDistance * t; break;
            case SlideType::SlideOutUp:   st += n.slideDistance * t; break;
            case SlideType::None:         break;
        }
        return st;
    }

    int pitchBendValue (double semitones, int bendRange)
    {
        const double range = std::max (1, bendRange);
        const int v = (int) std::lround (8192.0 + semitones / range * 8192.0);
        return std::clamp (v, 0, 16383);
    }

    std::vector<MidiEvent> setupMessages (const MidiSettings& s, int numStrings)
    {
        std::vector<MidiEvent> out;

        // MPE Configuration Message: RPN 6 on the master channel (1). Value = number of member channels.
        if (s.sendMpeConfig)
            rpn (out, 1, 0, 6, std::clamp (numStrings, 1, 15), 0);

        // Pitch bend sensitivity (RPN 0) on every string channel.
        for (int str = 0; str < numStrings; ++str)
        {
            const int ch = s.channelForString (str);
            rpn (out, ch, 0, 0, std::clamp (s.bendRange, 1, 96), 0);
            out.push_back (bendMsg (0, ch, 8192));
        }
        return out;
    }

    std::vector<MidiEvent> renderPhrase (const Phrase& written, const Instrument& inst, const MidiSettings& s, double bpm)
    {
        // A strummed chord's notes are written together; each sounds its strum delay later (and ends at the same place).
        Phrase phrase = written;
        for (auto& n : phrase.notes)
            if (n.strumDelay > 0.0)
            {
                n.start += n.strumDelay;
                n.length = std::max (0.01, n.length - n.strumDelay);
            }

        std::vector<MidiEvent> out;
        bpm = std::max (1.0, bpm);
        const double loopEnd = phrase.lengthBeats;

        for (int str = 0; str < inst.numStrings(); ++str)
        {
            const int ch = s.channelForString (str);

            std::vector<const NoteEvent*> notes;
            for (const auto& n : phrase.notes)
                if (n.string == str && n.start < loopEnd)
                    notes.push_back (&n);

            std::stable_sort (notes.begin(), notes.end(), [] (auto* a, auto* b) { return a->start < b->start; });

            int lastBend = 8192;

            // A slide into its own target note (not picked again) rings on into it: no new note-on.
            auto slidesOn = [&] (size_t k)
            {
                if (k + 1 >= notes.size()) return false;
                const auto& a = *notes[k];
                const auto& b = *notes[k + 1];
                auto plain = [] (Technique t)
                {
                    return t != Technique::DeadNote && t != Technique::NaturalHarmonic && t != Technique::PinchHarmonic;
                };
                return a.slide == SlideType::SlideTo && ! a.slidePicked && b.fret == a.slideToFret
                    && std::abs (a.start + a.length - b.start) < 1.0e-3 && plain (a.technique) && plain (b.technique);
            };

            for (size_t i = 0; i < notes.size(); ++i)
            {
                // Notes i..j sound as one (a legato slide chain): picked once, the pitch moving from fret to fret.
                size_t j = i;
                while (slidesOn (j)) ++j;
                const NoteEvent& n = *notes[i];
                const NoteEvent& last = *notes[j];
                const NoteEvent* next = j + 1 < notes.size() ? notes[j + 1] : nullptr;

                // --- Length ---
                double length = last.length;
                if (last.palmMute) length *= s.palmMuteLengthScale;
                if (last.technique == Technique::DeadNote) length = std::min (length, s.deadNoteLengthBeats);

                double end = last.start + length;
                if (last.letRing)
                    end = next != nullptr ? next->start : loopEnd;

                // One string = one sounding note. The next note cuts this one (with overlap for legato).
                if (next != nullptr)
                {
                    const bool nextLegato = isLegato (next->technique)
                                          || (last.slide == SlideType::SlideTo && ! last.slidePicked && next->fret == last.slideToFret);
                    // A legato note that follows straight on (no gap) overlaps a little, so the synth glides.
                    // A palm-muted note still rings into a hammer-on written right after it (its written end counts).
                    const double heldTo = last.palmMute ? std::max (end, last.start + last.length) : end;
                    // Not when the next note has this note-on's MIDI note (9 slid up to 10, then a pull-off to 9):
                    // the late note-off would stop the new note.
                    if (nextLegato && s.legatoOverlap && heldTo >= next->start - 1e-6
                        && std::clamp (soundingNote (*next, inst), 0, 127) != std::clamp (soundingNote (n, inst), 0, 127))
                        end = next->start + s.legatoOverlapBeats;
                    else
                        end = std::min (end, next->start);
                }
                end = std::min (end, loopEnd);
                if (end <= n.start)
                    end = n.start + 0.01;

                // --- Velocity ---
                double vel = n.velocity;
                if (isLegato (n.technique)) vel *= s.legatoVelocityScale;   // hammer-on, pull-off and tap alike
                if (n.palmMute) vel *= s.palmMuteVelocityScale;
                if (n.technique == Technique::DeadNote) vel *= s.deadNoteVelocityScale;
                if (n.accent) vel = std::min (127.0, vel * s.accentVelocityScale);

                const int pitch = std::clamp (soundingNote (n, inst), 0, 127);

                // --- Keyswitch / CC ---
                // Palm mute has its own keyswitch (it goes with any technique); it wins over the technique's.
                const int pmKs = s.keyswitch[(int) Technique::PalmMute];
                const int ks = n.palmMute && pmKs >= 0 ? pmKs : s.keyswitch[(int) n.technique];
                if (ks >= 0)
                {
                    const int ksCh = s.keyswitchChannel > 0 ? s.keyswitchChannel : ch;
                    out.push_back (msg (n.start, ControlOrder, 0x90 | (ksCh - 1), ks, 100));
                    out.push_back (msg (n.start + 0.01, OffOrder, 0x80 | (ksCh - 1), ks, 0));
                }

                if (s.palmMuteCC >= 0 && n.palmMute)
                {
                    out.push_back (cc (n.start, ch, s.palmMuteCC, 127));
                    out.push_back (cc (end, ch, s.palmMuteCC, 0));
                }

                // The pitch at a beat: the note of the chain sounding then, plus how far its fret is from the picked one.
                auto offsetAt = [&] (double b)
                {
                    size_t k = i;
                    while (k < j && b >= notes[k + 1]->start) ++k;
                    const NoteEvent& m = *notes[k];
                    const double segment = k == j ? end - m.start : notes[k + 1]->start - m.start;
                    const double pos = (b - m.start) / std::max (0.001, m.length); // shape follows the written length
                    return (m.fret - n.fret) + pitchOffset (m, std::min (pos, 1.0), 60.0 / phrase.bpmAt (phrase.barAt (m.start), bpm), segment);
                };
                // How much of it is along the string (the chain's frets and the slides; bends and vibrato are not).
                auto slideAt = [&] (double b)
                {
                    size_t k = i;
                    while (k < j && b >= notes[k + 1]->start) ++k;
                    const NoteEvent& m = *notes[k];
                    const double segment = k == j ? end - m.start : notes[k + 1]->start - m.start;
                    const double pos = std::min (1.0, (b - m.start) / std::max (0.001, m.length));
                    return (float) ((m.fret - n.fret) + bendSlideAt (m, pos, segment) - bendAt (m.bend, pos));
                };
                auto bendWithSlide = [&] (double b, int value)
                {
                    auto e = bendMsg (b, ch, value);
                    const float range = (float) std::max (1, s.bendRange);   // as far as the pitch bend itself can go
                    e.slide = std::clamp (slideAt (b), -range, range);
                    return e;
                };

                // --- Pitch bend at the start (reset, or pre-bend) ---
                const int startBend = pitchBendValue (offsetAt (n.start), s.bendRange);
                if (startBend != lastBend)
                {
                    out.push_back (bendWithSlide (n.start, startBend));
                    lastBend = startBend;
                }

                out.push_back (noteOn (n.start, ch, pitch, (int) std::lround (vel)));

                // --- Tremolo picking: picked again every 1/tremolo beat while it rings (up strokes a little softer) ---
                if (n.tremolo > 0)
                {
                    const double every = 1.0 / n.tremolo;
                    bool up = true;
                    for (double t = n.start + every; t < end - every * 0.5; t += every, up = ! up)
                    {
                        out.push_back (noteOff (t, ch, pitch));
                        out.push_back (noteOn (t, ch, pitch, (int) std::lround (vel * (up ? 0.85 : 1.0))));
                    }
                }

                // --- Moving pitch: bends, slides, vibrato ---
                bool moving = false;
                for (size_t k = i; k <= j; ++k) moving = moving || hasMovingPitch (*notes[k]);
                if (moving)
                {
                    for (double b = n.start + s.bendStepBeats; b < end; b += s.bendStepBeats)
                    {
                        const int v = pitchBendValue (offsetAt (b), s.bendRange);
                        if (v != lastBend)
                        {
                            out.push_back (bendWithSlide (b, v));
                            lastBend = v;
                        }
                    }
                    // A slide that ends with its note arrives on its fret (the last step above is a little before it).
                    if (const int v = pitchBendValue (offsetAt (end), s.bendRange); notes[j]->slide == SlideType::SlideTo && v != lastBend)
                    {
                        out.push_back (bendWithSlide (end - 0.001, v));
                        lastBend = v;
                    }
                }

                out.push_back (noteOff (end, ch, pitch));
                i = j;   // the rest of the chain is played
            }

            // Leave the channel clean at the loop end.
            if (lastBend != 8192)
                out.push_back (bendMsg (loopEnd - 0.001, ch, 8192));
        }

        std::stable_sort (out.begin(), out.end(), [] (const MidiEvent& a, const MidiEvent& b)
        {
            if (a.beat != b.beat) return a.beat < b.beat;
            return a.order < b.order;
        });
        return out;
    }
}
