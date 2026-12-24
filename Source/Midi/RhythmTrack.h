#pragma once

#include "Midi/Phrase.h"
#include "Midi/Polyrhythm.h"

#include <string>
#include <vector>

namespace gl
{
    // The rhythms under the tab (Play & Write's Rhythm switch), from the phrase's flags (Phrase::rhythms).
    constexpr int kMaxRhythmFlags = 16;

    // Every rhythm that plays, in order: from its flag to the next one's, the last one to the end. open = the rhythm in
    // the Polyrhythm tab (the open flag's). Empty when the switch is off. Flags past the phrase's end wait (the first one
    // plays from the last bar then). Part i is flag i.
    std::vector<RhythmPart> rhythmParts (const Phrase& phrase, const Polyrhythm& open);
    // The rhythm in force at a beat; before the first flag the first one (its tempo is the tab's from the start). -1 = none.
    // No allocation (safe on the audio thread).
    int rhythmPartAt (const RhythmPart* parts, int count, double beat);

    // The tempos Play has: each rhythm's own tempo from its flag on (with its Speed up), the phrase's own tempos where a
    // rhythm follows the tab's tempo. The first is at beat 0. ownFirst = the Tempo setting.
    struct TempoPoint { double beat = 0.0, bpm = 120.0; };
    std::vector<TempoPoint> heardTempos (const Phrase& phrase, const std::vector<RhythmPart>& parts, double ownFirst, bool speedUp);
    // The phrase with those tempos as its tempo changes, by bar (without Speed up): for rendering, sheet music and tab files.
    Phrase atHeardTempos (const Phrase& phrase, const std::vector<RhythmPart>& parts, double ownFirst);

    // Every hit as a MIDI note, as Play sends it (Gaps, mutes, accents; hits that play only sometimes: as rolled with the
    // seed), sorted by time. level = the Rhythm volume. Channel: the rhythm's, or 10 when it sends no MIDI.
    struct RhythmNote { double beat = 0.0, length = 0.0; int channel = 10, note = 60, velocity = 100; };
    std::vector<RhythmNote> rhythmNotes (const Phrase& phrase, const std::vector<RhythmPart>& parts, float level);
}
