#include "Theory/ChordSuggest.h"
#include "Theory/Tonnetz.h"

#include <algorithm>
#include <cmath>
#include <random>

namespace gl
{
    namespace
    {
        bool has (const std::vector<PitchClass>& notes, PitchClass pc)
        {
            return std::find (notes.begin(), notes.end(), pc) != notes.end();
        }

        bool isMinorTriadFamily (ChordQuality q)
        {
            return q == ChordQuality::Minor || q == ChordQuality::Minor7 || q == ChordQuality::Minor9
                || q == ChordQuality::Minor6 || q == ChordQuality::MinorAdd9 || q == ChordQuality::Minor11
                || q == ChordQuality::MinorMajor7;
        }

        bool isMajorTriadFamily (ChordQuality q)
        {
            return q == ChordQuality::Major || q == ChordQuality::Major7 || q == ChordQuality::Major9
                || q == ChordQuality::Major6 || q == ChordQuality::Add9 || q == ChordQuality::SixNine;
        }

        bool isDominant (ChordQuality q)
        {
            return q == ChordQuality::Dominant7 || q == ChordQuality::Dominant9
                || q == ChordQuality::Dominant7b9 || q == ChordQuality::Dominant7Sharp9
                || q == ChordQuality::Dominant11 || q == ChordQuality::Dominant13
                || q == ChordQuality::Dominant7Sus4 || q == ChordQuality::Augmented7;
        }

        // The key's home chord (C or Cmaj7 in C major, Am or Am7 in A minor).
        bool isHome (const Chord& c, const Key& key)
        {
            return c.root == key.tonic && (key.minor ? isMinorTriadFamily (c.quality) : isMajorTriadFamily (c.quality));
        }

        // What a chord does in the key: home (rest), away (moves off), tension (wants to go home).
        enum class Role { Home, Away, Tension, None };

        Role roleOf (const Chord& c, const Key& key)
        {
            if (isDominant (c.quality) || c.quality == ChordQuality::Diminished7)
                return Role::Tension;

            const int i = wrap12 (c.root - key.tonic);
            if (! key.minor)
                switch (i)
                {
                    case 0: case 4: case 9: case 3: return Role::Home;     // I iii vi, bIII
                    case 2: case 5: case 8:         return Role::Away;     // ii IV, iv, bVI
                    case 7: case 11: case 10:       return Role::Tension;  // V vii, bVII (backdoor)
                    default:                        return Role::None;
                }
            switch (i)
            {
                case 0: case 3:                 return Role::Home;         // i III
                case 2: case 5: case 8: case 1: return Role::Away;         // ii iv VI, bII
                case 7: case 10: case 11:       return Role::Tension;      // v / V, VII, vii
                default:                        return Role::None;
            }
        }

        int commonNotes (const Chord& a, const Chord& b)
        {
            const auto bn = b.pitchClasses();
            int n = 0;
            for (auto pc : a.pitchClasses())
                if (has (bn, pc)) ++n;
            return n;
        }

        std::string name (const Chord& c, const Key& key) { return chordNameInKey (c, key); }

        struct Candidate
        {
            Chord chord;
            double base = 0.0;
            std::string kind;   // what kind of chord it is, for the reason ("" = one of the key's own chords)
            int colour = 0;     // 0 = plain, 1 = some colour, 2 = bold (see ChordIdea::colour)
        };

        bool flatsFor (PitchClass root, const Key& key);   // below

        std::vector<Candidate> candidatesFor (const Key& key)

        {
            std::vector<Candidate> c;
            auto add = [&] (PitchClass interval, ChordQuality q, double base, const std::string& kind, int colour)
            {
                c.push_back ({ { wrap12 (key.tonic + interval), q }, base, kind, colour });
            };

            const auto scale = key.scale();
            for (int d = 0; d < 7; ++d)
                for (bool seventh : { false, true })
                {
                    const auto chord = key.diatonicChord (d, seventh);
                    // Diminished chords are rare outside jazz and classical: offer them, but lower.
                    const bool dim = chord.quality == ChordQuality::Diminished || chord.quality == ChordQuality::HalfDiminished7;
                    c.push_back ({ chord, dim ? 2.0 : 3.0, "", dim ? 1 : 0 });
                }

            // Slash chords: the key's triads with their 3rd (safe: smooth bass lines) or 5th in the bass, and IV and V
            // over the home note (a pedal).
            for (int d = 0; d < 7; ++d)
            {
                const auto triad = key.diatonicChord (d, false);
                if (triad.quality == ChordQuality::Diminished)
                    continue;
                const auto notes = triad.pitchClasses();
                for (int k : { 1, 2 })
                {
                    Chord inversion = triad;
                    inversion.bass = notes[(size_t) k];
                    c.push_back ({ inversion, k == 1 ? 1.4 : 1.1,
                                   "with " + pitchClassName (inversion.bass, flatsFor (inversion.bass, key)) + " in the bass", k == 1 ? 0 : 1 });
                }
            }
            for (int d : { 3, 4 })
            {
                Chord pedal = key.diatonicChord (d, false);
                pedal.bass = key.tonic;
                c.push_back ({ pedal, 1.2, "over the home note in the bass (a pedal)", 1 });
            }

            // Richer versions of the key's chords (only with notes of the key): 9ths and sus chords.
            for (int d = 0; d < 7; ++d)
            {
                const auto seventh = key.diatonicChord (d, true);
                const PitchClass r = seventh.root;
                const int i = wrap12 (r - key.tonic);
                const bool ninthInKey = has (scale, wrap12 (r + 2));
                const std::string richer = "adds the 9th: a richer, softer colour";
                if (ninthInKey && seventh.quality == ChordQuality::Major7)    add (i, ChordQuality::Major9, 2.0, richer, 1);
                if (ninthInKey && seventh.quality == ChordQuality::Minor7)    add (i, ChordQuality::Minor9, 2.0, richer, 1);
                if (ninthInKey && seventh.quality == ChordQuality::Dominant7) add (i, ChordQuality::Dominant9, 2.0, richer, 1);
                if (seventh.quality == ChordQuality::HalfDiminished7 || seventh.quality == ChordQuality::Diminished7)
                    continue;
                const std::string sus = "sus chord: no 3rd, an open, floating sound";
                if (has (scale, wrap12 (r + 5)) && has (scale, wrap12 (r + 7))) add (i, ChordQuality::Sus4, 1.8, sus, 1);
                if (ninthInKey && has (scale, wrap12 (r + 7)))                  add (i, ChordQuality::Sus2, 1.8, sus, 1);

                // 6ths, add9, 6/9, 11ths and 13ths: only when the added notes are in the key.
                const bool sixthInKey = has (scale, wrap12 (r + 9)), eleventhInKey = has (scale, wrap12 (r + 5));
                const std::string added = "adds a colour note: a warmer, richer sound";
                if (seventh.quality == ChordQuality::Major7 || seventh.quality == ChordQuality::Dominant7)
                {
                    if (ninthInKey)                add (i, ChordQuality::Add9, 2.0, added, 1);
                    if (seventh.quality == ChordQuality::Major7 && sixthInKey)
                    {
                        add (i, ChordQuality::Major6, 1.9, added, 1);
                        if (ninthInKey) add (i, ChordQuality::SixNine, 1.7, "6/9: a smooth, jazzy colour", 1);
                    }
                }
                if (seventh.quality == ChordQuality::Minor7)
                {
                    if (ninthInKey)                    add (i, ChordQuality::MinorAdd9, 2.0, added, 1);
                    if (sixthInKey)                    add (i, ChordQuality::Minor6, 1.7, "minor 6th: a dark, jazzy colour", 1);
                    if (ninthInKey && eleventhInKey)   add (i, ChordQuality::Minor11, 1.7, "minor 11th: a wide, open colour", 1);
                }
                if (seventh.quality == ChordQuality::Dominant7)
                {
                    if (sixthInKey)                    add (i, ChordQuality::Dominant13, 1.8, "13th: a rich dominant, soul and jazz", 1);
                    if (eleventhInKey)                 add (i, ChordQuality::Dominant7Sus4, 1.9, "7sus4: tension that floats before it resolves", 1);
                    if (ninthInKey && eleventhInKey)   add (i, ChordQuality::Dominant11, 1.7, "11th (9sus4): a soft, modern dominant", 1);
                }
            }

            const Key parallel { key.tonic, ! key.minor };
            const std::string altered = "altered dominant: extra bite before it resolves";
            if (key.minor)
            {
                const std::string harmonic = "from " + pitchClassName (key.tonic, key.prefersFlats()) + " harmonic minor, it pulls hard to "
                                           + name (key.diatonicChord (0, false), key);
                add (7, ChordQuality::Major, 2.8, harmonic, 0);
                add (7, ChordQuality::Dominant7, 2.8, harmonic, 0);
                add (7, ChordQuality::Dominant7b9, 1.8, altered, 2);
                add (7, ChordQuality::Dominant7Sharp9, 1.6, altered, 2);
                add (7, ChordQuality::Augmented7, 1.4, altered, 2);
                add (0, ChordQuality::MinorMajor7, 1.4, "minor with a major 7th (harmonic minor): a spy-film sound", 2);
                add (11, ChordQuality::Diminished7, 1.6, harmonic, 1);
                add (5, ChordQuality::Major, 1.4, "borrowed from " + parallel.name() + ": a brighter colour", 1);
            }
            else
            {
                const std::string borrowed = "borrowed from " + parallel.name() + ": a darker colour";
                add (5, ChordQuality::Minor, 1.4, borrowed, 1);
                add (8, ChordQuality::Major, 1.4, borrowed, 2);
                add (10, ChordQuality::Major, 1.4, borrowed, 1);
                add (3, ChordQuality::Major, 1.2, borrowed, 2);
                add (7, ChordQuality::Dominant7b9, 1.6, altered, 2);
                add (7, ChordQuality::Dominant7Sharp9, 1.6, altered, 2);
                add (7, ChordQuality::Augmented7, 1.4, altered, 2);
            }


            // Secondary dominants: the V7 of one of the key's chords (not of the home chord: that is V7 itself).
            for (int d = 1; d < 7; ++d)
            {
                const auto target = key.diatonicChord (d, false);
                if (target.quality == ChordQuality::Diminished)
                    continue;
                const std::string leads = "leads to " + name (target, key) + " (it is its V7): play " + name (target, key) + " after it";
                add (wrap12 (target.root + 7 - key.tonic), ChordQuality::Dominant7, 1.6, leads, 1);
                if (target.quality == ChordQuality::Minor)  // b9 = a note of the minor target: the usual altered sound
                    add (wrap12 (target.root + 7 - key.tonic), ChordQuality::Dominant7b9, 1.0, leads + ", with extra bite", 2);
            }

            add (1, ChordQuality::Dominant7, 1.0, "tritone sub: a jazzy way to lead to " + name (key.diatonicChord (0, false), key), 2);

            // Rich chords beyond the 27 types (any symbol the chord finder reads).
            const std::string home = name (key.diatonicChord (0, false), key);
            auto addRich = [&] (PitchClass interval, const std::string& suffix, double base, const std::string& kind, int colour)
            {
                if (const auto chord = parseChordSymbol (pitchClassName (wrap12 (key.tonic + interval)) + suffix))
                    c.push_back ({ *chord, base, kind, colour });
            };
            addRich (1, "7#11", 1.0, "tritone sub with a #11: the jazz way to lead to " + home, 2);
            if (! key.minor)
            {
                addRich (5, "maj7#11", 1.7, "Lydian colour: its #11 is a note of the key - dreamy and floating", 1);
                addRich (0, "maj7#11", 1.1, "Lydian colour on the home chord: bright and modern", 2);
                addRich (10, "7#11", 1.1, "backdoor dominant with a #11: a soft, jazzy way home", 2);
                addRich (7, "13", 1.6, "13th: a rich dominant, soul and jazz", 1);
            }
            else
            {
                addRich (7, "7alt", 1.4, "altered dominant: the most tension, it falls hard into " + home, 2);
                addRich (7, "13b9", 1.3, altered, 2);
                add (1, ChordQuality::Major, 1.3, "Neapolitan (bII): dark, classical drama - it leads to V", 2);
            }


            // The same chord twice (V7 in minor is both harmonic and a secondary dominant...): keep the best.
            std::stable_sort (c.begin(), c.end(), [] (const Candidate& a, const Candidate& b) { return a.base > b.base; });
            std::vector<Candidate> unique;
            for (auto& x : c)
                if (std::none_of (unique.begin(), unique.end(), [&] (const Candidate& u) { return u.chord == x.chord; }))
                    unique.push_back (x);
            return unique;
        }

        // Flats for a lowered degree (Eb = bIII in C major) or a flat key; sharps for the raised 7th of minor keys.
        bool flatsFor (PitchClass root, const Key& key)
        {
            const auto scale = key.scale();
            if (key.minor && wrap12 (root - key.tonic) == 11)
                return false;
            return key.prefersFlats() || (! has (scale, root) && has (scale, wrap12 (root + 1)));
        }

        // Note names of a scale from its spelled root: one letter per note in 7-note scales (A Bb C# D E F G),
        // otherwise sharps or flats.
        std::vector<std::string> spell (const std::string& rootName, const std::vector<PitchClass>& notes, bool flats)
        {
            static const std::string letters = "CDEFGAB";
            static const int natural[7] = { 0, 2, 4, 5, 7, 9, 11 };
            const int first = (int) letters.find (rootName.empty() ? 'C' : rootName[0]);
            std::vector<std::string> out;
            for (size_t i = 0; i < notes.size(); ++i)
            {
                if (notes.size() == 7 && first >= 0)
                {
                    const int letter = (first + (int) i) % 7;
                    int sharp = wrap12 (notes[i] - natural[letter]);
                    if (sharp > 6) sharp -= 12;
                    if (std::abs (sharp) <= 1)
                    {
                        out.push_back (letters[(size_t) letter] + std::string (sharp == 1 ? "#" : sharp == -1 ? "b" : ""));
                        continue;
                    }
                }
                out.push_back (pitchClassName (notes[i], flats));
            }
            return out;
        }
    }

    // -----------------------------------------------------------------------
    std::string chordNameInKey (const Chord& chord, const Key& key)
    {
        // A diminished chord outside the key is a raised note leading up a half step (G#dim7 -> Am in C): sharps.
        const auto scale = key.scale();
        if ((chord.quality == ChordQuality::Diminished || chord.quality == ChordQuality::Diminished7)
            && ! has (scale, chord.root) && has (scale, wrap12 (chord.root - 1)))
            return chord.name (false);
        return chord.name (flatsFor (chord.root, key));
    }

    std::string noteNameInKey (PitchClass note, const Key& key)
    {
        return pitchClassName (note, flatsFor (note, key));
    }

    std::string romanInKey (const Chord& chord, const Key& key)
    {
        if (key.minor && wrap12 (chord.root - key.tonic) == 11)
            return chord.quality == ChordQuality::Diminished7 ? "viio7" : chord.quality == ChordQuality::Diminished ? "viio" : "VII";
        return romanLabel (chord, key);
    }

    std::vector<KeyGuess> guessKeys (const std::vector<Chord>& chords)
    {
        std::vector<KeyGuess> keys;
        for (bool minor : { false, true })
            for (int tonic = 0; tonic < 12; ++tonic)
            {
                const Key key { tonic, minor };
                const auto scale = key.scale();
                const PitchClass leading = wrap12 (tonic + 11);
                double score = minor ? -0.1 : 0.0;   // a tie goes to the major key

                for (size_t i = 0; i < chords.size(); ++i)
                {
                    const auto& c = chords[i];
                    const auto notes = c.pitchClasses();
                    int out = 0;
                    for (auto pc : notes)
                        if (! has (scale, pc)) ++out;

                    // V, V7 and vii°7 of minor keys use the raised 7th (harmonic minor).
                    const bool leadingTone = minor && (c.root == wrap12 (tonic + 7) || c.root == leading) && has (notes, leading)
                                          && std::all_of (notes.begin(), notes.end(), [&] (PitchClass pc) { return has (scale, pc) || pc == leading; });

                    if (out == 0)          score += 2.0;
                    else if (leadingTone)  score += 1.8;
                    else                   score += has (scale, c.root) ? 0.3 - 0.5 * out : -1.0;

                    if (isHome (c, key))
                        score += 0.3 + (i == 0 ? 1.0 : 0.0) + (i + 1 == chords.size() ? 1.5 : 0.0);
                    if (i + 1 < chords.size() && c.root == wrap12 (tonic + 7) && has (notes, wrap12 (tonic + 11)) && isHome (chords[i + 1], key))
                        score += 1.0;   // V -> I (a real V: with the leading tone, not a minor v)
                }
                keys.push_back ({ key, score });
            }

        std::stable_sort (keys.begin(), keys.end(), [] (const KeyGuess& a, const KeyGuess& b) { return a.score > b.score; });
        return keys;
    }

    // -----------------------------------------------------------------------
    std::vector<ChordIdea> nextChordIdeas (const std::vector<Chord>& before, const Key& key)
    {
        // The player's style: 7th chords only when most of their chords have a 7th (one V7 is normal in any song).
        const auto withSeventh = std::count_if (before.begin(), before.end(), [] (const Chord& c) { return c.intervals().size() >= 4; });
        const bool sevenths = withSeventh * 2 > (std::ptrdiff_t) before.size();
        std::vector<ChordIdea> ideas;

        auto candidates = candidatesFor (key);
        // Tonnetz jumps from the last chord: triads 2 or 3 steps away that are not ideas yet (C -> Ab, C -> E: film music).
        if (! before.empty())
            for (int root = 0; root < 12; ++root)
                for (auto q : { ChordQuality::Major, ChordQuality::Minor })
                {
                    const Chord t { root, q };
                    const auto moves = tonnetzMoves (before.back(), t, 3);
                    if (! moves || moves->size() < 2
                        || std::any_of (candidates.begin(), candidates.end(), [&] (const Candidate& x) { return x.chord == t; }))
                        continue;
                    const auto jump = tonnetzJump (before.back(), t);
                    candidates.push_back ({ t, jump ? 1.2 : moves->size() == 2 ? 1.2 : 0.8,
                                            jump ? "Tonnetz: " + tonnetzJumpText (*jump, name (before.back(), key))
                                                 : "Tonnetz: " + tonnetzMovesText (*moves) + " from " + name (before.back(), key)
                                                       + (moves->size() == 2 ? ": a surprising, film-music move" : ": a far, dramatic jump"), 2 });
                }

        // The Tonnetz "highways": after one P, L or R step, the next step that goes on round the hexatonic cycle
        // (P and L in turn) or the octatonic cycle (P and R in turn). Film composers circle on these.
        struct CycleStep { Chord chord; std::string why; };
        std::vector<CycleStep> cycleSteps;
        if (before.size() >= 2)
            if (const auto a = tonnetzTriad (before[before.size() - 2]), b = tonnetzTriad (before.back()); a && b)
                if (const auto moves = tonnetzMoves (*a, *b, 1); moves && moves->size() == 1)
                    for (char other : { 'L', 'R' })
                    {
                        const char last = (*moves)[0];
                        if (last != 'P' && last != other)
                            continue;
                        const Chord next = tonnetzMove (*b, last == 'P' ? other : 'P');
                        auto cycle = tonnetzCycle (*a, other);   // P first; the other way round when they began with L or R
                        if (last != 'P') std::reverse (cycle.begin() + 1, cycle.end());
                        std::string round;
                        for (const auto& c : cycle) round += (round.empty() ? "" : " ") + name (c, key);
                        cycleSteps.push_back ({ next, std::string (other == 'L' ? "goes on round the hexatonic cycle" : "goes on round the octatonic cycle")
                                                          + " (" + round + ")" });
                        if (std::none_of (candidates.begin(), candidates.end(), [&] (const Candidate& x) { return x.chord == next; }))
                            candidates.push_back ({ next, 1.0, "", 2 });
                    }

        for (const auto& cand : candidates)
        {
            const auto& c = cand.chord;
            std::vector<std::pair<double, std::string>> parts;
            double score = cand.base + ((c.intervals().size() >= 4) == sevenths ? 0.4 : 0.0); // the player's own style

            if (before.empty())
            {
                if (isHome (c, key)) parts.push_back ({ 2.0, "the home chord: a good start" });
            }
            else
            {
                const auto& last = before.back();
                if (c == last)
                    continue;
                const PitchClass lastBass = last.bass >= 0 ? last.bass : last.root, newBass = c.bass >= 0 ? c.bass : c.root;
                if (c.root == last.root && newBass == lastBass)
                    score -= 1.0;   // G -> G7 hardly moves
                if (std::any_of (before.begin(), before.end() - 1, [&] (const Chord& b) { return b.root == c.root; }))
                    score -= 0.4;   // a little variety

                const std::string from = name (last, key);
                const std::string rootFrom = pitchClassName (last.root, key.prefersFlats());
                const std::string rootTo = pitchClassName (c.root, key.prefersFlats());
                switch (wrap12 (c.root - last.root))
                {
                    case 5:  parts.push_back ({ 2.0, "the root falls a fifth from " + rootFrom + " (the strongest move)" }); break;
                    case 7:  parts.push_back ({ 0.8, "the root rises a fifth from " + rootFrom }); break;
                    case 2:  parts.push_back ({ 1.0, "the bass steps up from " + rootFrom + " to " + rootTo }); break;
                    case 10: parts.push_back ({ 0.8, "the bass steps down from " + rootFrom + " to " + rootTo }); break;
                    case 11: parts.push_back ({ 0.5, "the bass slides down a half step" }); break;
                    case 1:  parts.push_back ({ 0.3, "the bass moves up a half step" }); break;
                    default: break;
                }

                // A slash chord on either side: the bass line counts (C - G/B - Am walks down).
                if (c.bass >= 0 || last.bass >= 0)
                {
                    const int step = wrap12 (newBass - lastBass);
                    const std::string from = pitchClassName (lastBass, flatsFor (lastBass, key)), to = pitchClassName (newBass, flatsFor (newBass, key));
                    if (step == 1 || step == 2)        parts.push_back ({ 1.8, "the bass walks up from " + from + " to " + to });
                    else if (step == 10 || step == 11) parts.push_back ({ 1.8, "the bass walks down from " + from + " to " + to });
                    else if (step == 0)                parts.push_back ({ 0.8, "the same bass note " + from + " (a pedal)" });
                }

                if (const int shared = commonNotes (c, last); shared >= 2)
                {
                    const auto moves = tonnetzMoves (last, c, 1);
                    parts.push_back ({ 0.35 * std::min (shared, 3), (moves && moves->size() == 1 ? "one Tonnetz step (" + *moves + "): " : std::string())
                                                                    + "keeps " + std::to_string (shared) + " notes of " + from + " (smooth)" });
                }

                else if (shared == 1)
                    score += 0.35;

                for (const auto& step : cycleSteps)
                    if (const auto t = tonnetzTriad (c); t && *t == step.chord && c.bass < 0)
                        parts.push_back ({ 1.6, step.why });
                if (const auto jump = tonnetzJump (last, c); jump && cand.kind.rfind ("Tonnetz", 0) != 0)
                    parts.push_back ({ 0.5, tonnetzJumpText (*jump, from) });

                const Role a = roleOf (last, key), b = roleOf (c, key);
                if (a == Role::Home && b == Role::Away)            parts.push_back ({ 1.5, "moves away from home" });
                else if (a == Role::Home && b == Role::Tension)    parts.push_back ({ 1.0, "builds tension" });
                else if (a == Role::Home && b == Role::Home)       score += 0.3;
                else if (a == Role::Away && b == Role::Tension)    parts.push_back ({ 2.0, "builds tension that wants to go home" });
                else if (a == Role::Away && b == Role::Home)       parts.push_back ({ 0.8, "a soft way back home" });
                else if (a == Role::Away && b == Role::Away)       score += 0.5;
                else if (a == Role::Tension && b == Role::Home)
                {
                    if (c.root == key.tonic)                       parts.push_back ({ 2.5, "resolves: back home" });
                    else if (wrap12 (c.root - key.tonic) == (key.minor ? 8 : 9))
                                                                   parts.push_back ({ 1.8, "a surprise: sounds like home but is not (deceptive)" });
                    else                                           score += 1.2;
                }
                else if (a == Role::Tension && b == Role::Away)    score -= 0.5;
                else if (a == Role::Tension && b == Role::Tension) score += 0.3;

                if (isDominant (last.quality) && c.root == wrap12 (last.root + 5))
                    parts.push_back ({ 2.0, "resolves the " + from });
                if (before.size() >= 3 && isHome (c, key) && ! isHome (last, key))
                    parts.push_back ({ 1.0, "brings the progression home" });
            }

            for (auto& p : parts) score += p.first;
            std::stable_sort (parts.begin(), parts.end(), [] (const auto& x, const auto& y) { return x.first > y.first; });

            std::string reason = romanInKey (c, key) + " in " + key.name();
            std::vector<std::string> why;
            if (! cand.kind.empty()) why.push_back (cand.kind);
            for (size_t i = 0; i < parts.size() && why.size() < 2; ++i) why.push_back (parts[i].second);
            for (size_t i = 0; i < why.size(); ++i) reason += (i == 0 ? ": " : "; ") + why[i];

            ideas.push_back ({ c, score, reason, cand.colour });
        }

        std::stable_sort (ideas.begin(), ideas.end(), [] (const ChordIdea& a, const ChordIdea& b) { return a.score > b.score; });
        return ideas;
    }

    std::vector<ChordIdea> pickIdeas (const std::vector<ChordIdea>& ideas, int count, unsigned round, double spice)
    {
        // Takes ideas in this order, one per root. First: roots not in `avoid`, colour up to maxColour; then the other
        // chords of an avoided root (C7 after C) up to maxColour - at low spice they beat a colourful new root; then
        // any colour; never a chord of `avoid` itself.
        auto take = [count] (const std::vector<const ChordIdea*>& order, const std::vector<ChordIdea>& avoid, int maxColour)
        {
            std::vector<ChordIdea> out;
            auto rootTaken = [&] (const ChordIdea& x)
            {
                return std::any_of (out.begin(), out.end(), [&] (const ChordIdea& o) { return o.chord.root == x.chord.root; });
            };
            const struct { bool avoidedRoots; int colour; } passes[] = { { false, maxColour }, { true, maxColour }, { false, 2 }, { true, 2 } };
            for (const auto& pass : passes)
                for (auto* x : order)
                {
                    if ((int) out.size() >= count) return out;
                    const bool avoidedRoot = std::any_of (avoid.begin(), avoid.end(), [&] (const ChordIdea& a) { return a.chord.root == x->chord.root; });
                    const bool shownBefore = std::any_of (avoid.begin(), avoid.end(), [&] (const ChordIdea& a) { return a.chord == x->chord; });
                    if ((avoidedRoot && ! pass.avoidedRoots) || shownBefore || x->colour > pass.colour || rootTaken (*x)) continue;
                    out.push_back (*x);
                }
            return out;
        };
        const int maxColour = spice < 1.0 / 3.0 ? 0 : spice < 2.0 / 3.0 ? 1 : 2;

        // Scores with spice: 0 = colourful chords down (some colour -2.5, bold -5); 1 = plain chords -2, some colour +2,
        // bold +4. The first round is always the safe one.
        auto spicedBy = [] (const ChordIdea& x, double s)
        {
            s = std::clamp (s, 0.0, 1.0);
            return x.score + x.colour * (4.5 * s - 2.5) - (x.colour == 0 ? 2.0 * s : 0.0);
        };

        auto order = [&] (double s)
        {
            std::vector<const ChordIdea*> o;
            for (auto& x : ideas) o.push_back (&x);
            std::stable_sort (o.begin(), o.end(), [&] (const ChordIdea* a, const ChordIdea* b) { return spicedBy (*a, s) > spicedBy (*b, s); });
            return o;
        };
        auto shown = take (order (0.0), {}, 0);
        if (ideas.empty()) return shown;

        auto spiced = [&] (const ChordIdea& x) { return spicedBy (x, spice); };
        const auto byScore = order (spice);
        const double top = spiced (*byScore.front());


        // Suitable = not far below the best one, and at least three times as many roots as shown (so a shuffle
        // can always show other chords; the weights below keep the weak ones rare).
        std::vector<const ChordIdea*> pool;
        std::vector<PitchClass> poolRoots;
        for (auto* x : byScore)
        {
            if (spiced (*x) < top - 4.0 && (int) poolRoots.size() >= count * 3)
                break;
            pool.push_back (x);
            if (! has (poolRoots, x->chord.root)) poolRoots.push_back (x->chord.root);
        }

        for (unsigned r = 1; r <= round; ++r)
        {
            // Weighted random order (better ideas tend to come first): key = u^(1 / weight), largest first.
            std::mt19937 rng (r * 2654435761u + 17u);
            std::vector<std::pair<double, const ChordIdea*>> keyed;
            for (auto* x : pool)
            {
                const double u = (rng() + 0.5) / 4294967296.0;
                const double weight = std::exp ((spiced (*x) - top) / 1.5);

                keyed.push_back ({ std::pow (u, 1.0 / weight), x });
            }
            std::stable_sort (keyed.begin(), keyed.end(), [] (const auto& a, const auto& b) { return a.first > b.first; });
            std::vector<const ChordIdea*> order;
            for (auto& k : keyed) order.push_back (k.second);
            shown = take (order, shown, maxColour);
        }
        return shown;
    }

    // -----------------------------------------------------------------------
    namespace
    {
        struct ScaleShape
        {
            const char* name;
            std::vector<int> steps;
            bool common;    // the seven modes of the major scale: preferred when two fit as well
        };

        const std::vector<ScaleShape>& scaleShapes()
        {
            static const std::vector<ScaleShape> shapes = {
                { "major (Ionian)",          { 0, 2, 4, 5, 7, 9, 11 }, true },
                { "Dorian",                  { 0, 2, 3, 5, 7, 9, 10 }, true },
                { "Phrygian",                { 0, 1, 3, 5, 7, 8, 10 }, true },
                { "Lydian",                  { 0, 2, 4, 6, 7, 9, 11 }, true },
                { "Mixolydian",              { 0, 2, 4, 5, 7, 9, 10 }, true },
                { "natural minor (Aeolian)", { 0, 2, 3, 5, 7, 8, 10 }, true },
                { "Locrian",                 { 0, 1, 3, 5, 6, 8, 10 }, true },
                { "harmonic minor",          { 0, 2, 3, 5, 7, 8, 11 }, false },
                { "Phrygian dominant",       { 0, 1, 4, 5, 7, 8, 10 }, false },
                { "melodic minor",           { 0, 2, 3, 5, 7, 9, 11 }, false },
                { "Lydian dominant",         { 0, 2, 4, 6, 7, 9, 10 }, false },
                { "altered",                 { 0, 1, 3, 4, 6, 8, 10 }, false },
                { "Locrian #2",              { 0, 2, 3, 5, 6, 8, 10 }, false },
                { "half-whole diminished",   { 0, 1, 3, 4, 6, 7, 9, 10 }, false },
                { "whole-half diminished",   { 0, 2, 3, 5, 6, 8, 9, 11 }, false },
                { "whole tone",              { 0, 2, 4, 6, 8, 10 }, false },
            };
            return shapes;
        }

        std::vector<PitchClass> notesFrom (PitchClass root, const std::vector<int>& steps)
        {
            std::vector<PitchClass> notes;
            for (int s : steps) notes.push_back (wrap12 (root + s));
            return notes;
        }
    }

    std::vector<WalkStep> tonnetzWalk (const Key& key, int length, double spice, unsigned seed)
    {
        spice = std::clamp (spice, 0.0, 1.0);
        const Chord home { key.tonic, key.minor ? ChordQuality::Minor : ChordQuality::Major };
        std::vector<WalkStep> walk { { home, "" } };
        std::mt19937 random (seed * 2654435761u + 7u);

        std::vector<Chord> inKey;
        for (int d = 0; d < 7; ++d)
            if (auto t = tonnetzTriad (key.diatonicChord (d, false))) inKey.push_back (*t);
        auto steps = [] (const Chord& a, const Chord& b) { return (int) tonnetzMoves (a, b, 6).value_or ("??????").size(); };

        // Each next chord is drawn at random, weighted: the step count spice asks for (1 = smooth .. 3 = wild), the
        // key's own chords at low spice, N/S/H jumps and runs round a cycle at high spice, few repeats, and the last
        // chord close to the first so the walk can loop.
        const double wantSteps = 1.0 + 2.0 * spice;
        for (int i = 1; i < length; ++i)
        {
            const Chord& now = walk.back().chord;
            std::optional<char> lastMove;
            if (walk.size() >= 2)
                if (const auto m = tonnetzMoves (walk[walk.size() - 2].chord, now, 1); m && m->size() == 1) lastMove = (*m)[0];

            std::vector<std::pair<double, WalkStep>> options;
            for (int root = 0; root < 12; ++root)
                for (auto q : { ChordQuality::Major, ChordQuality::Minor })
                {
                    const Chord c { root, q };
                    const int n = steps (now, c);
                    if (n == 0 || n > 3) continue;
                    double w = std::exp (-1.2 * (n - wantSteps) * (n - wantSteps));
                    if (std::find (inKey.begin(), inKey.end(), c) != inKey.end()) w *= 1.0 + 25.0 * (1.0 - spice) * (1.0 - spice);
                    std::string move = tonnetzMovesText (*tonnetzMoves (now, c, 3));
                    if (const auto jump = tonnetzJump (now, c))
                    {
                        w *= 1.0 + 2.0 * spice;
                        move = jump == 'N' ? "N" : jump == 'S' ? "S (slide)" : "H (hexatonic pole)";
                    }
                    if (lastMove && n == 1)
                        for (char other : { 'L', 'R' })
                            if ((*lastMove == 'P' || *lastMove == other) && c == tonnetzMove (now, *lastMove == 'P' ? other : 'P'))
                            {
                                w *= 1.0 + 4.0 * spice;
                                move += other == 'L' ? " (round the hexatonic cycle)" : " (round the octatonic cycle)";
                            }
                    if (std::any_of (walk.begin(), walk.end(), [&] (const WalkStep& s) { return s.chord == c; })) w *= 0.3;
                    if (walk.size() >= 2 && walk[walk.size() - 2].chord == c) w *= 0.15;
                    if (i == length - 1)
                    {
                        if (c == home) continue;
                        w *= std::exp (-1.5 * (steps (c, home) - 1));   // back home in one step is best
                    }
                    options.push_back ({ w, { c, move } });
                }

            double total = 0.0;
            for (auto& o : options) total += o.first;
            double pick = std::uniform_real_distribution<double> (0.0, total) (random);
            for (auto& o : options)
                if ((pick -= o.first) <= 0.0 || &o == &options.back())
                {
                    walk.push_back (o.second);
                    break;
                }
        }
        return walk;
    }

    std::vector<ScaleIdea> scalesForKey (const Key& key)
    {
        const std::string tonic = pitchClassName (key.tonic, key.prefersFlats());
        auto idea = [&] (const std::string& name, const std::vector<PitchClass>& notes, const std::string& why)
        {
            return ScaleIdea { tonic + name, notes, spell (tonic, notes, key.prefersFlats()), why };
        };
        const std::string easy = "five safe notes of the key, easy for solos";
        if (key.minor)
            return { idea (" natural minor", key.scale(), "the key's own notes"), idea (" minor pentatonic", notesFrom (key.tonic, { 0, 3, 5, 7, 10 }), easy) };
        return { idea (" major", key.scale(), "the key's own notes"), idea (" major pentatonic", notesFrom (key.tonic, { 0, 2, 4, 7, 9 }), easy) };
    }

    std::vector<ScaleIdea> scalesForChord (const Chord& chord, const Key& key)
    {
        const auto keyNotes = key.scale();
        const PitchClass leading = wrap12 (key.tonic + 11);
        const auto chordNotes = chord.pitchClasses();

        std::vector<std::pair<double, ScaleIdea>> fits;
        for (const auto& shape : scaleShapes())
        {
            const auto notes = notesFrom (chord.root, shape.steps);
            if (! std::all_of (chordNotes.begin(), chordNotes.end(), [&] (PitchClass pc) { return has (notes, pc); }))
                continue;

            const std::string root = pitchClassName (chord.root, flatsFor (chord.root, key));
            const auto names = spell (root, notes, flatsFor (chord.root, key));
            double score = shape.common ? 0.3 : 0.0;
            std::string outside;
            for (size_t i = 0; i < notes.size(); ++i)
            {
                if (has (keyNotes, notes[i])) { score += 1.0; continue; }
                score += key.minor && notes[i] == leading ? 0.5 : -0.4;
                outside += (outside.empty() ? "" : ", ") + names[i];
            }

            std::string why = outside.empty() ? "the notes of " + key.name() + ", starting from " + root
                                              : "close to " + key.name() + ", but with " + outside;
            fits.push_back ({ score, { root + " " + shape.name, notes, names, why } });
        }

        std::stable_sort (fits.begin(), fits.end(), [] (const auto& a, const auto& b) { return a.first > b.first; });
        std::vector<ScaleIdea> out;
        for (size_t i = 0; i < fits.size() && out.size() < 2; ++i)
            out.push_back (fits[i].second);
        return out;
    }
}
