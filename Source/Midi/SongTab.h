#pragma once

#include "Midi/ChordTimeline.h"
#include "Midi/Phrase.h"
#include "Tracking/SongChords.h"

#include <string>
#include <vector>

namespace gl
{
    // The chords found in a song (Song Chords tab): changing them by hand, saving them, and writing them as tab.
    // Beats here are places in SongAnalysis::beats: 0 = the first beat, 2.5 = between the third and the fourth.

    double songBeatAt (const SongAnalysis& song, double seconds);     // goes on evenly before the first and after the last beat
    double songSecondsAt (const SongAnalysis& song, double beat);
    int    songBarOf (const SongAnalysis& song, double beat);         // 0 = the first full bar, -1 = before it
    int    songChordAt (const SongAnalysis& song, double seconds);    // -1 = none

    // Changes by hand. Two neighbours with the same name become one chord.
    void songRename (SongAnalysis& song, int index, const std::string& name, bool everySame);   // "" = no chord
    void songSplit (SongAnalysis& song, int index, double beat);                                // the second half keeps the name
    // Moves the line between chord index and the next one (both keep at least half a beat).
    void songMoveEdge (SongAnalysis& song, int index, double beat);
    // The same song counted twice as fast or half as fast; the chords stay where they are. False: too fast or too slow.
    bool songDouble (SongAnalysis& song, bool faster);

    // The shape a guitarist plays most for this chord (an open chord, a barre chord ...). Empty frets = the name is no chord.
    Voicing songShape (const std::string& name, const Instrument& inst);

    // The chords with their lengths in beats, for the Reharm Lab.
    std::vector<ChordSpan> songSpans (const SongAnalysis& song);

    // The song as tab: every chord a strummed shape at its real time. Phrase beat 0 = the song's first beat; beats before
    // the first "1" are a pickup. The tempo follows the recording: a tempo change where the band has moved more than
    // 30 ms away from the last one, so a song played to a click has one tempo.
    struct SongPhrase
    {
        Phrase phrase;
        double firstBpm = 120.0;        // bar 1's tempo (the Tempo setting: whole numbers)
        int    written = 0, leftOut = 0;// chords; left out = no shape for it, or past the longest phrase (maxBars)
    };
    SongPhrase songToPhrase (const SongAnalysis& song, const Instrument& inst, int maxBars = kMaxPhraseBars);

    // Saved with the project ("" = no song).
    std::string  songToText (const SongAnalysis& song);
    SongAnalysis songFromText (const std::string& text);
}
