#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    // Autosave: the copies of every Guitar Lab in this process (a DAW with several) are not from a crash. A lock tells the
    // same about other processes: Windows lets go of it when the process ends, however it ends.
    juce::StringArray& runningCopies() { static juce::StringArray ids; return ids; }
    juce::String lockName (const juce::String& id) { return "GuitarLabAutosave_" + id; }
}

GuitarLabProcessor::GuitarLabProcessor()
    : AudioProcessor (BusesProperties().withInput  ("Guitar In", juce::AudioChannelSet::stereo(), true)
                                       .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      params (*this, nullptr, "Params", createLayout())
{
    for (auto& f : soundingFret) f = -1;
    for (auto& b : soundingBend) b = 0.0f;
    for (auto& b : soundingSlide) b = 0.0f;
    for (auto& n : externalNotes) n = false;

    for (auto* id : listenedParams())
        params.addParameterListener (id, this);

    gl::polyReserve (audioPoly);   // the audio thread copies rhythms into these: room first, so it never allocates
    for (auto& part : audioUnder.parts) gl::polyReserve (part.rhythm);
    phraseChanged();
    autosavedWork = workSignature();
}

GuitarLabProcessor::~GuitarLabProcessor()
{
    autosaveTimer.stopTimer();
    if (autosaveId.isNotEmpty())   // closed normally: the copy is not needed
    {
        recoveryFolder().getChildFile (autosaveId + ".recovery").deleteFile();
        runningCopies().removeString (autosaveId);
    }
    for (auto* id : listenedParams())
        params.removeParameterListener (id, this);
    cancelPendingUpdate();
}

const std::vector<const char*>& GuitarLabProcessor::listenedParams()
{
    static const std::vector<const char*> ids {
        ParamIDs::bendRange, ParamIDs::firstChannel, ParamIDs::sendMpe, ParamIDs::syncToHost,
        ParamIDs::internalBpm, ParamIDs::legatoOverlap, ParamIDs::legatoVelocity,
        ParamIDs::trackMode, ParamIDs::trackInput, ParamIDs::trackStability,
        ParamIDs::trackSensitivity, ParamIDs::trackBends, ParamIDs::trackHysteresis,
        ParamIDs::trackStabilityPoly, ParamIDs::trackSensitivityPoly, ParamIDs::trackPitchWindow, ParamIDs::trackWaitPoly };
    return ids;
}

void GuitarLabProcessor::parameterChanged (const juce::String& id, float)
{
    if (id.startsWith ("track") || id == ParamIDs::bendRange || id == ParamIDs::firstChannel)
        trackerDirty = true;
    triggerAsyncUpdate();
}

void GuitarLabProcessor::handleAsyncUpdate()
{
    phraseChanged();
    if (trackerDirty.exchange (false))
        rebuildTracker();
}

juce::AudioProcessorValueTreeState::ParameterLayout GuitarLabProcessor::createLayout()
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout layout;

    layout.add (std::make_unique<AudioParameterInt>   (ParameterID { ParamIDs::bendRange, 1 },      "Pitch bend range", 1, 48, 12,
                    AudioParameterIntAttributes().withLabel ("st")));
    layout.add (std::make_unique<AudioParameterInt>   (ParameterID { ParamIDs::firstChannel, 1 },   "First string channel", 1, 9, 2));
    layout.add (std::make_unique<AudioParameterBool>  (ParameterID { ParamIDs::sendMpe, 1 },        "Send MPE setup", true));
    layout.add (std::make_unique<AudioParameterBool>  (ParameterID { ParamIDs::syncToHost, 1 },     "Sync to host", false));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { ParamIDs::internalBpm, 1 },    "Internal tempo",
                    NormalisableRange<float> (1.0f, 300.0f, 1.0f), 100.0f, AudioParameterFloatAttributes().withLabel ("bpm")));
    layout.add (std::make_unique<AudioParameterBool>  (ParameterID { ParamIDs::synthOn, 1 },        "Built-in sound", true));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { ParamIDs::synthVolume, 1 },    "Sound volume",
                    NormalisableRange<float> (0.0f, 1.0f, 0.01f), 0.5f));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { ParamIDs::synthTone, 1 },      "Sound brightness",
                    NormalisableRange<float> (0.0f, 1.0f, 0.01f), 0.6f));
    layout.add (std::make_unique<AudioParameterBool>  (ParameterID { ParamIDs::legatoOverlap, 1 },  "Legato overlap", true));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { ParamIDs::legatoVelocity, 1 }, "Legato velocity",
                    NormalisableRange<float> (0.2f, 1.0f, 0.01f), 0.65f));
    layout.add (std::make_unique<AudioParameterBool>  (ParameterID { ParamIDs::passThrough, 1 },    "MIDI thru", true));
    layout.add (std::make_unique<AudioParameterInt>   (ParameterID { ParamIDs::liveVelocity, 1 },   "Click velocity", 1, 127, 100));

    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { ParamIDs::trackMode, 1 },     "Guitar tracking",
                    StringArray { "Off", "Normal guitar: single notes (mono)", "Hex pickup (one input per string)",
                                  "Normal guitar: chords too (poly)" }, 1)); // default Mono. New modes go at the end: saved projects keep the number
    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { ParamIDs::trackInput, 1 },    "Tracking input",
                    StringArray { "Mix of all inputs", "Input 1", "Input 2" }, 1));
    layout.add (std::make_unique<AudioParameterInt>    (ParameterID { ParamIDs::trackStability, 1 }, "Tracking safety", 1, 8, 3));
    layout.add (std::make_unique<AudioParameterFloat>  (ParameterID { ParamIDs::trackSensitivity, 1 }, "Tracking sensitivity",
                    NormalisableRange<float> (0.25f, 4.0f, 0.01f, 0.5f), 1.0f));
    layout.add (std::make_unique<AudioParameterBool>   (ParameterID { ParamIDs::trackBends, 1 },    "Track bends", true));
    layout.add (std::make_unique<AudioParameterBool>   (ParameterID { ParamIDs::trackMonitor, 1 },  "Hear guitar", false));
    layout.add (std::make_unique<AudioParameterBool>   (ParameterID { ParamIDs::metronome, 1 },     "Metronome", false));
    layout.add (std::make_unique<AudioParameterFloat>  (ParameterID { ParamIDs::trackHysteresis, 1 }, "Tracking hysteresis",
                    NormalisableRange<float> (0.0f, 1.0f, 0.01f), 0.0f));
    layout.add (std::make_unique<AudioParameterInt>    (ParameterID { ParamIDs::trackStabilityPoly, 1 }, "Poly tracking safety", 1, 8, 3));
    layout.add (std::make_unique<AudioParameterFloat>  (ParameterID { ParamIDs::trackSensitivityPoly, 1 }, "Poly tracking sensitivity",
                    NormalisableRange<float> (0.25f, 4.0f, 0.01f, 0.5f), 1.0f));
    layout.add (std::make_unique<AudioParameterFloat>  (ParameterID { ParamIDs::trackPitchWindow, 1 }, "Mono pitch window",
                    NormalisableRange<float> (2.0f, 8.0f, 0.5f), 4.0f,
                    AudioParameterFloatAttributes()
                        .withStringFromValueFunction ([] (float v, int) { return v >= 7.99f ? String ("full") : String (v, v == std::floor (v) ? 0 : 1); })
                        .withValueFromStringFunction ([] (const String& t) { return t.trim().startsWithIgnoreCase ("f") ? 8.0f : t.getFloatValue(); })));
    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { ParamIDs::trackWaitPoly, 1 }, "Poly wait after pick",
                    StringArray { "Off", "11 ms", "21 ms", "43 ms" }, 0));
    return layout;
}

bool GuitarLabProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    if (out != juce::AudioChannelSet::stereo() && out != juce::AudioChannelSet::mono())
        return false;

    // Guitar input: off, mono, stereo, or up to 8 separate channels (hex pickup, one per string).
    const auto in = layouts.getMainInputChannelSet();
    return in.isDisabled() || in.size() <= gl::kMaxStrings;
}

void GuitarLabProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate = sampleRate;
    maxBlock = std::max (1, samplesPerBlock);
    inputCopy.setSize (gl::kMaxStrings, maxBlock);
    synth.prepare (sampleRate);
    percussion.prepare (sampleRate);
    songPlayer.prepare (sampleRate, maxBlock);
    polyMix.assign ((size_t) maxBlock, 0.0f);
    liveCollector.reset (sampleRate);
    liveCollector.ensureStorageAllocated (4096);
    midiOutput.ensureSize (16384);
    partMidi.ensureSize (16384);
    wholeMidi.ensureSize (16384);
    needSetup = true;
    wasPlaying = false;
    for (auto& a : active) a.reset();
    rebuildTracker();
}

// ---------------------------------------------------------------------------
// Tracking
// ---------------------------------------------------------------------------
void GuitarLabProcessor::rebuildTracker()
{
    syncSettings();

    gl::TrackerSettings ts;
    ts.mode         = (gl::TrackMode) (int) params.getRawParameterValue (ParamIDs::trackMode)->load();
    if (ts.mode == gl::TrackMode::Poly && stepInputMono.load())
        ts.mode = gl::TrackMode::Mono; // notes come one at a time: Mono does not take overtones for more notes
    ts.monoInput    = (int) params.getRawParameterValue (ParamIDs::trackInput)->load() - 1; // 0 = mix -> -1
    // Speed / safety and Sensitivity of the mode that listens now (Write mode's Mono uses Mono's values).
    ts.stableFrames = (int) params.getRawParameterValue (ParamIDs::stabilityFor ((int) ts.mode))->load();
    ts.sensitivity  = params.getRawParameterValue (ParamIDs::sensitivityFor ((int) ts.mode))->load();
    ts.trackBends   = params.getRawParameterValue (ParamIDs::trackBends)->load() > 0.5f;
    ts.hysteresis   = params.getRawParameterValue (ParamIDs::trackHysteresis)->load();
    const float pitchWindow = params.getRawParameterValue (ParamIDs::trackPitchWindow)->load();
    ts.pitchWindow  = pitchWindow >= 7.99f ? 0.0 : pitchWindow; // 8 = "full" = the classic window
    constexpr int kWaitFrames[] = { 0, 1, 2, 4 };               // Off, 11, 21, 43 ms (one poly analysis = ~10.7 ms)
    ts.waitFrames   = kWaitFrames[std::clamp ((int) params.getRawParameterValue (ParamIDs::trackWaitPoly)->load(), 0, 3)];
    ts.bendRange    = midiSettings.bendRange;
    ts.firstChannel = midiSettings.firstChannel;
    ts.features     = calibrating.load(); // tone colour + chord fingerprints, only needed by the wizard

    // Calibration only fits the tuning it was made for (cents per string); otherwise use defaults.
    auto cal = calibration;
    if (cal.valid && cal.tuning != instrument.tuning())
    {
        const float noise = cal.noiseFloor, soft = cal.softPeak, hard = cal.hardPeak;
        cal = gl::Calibration {};
        cal.valid = true;
        cal.noiseFloor = noise; cal.softPeak = soft; cal.hardPeak = hard; // loudness still fits
    }

    auto fresh = std::make_unique<gl::GuitarTracker>();
    fresh->prepare (currentSampleRate, maxBlock, instrument, cal, ts);
    trackerTuning = instrument.tuning();

    {
        const juce::SpinLock::ScopedLockType lock (trackerLock);
        std::swap (tracker, fresh);
    }
    needAllOff = true; // the old tracker may have left notes on
    // "fresh" now holds the old tracker and is freed here, on this (non-audio) thread.
}

void GuitarLabProcessor::discardPendingUiEvents()
{
    // Only advance the reader. The audio thread may still be writing to either FIFO.
    frameFifo.finishedRead (frameFifo.getNumReady());
    trackedFifo.finishedRead (trackedFifo.getNumReady());
}

int GuitarLabProcessor::popRecordEvents (RecordEvent* dest, int maxEvents)
{
    const auto scope = recordFifo.read (std::min (maxEvents, recordFifo.getNumReady()));
    int n = 0;
    for (int i = 0; i < scope.blockSize1; ++i) dest[n++] = recordStore[(size_t) (scope.startIndex1 + i)];
    for (int i = 0; i < scope.blockSize2; ++i) dest[n++] = recordStore[(size_t) (scope.startIndex2 + i)];
    return n;
}

int GuitarLabProcessor::popTrackedEvents (TrackedEvent* dest, int maxEvents)
{
    const auto scope = trackedFifo.read (std::min (maxEvents, trackedFifo.getNumReady()));
    int n = 0;
    for (int i = 0; i < scope.blockSize1; ++i) dest[n++] = trackedStore[(size_t) (scope.startIndex1 + i)];
    for (int i = 0; i < scope.blockSize2; ++i) dest[n++] = trackedStore[(size_t) (scope.startIndex2 + i)];
    return n;
}

void GuitarLabProcessor::readTunerInput (float* dest, int count) const
{
    const int w = tunerWrite.load();
    for (int i = 0; i < count; ++i)
        dest[i] = tunerRing[(size_t) ((w - count + i) & (kTunerRing - 1))];
}

int GuitarLabProcessor::popFrames (gl::AnalysisFrame* dest, int maxFrames)
{
    const auto scope = frameFifo.read (std::min (maxFrames, frameFifo.getNumReady()));
    int n = 0;
    for (int i = 0; i < scope.blockSize1; ++i) dest[n++] = frameStore[(size_t) (scope.startIndex1 + i)];
    for (int i = 0; i < scope.blockSize2; ++i) dest[n++] = frameStore[(size_t) (scope.startIndex2 + i)];
    return n;
}

// ---------------------------------------------------------------------------
double GuitarLabProcessor::renderBpm() const
{
    const double host = hostBpm.load();
    const bool sync = params.getRawParameterValue (ParamIDs::syncToHost)->load() > 0.5f;
    if (sync && host > 0.0)
        return host;
    const double own = params.getRawParameterValue (ParamIDs::internalBpm)->load();
    return underParts.empty() || underParts.front().rhythm.followTempo ? own : gl::polyBpmAt (underParts.front().rhythm, 0);
}

bool GuitarLabProcessor::rhythmTempoAt (double beat) const
{
    const int part = rhythmPartAt (beat);
    return part >= 0 && ! underParts[(size_t) part].rhythm.followTempo;
}

gl::Phrase GuitarLabProcessor::playedPhrase (const gl::Phrase& from) const
{
    if (underParts.empty()) return from;
    if (params.getRawParameterValue (ParamIDs::syncToHost)->load() > 0.5f && hostBpm.load() > 0.0)
    {
        auto daw = from;   // the DAW's tempo rules
        daw.tempos.clear();
        return daw;
    }
    return gl::atHeardTempos (from, underParts, params.getRawParameterValue (ParamIDs::internalBpm)->load());
}

gl::Phrase GuitarLabProcessor::heardPhrase (double& firstBpm) const
{
    const double own = params.getRawParameterValue (ParamIDs::internalBpm)->load();
    firstBpm = gl::heardTempos (phrase, underParts, own, false).front().bpm;
    return gl::atHeardTempos (phrase, underParts, own);
}

double GuitarLabProcessor::playBpmAt (double beat) const
{
    const bool daw = params.getRawParameterValue (ParamIDs::syncToHost)->load() > 0.5f && hostBpm.load() > 0.0;
    const double first = daw ? renderBpm() : (double) params.getRawParameterValue (ParamIDs::internalBpm)->load();
    const int part = rhythmPartAt (beat);
    if (part < 0 || underParts[(size_t) part].rhythm.followTempo)
        return phrase.bpmAt (phrase.barAt (beat), first);
    return daw ? first : gl::polyBpmUnderPhrase (underParts[(size_t) part].rhythm, beat, underParts[(size_t) part].start);
}

// ---------------------------------------------------------------------------
// The rhythms under the tab
// ---------------------------------------------------------------------------
void GuitarLabProcessor::setRhythmLink (bool on, double at)
{
    auto& flags = phrase.rhythms;
    if (flags.empty() && on) { flags.push_back ({}); phrase.openRhythm = 0; }
    if (flags.size() == 1) flags.front().at = std::max (0.0, at);
    phrase.rhythmOn = on;
    phraseChanged();
}

juce::String GuitarLabProcessor::rhythmFlagName (int flag) const
{
    if (flag < 0 || flag >= (int) phrase.rhythms.size()) return {};
    const auto& f = phrase.rhythms[(size_t) flag];
    if (! f.name.empty()) return juce::String::fromUTF8 (f.name.c_str());
    const auto name = gl::polyName (flag == phrase.openRhythm ? polyrhythm
                                    : flag < (int) underParts.size() ? underParts[(size_t) flag].rhythm : gl::polyFromText (f.rhythm));
    return name.empty() ? juce::String ("Silent") : juce::String (name);
}

void GuitarLabProcessor::moveRhythm (int flag, double at)
{
    auto& flags = phrase.rhythms;
    if (flag < 0 || flag >= (int) flags.size()) return;
    constexpr double apart = 1.0 / 16.0;
    const double low = flag > 0 ? flags[(size_t) flag - 1].at + apart : 0.0;
    const double high = flag + 1 < (int) flags.size() ? flags[(size_t) flag + 1].at - apart : phrase.lengthBeats - 1.0 / 64.0;
    flags[(size_t) flag].at = std::max (low, std::min (at, high));
    phraseChanged();
}

int GuitarLabProcessor::addRhythm (double at, const std::string& name, const std::string& text)
{
    auto& flags = phrase.rhythms;
    if (flags.empty() || (int) flags.size() >= gl::kMaxRhythmFlags) return -1;
    for (const auto& f : flags) if (std::abs (f.at - at) < 1.0 / 16.0 - 1.0e-9) return -1;
    int index = 0;
    while (index < (int) flags.size() && flags[(size_t) index].at < at) ++index;
    flags.insert (flags.begin() + index, { at, name, text });
    if (phrase.openRhythm >= index) ++phrase.openRhythm;
    phraseChanged();
    return index;
}

void GuitarLabProcessor::removeRhythm (int flag)
{
    auto& flags = phrase.rhythms;
    if (flag < 0 || flag >= (int) flags.size()) return;
    if (flags.size() == 1) { setRhythmLink (false, flags.front().at); return; }
    if (flag == phrase.openRhythm) openRhythm (flag > 0 ? flag - 1 : 1);   // the Polyrhythm tab gets its neighbour's
    flags.erase (flags.begin() + flag);
    if (phrase.openRhythm > flag) --phrase.openRhythm;
    phraseChanged();
}

void GuitarLabProcessor::setRhythmOf (int flag, const std::string& name, const std::string& text)
{
    auto& flags = phrase.rhythms;
    if (flag < 0 || flag >= (int) flags.size()) return;
    flags[(size_t) flag].name = name;
    if (flag == phrase.openRhythm) polyrhythm = gl::polyFromText (text);
    else flags[(size_t) flag].rhythm = text;
    phraseChanged();
    polyChanged();
}

void GuitarLabProcessor::openRhythm (int flag)
{
    auto& flags = phrase.rhythms;
    if (flag < 0 || flag >= (int) flags.size() || flag == phrase.openRhythm) return;
    if (phrase.openRhythm >= 0 && phrase.openRhythm < (int) flags.size())
        flags[(size_t) phrase.openRhythm].rhythm = gl::polyToText (polyrhythm);
    polyrhythm = gl::polyFromText (flags[(size_t) flag].rhythm);
    setPolyLoop (0.0, 0.0);   // it was a part of the other rhythm
    flags[(size_t) flag].rhythm.clear();
    phrase.openRhythm = flag;
    phraseChanged();
    polyChanged();
}

void GuitarLabProcessor::setRhythmBpm (int flag, double bpm)
{
    auto& flags = phrase.rhythms;
    if (flag < 0 || flag >= (int) flags.size()) return;
    if (flag == phrase.openRhythm) { polyrhythm.bpm = bpm; polyChanged(); return; }
    auto p = gl::polyFromText (flags[(size_t) flag].rhythm);
    p.bpm = bpm;
    flags[(size_t) flag].rhythm = gl::polyToText (p);
    phraseChanged();
}

void GuitarLabProcessor::syncSettings()
{
    midiSettings.bendRange     = (int) params.getRawParameterValue (ParamIDs::bendRange)->load();
    midiSettings.firstChannel  = (int) params.getRawParameterValue (ParamIDs::firstChannel)->load();
    midiSettings.sendMpeConfig = params.getRawParameterValue (ParamIDs::sendMpe)->load() > 0.5f;
    midiSettings.legatoOverlap = params.getRawParameterValue (ParamIDs::legatoOverlap)->load() > 0.5f;
    midiSettings.legatoVelocityScale = params.getRawParameterValue (ParamIDs::legatoVelocity)->load();

    // One channel per string, never past 16: with many strings the first channel moves down so they all fit.
    midiSettings.firstChannel = std::max (1, std::min (midiSettings.firstChannel, 17 - instrument.numStrings()));

    // MPE only makes sense when strings start on channel 2 (channel 1 = master).
    if (midiSettings.firstChannel != 2)
        midiSettings.sendMpeConfig = false;
}

bool GuitarLabProcessor::updateRhythmBars()
{
    phrase.openRhythm = juce::jlimit (0, std::max (0, (int) phrase.rhythms.size() - 1), phrase.openRhythm);
    underParts = gl::rhythmParts (phrase, polyrhythm);
    bool changed = false;
    if (! underParts.empty() && rhythmBarsFrom >= -1)
    {
        phrase.rhythms.front().at = underParts.front().start;   // these bars start there
        changed = gl::polyBarsUnderPhrase (phrase, underParts, rhythmBarsFrom, &rhythmBarsPossible);
    }
    else if (phrase.rhythmBars.on())
    {
        gl::polyOwnBarsBack (phrase);
        changed = true;
    }
    if (changed)
    {
        ++barsVersion;
        underParts = gl::rhythmParts (phrase, polyrhythm);   // the phrase's end can be another one now
    }
    {
        const juce::SpinLock::ScopedLockType l (polyLock);
        underShared.count = (int) underParts.size();
        underShared.open = phrase.openRhythm;
        for (size_t i = 0; i < underParts.size(); ++i) underShared.parts[i] = underParts[i];
    }
    ++underVersion;
    return changed;
}

void GuitarLabProcessor::phraseChanged()
{
    updateRhythmBars();
    syncSettings();
    const gl::Phrase& played = playbackPhrase != nullptr ? *playbackPhrase : phrase;   // Tap rhythm plays its backing
    {
        // The metronome's time signatures (the audio thread copies them with a try-lock).
        const juce::SpinLock::ScopedLockType lock (meterLock);
        numMeterParts = 0;
        for (int b = 0; numMeterParts < kMaxMeterParts; )
        {
            // A pickup: the first part's bars start where its full bar would (before 0), so the pickup clicks its last beats.
            const double start = b == 0 && phrase.pickupBeats > 0.0 ? phrase.pickupBeats - phrase.meterAt (0).barBeats() : phrase.barStart (b);
            meterParts[(size_t) numMeterParts++] = meterPartOf (phrase.meterAt (b), start);
            const auto next = std::find_if (phrase.meters.begin(), phrase.meters.end(), [b] (const gl::MeterChange& c) { return c.bar > b; });
            if (next == phrase.meters.end()) break;
            b = next->bar;
        }
        meterLoop = numMeterParts > 1 || phrase.pickupBeats > 0.0 ? played.lengthBeats : 0.0;
        numTempoParts = 0;   // the tempo changes (bar 1's tempo is the Tempo setting)
        for (const auto& t : phrase.tempos)
            if (numTempoParts < kMaxMeterParts) tempoParts[(size_t) numTempoParts++] = { phrase.barStart (t.bar), t.bpm };
        ++meterVersion;
    }

    renderedBpm = renderBpm();
    const auto heard = playedPhrase (played);   // under the tab the rhythms' tempos are used
    renderedTempos = heard.tempos;
    auto newEvents = std::make_shared<std::vector<gl::MidiEvent>> (gl::renderPhrase (heard, instrument, midiSettings, renderedBpm));
    auto newSetup  = std::make_shared<std::vector<gl::MidiEvent>> (gl::setupMessages (midiSettings, instrument.numStrings()));

    for (int s = 0; s < gl::kMaxStrings; ++s)
        tuningCopy[(size_t) s] = s < instrument.numStrings() ? instrument.tuning()[(size_t) s] : 0;
    stringsCopy      = instrument.numStrings();
    firstChannelCopy = midiSettings.firstChannel;
    bendRangeCopy    = midiSettings.bendRange;

    {
        const juce::SpinLock::ScopedLockType lock (eventsLock);
        std::swap (events, newEvents);
        std::swap (setup, newSetup);
        loopLength = std::max (1.0, played.lengthBeats);
    }
    // Old vectors are freed here, on the message thread, not on the audio thread.

    needSetup = true;

    if (trackerTuning != instrument.tuning())
        rebuildTracker();
}

// ---------------------------------------------------------------------------
// Live input from the UI
// ---------------------------------------------------------------------------
void GuitarLabProcessor::liveRaw (const juce::MidiMessage& m)
{
    auto copy = m;
    copy.setTimeStamp (juce::Time::getMillisecondCounterHiRes() * 0.001);
    liveCollector.addMessageToQueue (copy);
}

void GuitarLabProcessor::liveNoteOn (int string, int fret)
{
    if (! instrument.isValid ({ string, fret }))
        return;

    liveNoteOff (string); // one note per string, like a real guitar

    const int ch = midiSettings.channelForString (string);
    const int note = juce::jlimit (0, 127, instrument.noteAt ({ string, fret }));
    const int vel = (int) params.getRawParameterValue (ParamIDs::liveVelocity)->load();

    liveRaw (juce::MidiMessage::pitchWheel (ch, 8192));
    liveRaw (juce::MidiMessage::noteOn (ch, note, (juce::uint8) vel));
    liveNotes[(size_t) string] = note;
}

void GuitarLabProcessor::liveNoteOff (int string)
{
    if (string < 0 || string >= gl::kMaxStrings || liveNotes[(size_t) string] < 0)
        return;

    const int ch = midiSettings.channelForString (string);
    liveRaw (juce::MidiMessage::noteOff (ch, liveNotes[(size_t) string]));
    liveNotes[(size_t) string] = -1;
}

void GuitarLabProcessor::playTimed (const std::vector<TimedSpot>& spots)
{
    const int vel = (int) params.getRawParameterValue (ParamIDs::liveVelocity)->load();
    const juce::SpinLock::ScopedLockType lock (timedLock);
    numTimedWaiting = 0;
    for (const auto& s : spots)
        if (numTimedWaiting < kMaxTimed && instrument.isValid (s.pos))
            timedWaiting[(size_t) numTimedWaiting++] = { midiSettings.channelForString (s.pos.string),
                                                         juce::jlimit (0, 127, instrument.noteAt (s.pos)), vel, s.onMs, s.offMs };
    timedNew = true;
}

void GuitarLabProcessor::renderTimed (juce::MidiBuffer& out, int numSamples)
{
    {
        const juce::SpinLock::ScopedTryLockType lock (timedLock);
        if (lock.isLocked() && timedNew)
        {
            for (int i = 0; i < numTimed; ++i)   // the notes of the list before stop
                if (const auto& n = timedNotes[(size_t) i]; n.on && ! n.done)
                    out.addEvent (juce::MidiMessage::noteOff (n.channel, n.note), 0);
            timedNotes = timedWaiting;
            numTimed = numTimedWaiting;
            timedElapsedMs = 0.0;
            timedNew = false;
        }
    }
    if (numTimed == 0 || numSamples <= 0)
        return;
    const double msPerSample = 1000.0 / currentSampleRate, blockMs = numSamples * msPerSample;
    auto sampleOf = [&] (double ms) { return juce::jlimit (0, numSamples - 1, juce::roundToInt ((ms - timedElapsedMs) / msPerSample)); };
    bool waiting = false;
    for (int i = 0; i < numTimed; ++i)
    {
        auto& n = timedNotes[(size_t) i];
        if (! n.on && n.onMs < timedElapsedMs + blockMs)
        {
            out.addEvent (juce::MidiMessage::pitchWheel (n.channel, 8192), sampleOf (n.onMs));
            out.addEvent (juce::MidiMessage::noteOn (n.channel, n.note, (juce::uint8) n.velocity), sampleOf (n.onMs));
            n.on = true;
        }
        if (n.on && ! n.done && n.offMs < timedElapsedMs + blockMs)
        {
            out.addEvent (juce::MidiMessage::noteOff (n.channel, n.note), sampleOf (n.offMs));
            n.done = true;
        }
        waiting = waiting || ! n.done;
    }
    timedElapsedMs += blockMs;
    if (! waiting)
        numTimed = 0;
}

GuitarLabProcessor::PanelWork::AppStep GuitarLabProcessor::currentStep (int tab, const std::string* polyBefore) const
{
    PanelWork::AppStep s;
    s.phrase = gl::phraseToText (phrase);
    s.poly = polyBefore != nullptr ? *polyBefore : gl::polyToText (polyrhythm);
    s.reharm = { reharmInput, reharmKeyTonic, reharmKeyMinor, work.reharmResult, work.reharmVoicings, reharmShapes };
    s.song = gl::songToText (song);
    s.songPath = songPath;
    s.songName = songName;
    s.tab = tab;
    return s;
}

namespace
{
    bool sameReharm (const GuitarLabProcessor::PanelWork::ReharmState& a, const GuitarLabProcessor::PanelWork::ReharmState& b)
    {
        return a.input == b.input && a.keyTonic == b.keyTonic && a.keyMinor == b.keyMinor && a.voicings == b.voicings && a.shapes == b.shapes
            && std::equal (a.result.begin(), a.result.end(), b.result.begin(), b.result.end(), [] (const gl::TimedChord& x, const gl::TimedChord& y)
               { return x.chord == y.chord && x.beats == y.beats && x.substituted == y.substituted; });
    }
}

void GuitarLabProcessor::rememberStep (int tab, const std::string* polyBefore)
{
    auto s = currentStep (tab, polyBefore);
    auto& steps = work.undoSteps;
    if (! steps.empty() && steps.back().phrase == s.phrase && steps.back().poly == s.poly
        && steps.back().song == s.song && steps.back().songPath == s.songPath && sameReharm (steps.back().reharm, s.reharm))
        return;   // nothing changed since the last step
    steps.push_back (std::move (s));
    // At most 200 steps, and at most about 300 MB of them: a very long song has megabytes of notes in each (20 always stay).
    size_t bytes = 0;
    for (const auto& step : steps) bytes += step.phrase.size();
    while (steps.size() > 200 || (steps.size() > 20 && bytes > 300'000'000))
    {
        bytes -= steps.front().phrase.size();
        steps.erase (steps.begin());
    }
    work.redoSteps.clear();
}

void GuitarLabProcessor::dropLastStep()
{
    if (! work.undoSteps.empty())
        work.undoSteps.pop_back();
}

void GuitarLabProcessor::allLiveNotesOff()
{
    for (int s = 0; s < gl::kMaxStrings; ++s)
        liveNoteOff (s);
}

void GuitarLabProcessor::liveBend (int string, double semitones)
{
    if (string < 0 || string >= gl::kMaxStrings)
        return;
    const int ch = midiSettings.channelForString (string);
    liveRaw (juce::MidiMessage::pitchWheel (ch, gl::pitchBendValue (semitones, midiSettings.bendRange)));
}

void GuitarLabProcessor::startCountIn (double startBeat, bool thenRecord)
{
    // One bar of the time signature where Play starts.
    {
        const juce::SpinLock::ScopedLockType lock (meterLock);
        countInPart = meterPartOf (phrase.meterAt (phrase.barAt (startBeat)), 0.0);
        ++meterVersion;
    }
    countInStart = startBeat;
    countInRecord = thenRecord;
    countInReset = true; // the audio thread restarts its count-in clock
    countingIn = true;
}

double GuitarLabProcessor::tempoAt (double beat, double firstBpm) const
{
    const double local = loopLength > 0.0 && beat >= 0.0 ? std::fmod (beat, loopLength) : beat;
    if (const int part = gl::rhythmPartAt (audioUnder.parts.data(), audioUnder.count, local);
        part >= 0 && ! audioUnder.parts[(size_t) part].rhythm.followTempo)   // the rhythm's tempo; with Sync on the DAW's
    {
        const bool daw = params.getRawParameterValue (ParamIDs::syncToHost)->load() > 0.5f && hostBpm.load() > 0.0;
        const auto& p = audioUnder.parts[(size_t) part];
        return daw ? firstBpm : gl::polyBpmUnderPhrase (p.rhythm, local, p.start);
    }
    double bpm = firstBpm;
    for (int k = 0; k < audioNumTempoParts; ++k)
        if (audioTempoParts[(size_t) k].start <= local + 1e-9) bpm = audioTempoParts[(size_t) k].bpm;
    return bpm;
}

GuitarLabProcessor::MeterPart GuitarLabProcessor::meterPartOf (const gl::MeterChange& m, double start)
{
    // Where a bar of this time signature clicks (quarter notes from the bar start): x/4 and x/2 on every quarter,
    // 5/8, 7/8 ... on every 8th; groups set by hand (7/8 = 3+2+2), x/16 and 6/8, 9/8, 12/8 on each group.
    MeterPart p;
    p.start = start;
    p.bar = m.barBeats();
    const double unit = 4.0 / m.beatUnit;
    auto add = [&p] (double at) { if (p.numClicks < (int) p.clicks.size()) p.clicks[(size_t) p.numClicks++] = at; };
    if (m.groups.empty() && m.beatUnit <= 4)
        for (double at = 0.0; at < p.bar - 1e-9; at += 1.0) add (at);
    else if (m.groups.empty() && m.beatUnit == 8 && m.beatsPerBar % 3 != 0)
        for (int i = 0; i < m.beatsPerBar; ++i) add (i * unit);
    else
    {
        double at = 0.0;
        for (int g : m.beatGroups()) { add (at); at += g * unit; }
    }
    return p;
}

void GuitarLabProcessor::addPartClicks (ClickPlan& plan, const MeterPart* parts, int numParts, double loop,
                                        double fromBeat, double toBeat, double samplesPerBeat)
{
    // Every click in [fromBeat, toBeat): the part a beat is in, its bar there, the next click of its pattern.
    numParts = std::max (1, numParts);
    double b = fromBeat;
    while (b < toBeat && plan.count < (int) plan.at.size())
    {
        const double base = loop > 0.0 ? std::floor (b / loop + 1e-9) * loop : 0.0;
        const double local = b - base;
        int p = 0;
        while (p + 1 < numParts && parts[p + 1].start <= local + 1e-9) ++p;
        const auto& part = parts[p];
        const double partEnd = p + 1 < numParts ? parts[p + 1].start : (loop > 0.0 ? loop : 1.0e300);
        double barStart = part.start + std::floor ((local - part.start) / part.bar + 1e-9) * part.bar;
        int k = 0;
        while (k < part.numClicks && barStart + part.clicks[(size_t) k] < local - 1e-9) ++k;
        if (k >= part.numClicks) { barStart += part.bar; k = 0; }   // the next bar's first click
        const double c = barStart + (part.numClicks > 0 ? part.clicks[(size_t) k] : 0.0);
        if (c >= partEnd - 1e-9) { b = base + partEnd; continue; }   // the next part's first click
        const double at = base + c;
        if (at >= toBeat) break;
        plan.at[(size_t) plan.count] = (int) ((at - fromBeat) * samplesPerBeat);
        plan.accent[(size_t) plan.count] = k == 0;
        ++plan.count;
        b = at + 1e-6;
    }
}

void GuitarLabProcessor::renderClicks (juce::AudioBuffer<float>& audio, const ClickPlan& plan)
{
    const int numSamples = audio.getNumSamples();
    int next = 0;
    for (int i = 0; i < numSamples; ++i)
    {
        while (next < plan.count && plan.at[(size_t) next] <= i)
        {
            clickTotal = clickLeft = (int) (currentSampleRate * 0.03);
            clickFreq = plan.accent[(size_t) next] ? 1760.0 : 1100.0;
            clickPhase = 0.0;
            ++next;
        }
        if (clickLeft <= 0) continue;
        const float env = (float) clickLeft / (float) clickTotal;
        const float v = (float) std::sin (clickPhase) * 0.3f * env * env;
        clickPhase += 2.0 * juce::MathConstants<double>::pi * clickFreq / currentSampleRate;
        --clickLeft;
        for (int ch = 0; ch < audio.getNumChannels(); ++ch)
            audio.addSample (ch, i, v);
    }
}

void GuitarLabProcessor::renderCue (juce::AudioBuffer<float>& audio)
{
    // Start = one short tick, Ok = a rising "ding-ding", Problem = one low, longer tone.
    if (const int c = pendingCue.exchange (0); c != 0)
    {
        const auto ms = [this] (double m) { return (int) (currentSampleRate * m / 1000.0); };
        if (c == (int) Cue::Start)   { cueFreq = { 1320.0, 0.0 };  cueLength = { ms (45), 0 }; }
        if (c == (int) Cue::Ok)      { cueFreq = { 880.0, 1320.0 }; cueLength = { ms (80), ms (110) }; }
        if (c == (int) Cue::Problem) { cueFreq = { 262.0, 0.0 };   cueLength = { ms (220), 0 }; }
        cueTone = 0;
        cuePos = 0;
        cuePhase = 0.0;
    }

    for (int i = 0; i < audio.getNumSamples() && cueTone < 2; ++i)
    {
        const int len = cueLength[(size_t) cueTone];
        if (len <= 0 || cuePos >= len)
        {
            ++cueTone;
            cuePos = 0;
            --i; // this sample belongs to the next tone
            continue;
        }
        const float t = (float) cuePos / (float) len;
        const float env = std::min (1.0f, t * 40.0f) * (1.0f - t) * (1.0f - t); // quick attack, soft fall
        const float v = (float) std::sin (cuePhase) * 0.25f * env;
        cuePhase += 2.0 * juce::MathConstants<double>::pi * cueFreq[(size_t) cueTone] / currentSampleRate;
        ++cuePos;
        for (int ch = 0; ch < audio.getNumChannels(); ++ch)
            audio.addSample (ch, i, v);
    }
}

void GuitarLabProcessor::polyChanged()
{
    {
        const juce::SpinLock::ScopedLockType l (polyLock);
        polyShared = polyrhythm;
    }
    ++polyVersion;
    // Under the tab, its tempo is Play's: strums and vibrato are rendered again for a new one. Its bars can be the phrase's.
    const bool bars = updateRhythmBars();
    if (underParts.empty() && ! bars) return;
    const auto tempos = playedPhrase (phrase).tempos;
    if (bars || std::abs (renderBpm() - renderedBpm) > 1.0e-6
        || ! std::equal (tempos.begin(), tempos.end(), renderedTempos.begin(), renderedTempos.end(), [] (const auto& a, const auto& b)
                         { return a.bar == b.bar && std::abs (a.bpm - b.bpm) < 1.0e-6; }))
        phraseChanged();
}

void GuitarLabProcessor::setPolyPlaying (bool play)
{
    if (play)
    {
        polyChanged();
        polyRestart = true;
    }
    polyPlaying = play;
    if (! play) polyPosition = -1.0;
}

void GuitarLabProcessor::renderPolyrhythm (juce::AudioBuffer<float>& audio, juce::MidiBuffer& out, bool transport,
                                           double ppqStart, double playEnd, double bpm, bool sound)
{
    // The Polyrhythm tab's clock (in cycles): every hit lands on its exact sample, as a MIDI note and (with the
    // built-in sound on) as a hit in the audio.
    if (polyRestart.exchange (false)) { polyClock = 0.0; polyRound = 0; }

    const int numSamples = std::min (audio.getNumSamples(), (int) polyMix.size());
    if (numSamples <= 0) return;
    std::fill (polyMix.begin(), polyMix.begin() + numSamples, 0.0f);

    // Note-offs still to send. `due` = samples from this block's start.
    auto sendOffsUntil = [this, &out] (int limit, int channel, int note, int at)
    {
        for (int i = 0; i < numPolyOffs; )
        {
            auto& o = polyOffs[(size_t) i];
            const bool same = o.channel == channel && o.note == note;
            if (o.due < limit || same)
            {
                out.addEvent (juce::MidiMessage::noteOff (o.channel, o.note), std::clamp (o.due, 0, same ? at : limit - 1));
                o = polyOffs[(size_t) --numPolyOffs];
            }
            else ++i;
        }
    };

    const bool linked = audioUnder.count > 0 && transport;   // under the tab: Play's position and tempo
    polyWithPlay = linked;
    if (linked || polyPlaying.load())
    {
        const auto& p = audioPoly;
        // Follow: the tempo of Play & Write / the DAW, and its beat position while it plays. Else the tab's own clock.
        // The clock counts beats: each layer loops at its own length (the cycle, or its own), the cycle number is for
        // Speed up and Gaps.
        // Cycles are bars: when a layer plays 7/8 then 9/8 they have different lengths.
        // Loop part: outside it, or another part than before = its start. Each time round counts as a cycle.
        const double loopFrom = polyLoopStart.load(), loopTo = polyLoopEnd.load();
        const bool looping = ! linked && ! (p.followTempo && transport) && loopTo >= loopFrom + kMinPolyLoop;
        if (looping)
        {
            if (loopFrom != polyLoopFrom || loopTo != polyLoopTo)
            {
                if (polyLoopMoved.exchange (false) && polyClock >= polyLoopFrom && polyClock < polyLoopTo) polyClock += loopFrom - polyLoopFrom;
                else polyRound = 0;
            }
            if (polyClock < loopFrom - 1.0e-9 || polyClock >= loopTo - 1.0e-9) polyClock = loopFrom;
        }
        polyLoopFrom = looping ? loopFrom : 0.0;
        polyLoopTo   = looping ? loopTo : 0.0;
        polyLooping  = looping;
        const double tempo = p.followTempo || linked ? bpm : gl::polyBpmAt (p, looping ? polyRound.load() : gl::polyBarAt (p, polyClock));
        const double beatsPerSample = tempo / 60.0 / currentSampleRate;
        const double c0 = (p.followTempo && transport) || linked ? ppqStart : polyClock;
        const double c1 = c0 + numSamples * beatsPerSample;

        // Every hit in [c0, c1), in time order (a small fixed list: no allocation).
        struct Hit { int sample; int layer; int hit; bool accent; const gl::Polyrhythm* rhythm; };
        std::array<Hit, 256> hits;
        int count = 0;
        auto collect = [&] (const gl::Polyrhythm& p, double from, double to, double offset)   // offset = beats from the block's start to `from`
        {
            for (int i = 0; i < p.numLayers; ++i)
            {
                if (! gl::polyAudible (p, i)) continue;
                const auto& l = p.layers[(size_t) i];
                gl::polyForEachHit (p, i, from, to, [&] (double t, int k, long long loop, double)
                {
                    if (l.hitRest[(size_t) k] || ! gl::polyCycleSounds (p, i, looping ? polyRound.load() : gl::polyBarAt (p, t)) || count >= (int) hits.size()) return;
                    if (l.hitChance[(size_t) k] < 100)
                    {
                        if (p.rollOnce)   // rolled once: the same variation every time round
                        {
                            if (! gl::polyRolledIn (p, i, k, loop)) return;
                        }
                        else
                        {
                            polyDice = polyDice * 1664525u + 1013904223u;   // a new roll for every time it comes round
                            if ((int) ((polyDice >> 8) % 100u) >= (int) l.hitChance[(size_t) k]) return;
                        }
                    }
                    const int at = juce::jlimit (0, numSamples - 1, (int) ((offset + t - from) / beatsPerSample));
                    int j = count++;
                    for (; j > 0 && hits[(size_t) j - 1].sample > at; --j) hits[(size_t) j] = hits[(size_t) j - 1];
                    hits[(size_t) j] = { at, i, k, gl::polyAccented (p, l, k), &p };
                });
            }
        };
        if (linked)
            for (int k = 0; k < audioUnder.count; ++k)
            {
                const auto& part = audioUnder.parts[(size_t) k];
                gl::polyUnderPhrase (c0, std::min (c1, playEnd), part.start, part.end, loopLength,
                                     [&] (double from, double to, double offset) { collect (part.rhythm, from, to, offset); });
            }
        else if (looping)
        {
            // To the end of the part, then again from its start, on the exact sample.
            double at = c0;
            for (double done = 0.0; done < c1 - c0 - 1.0e-12;)
            {
                const double to = std::min (loopTo, at + (c1 - c0 - done));
                collect (p, at, to, done);
                done += to - at;
                at = to;
                if (at >= loopTo - 1.0e-9) { at = loopFrom; ++polyRound; }
            }
            polyClock = at;
        }
        else collect (p, c0, c1, 0.0);
        const float level = linked ? rhythmLevel.load() : 1.0f;

        int done = 0;
        for (int h = 0; h <= count; ++h)
        {
            const int until = h < count ? hits[(size_t) h].sample : numSamples;
            if (until > done) percussion.render (polyMix.data() + done, until - done);
            done = std::max (done, until);
            if (h == count) break;
            const auto& hit = hits[(size_t) h];
            const auto& p = *hit.rhythm;
            const auto& l = p.layers[(size_t) hit.layer];
            const float gain = level * p.volume * l.volume * (hit.accent ? 1.0f : 0.62f);
            if (sound)
                percussion.trigger (l.sound, l.note, gain);
            if (p.midiChannel >= 1 && p.midiChannel <= 16 && gain > 0.0f)
            {
                // The same note still sounding ends first; the new one lasts half its hit.
                sendOffsUntil (-1, p.midiChannel, l.note, hit.sample);
                out.addEvent (juce::MidiMessage::noteOn (p.midiChannel, l.note, (juce::uint8) juce::jlimit (1, 127, juce::roundToInt (127.0f * gain))),
                              hit.sample);
                if (numPolyOffs < (int) polyOffs.size())
                    polyOffs[(size_t) numPolyOffs++] = { p.midiChannel, l.note,
                                                         hit.sample + std::max (1, (int) (0.5 * l.hitLength[(size_t) hit.hit] * gl::polyLayerBeats (p, hit.layer) / beatsPerSample)) };
            }
        }

        if (linked)
        {
            // The Polyrhythm tab moves with the rhythm that is open there; while another one plays it waits.
            const double local = c0 - std::floor (c0 / loopLength) * loopLength;
            const int now = gl::rhythmPartAt (audioUnder.parts.data(), audioUnder.count, local);
            const double in = local - audioUnder.parts[(size_t) now].start;
            polyPosition = in < 0.0 || now != audioUnder.open ? -1.0 : in;
        }
        else
        {
            if (! looping) polyClock = c1;
            polyPosition = c0;
        }
        polyPositionMs = juce::Time::getMillisecondCounterHiRes();
        polyBeatsPerMs = beatsPerSample * currentSampleRate / 1000.0;
        polyBpmNow = tempo;
        sendOffsUntil (numSamples, -1, -1, 0);
    }
    else
    {
        percussion.stop();   // a crash would ring on for seconds
        percussion.render (polyMix.data(), numSamples);
        for (int i = 0; i < numPolyOffs; ++i) polyOffs[(size_t) i].due = 0;   // stopped: every note ends now
        sendOffsUntil (1, -1, -1, 0);
    }
    for (int i = 0; i < numPolyOffs; ++i) polyOffs[(size_t) i].due -= numSamples;

    for (int ch = 0; ch < audio.getNumChannels(); ++ch)
        audio.addFrom (ch, 0, polyMix.data(), numSamples);
}

void GuitarLabProcessor::setInternalPlaying (bool shouldPlay, double fromBeat, double stopAt)
{
    if (shouldPlay && ! internalPlaying.load())
    {
        internalPpq = std::max (0.0, fromBeat); // set before the flag, so the audio thread sees the reset
        playStopAt = stopAt;
    }
    if (! shouldPlay)
        playStopAt = -1.0;
    internalPlaying = shouldPlay;
}

// ---------------------------------------------------------------------------
// Audio thread
// ---------------------------------------------------------------------------
void GuitarLabProcessor::track (const juce::MidiMessage& m)
{
    const int ch = m.getChannel();
    if (ch < 1)
        return;

    if (m.isNoteOn())       active[(size_t) (ch - 1)].set ((size_t) m.getNoteNumber());
    else if (m.isNoteOff()) active[(size_t) (ch - 1)].reset ((size_t) m.getNoteNumber());

    const int s = ch - firstChannelCopy.load();
    if (s < 0 || s >= stringsCopy.load())
        return;

    if (m.isNoteOn())
    {
        const int fret = m.getNoteNumber() - tuningCopy[(size_t) s].load();
        soundingFret[(size_t) s] = (fret >= 0 && fret <= gl::kNumFrets) ? fret : -1;
    }
    else if (m.isNoteOff())
    {
        const int fret = m.getNoteNumber() - tuningCopy[(size_t) s].load();
        if (soundingFret[(size_t) s].load() == fret)
        {
            soundingFret[(size_t) s] = -1;
            soundingSlide[(size_t) s] = 0.0f;
        }
    }
    else if (m.isPitchWheel())
    {
        soundingBend[(size_t) s] = (float) ((m.getPitchWheelValue() - 8192) / 8192.0 * bendRangeCopy.load());
    }
}

void GuitarLabProcessor::allNotesOff (juce::MidiBuffer& out, int samplePos)
{
    for (int ch = 1; ch <= 16; ++ch)
    {
        auto& bits = active[(size_t) (ch - 1)];
        for (int n = 0; n < 128; ++n)
            if (bits.test ((size_t) n))
                out.addEvent (juce::MidiMessage::noteOff (ch, n), samplePos);
        bits.reset();
    }

    for (int s = 0; s < stringsCopy.load(); ++s)
        out.addEvent (juce::MidiMessage::pitchWheel (firstChannelCopy.load() + s, 8192), samplePos);
}

void GuitarLabProcessor::emitPhrase (juce::MidiBuffer& out, double ppqStart, double ppqEnd, double samplesPerBeat, int numSamples)
{
    const auto& list = *events;
    if (list.empty())
        return;

    // The phrase loops forever: find every loop pass that touches this block.
    double base = std::floor (ppqStart / loopLength) * loopLength;

    for (; base < ppqEnd; base += loopLength)
    {
        const double from = ppqStart - base;
        const double to   = ppqEnd - base;

        auto it = std::lower_bound (list.begin(), list.end(), from,
                                    [] (const gl::MidiEvent& e, double b) { return e.beat < b; });

        for (; it != list.end() && it->beat < to; ++it)
        {
            const int pos = juce::jlimit (0, numSamples - 1, (int) ((base + it->beat - ppqStart) * samplesPerBeat));
            out.addEvent (juce::MidiMessage (it->data, it->size), pos);
            if ((it->data[0] & 0xF0) == 0xE0)   // a pitch bend: its slide part, so the fretboard moves the dot along the string
                if (const int s = (it->data[0] & 0x0F) + 1 - firstChannelCopy.load(); s >= 0 && s < gl::kMaxStrings)
                    soundingSlide[(size_t) s] = it->slide;
        }
    }
}

void GuitarLabProcessor::processBlock (juce::AudioBuffer<float>& audio, juce::MidiBuffer& midi)
{
    const int numSamples = audio.getNumSamples();
    const int partSize = inputCopy.getNumSamples();
    if (partSize <= 0 || numSamples <= partSize)
    {
        processPart (audio, midi, 0);
        return;
    }

    // The host sent a bigger block than it said in prepareToPlay: work through it in parts that fit,
    // so no guitar input is lost and the tracker never gets more than it was prepared for.
    wholeMidi.clear();
    for (int start = 0; start < numSamples; start += partSize)
    {
        const int n = std::min (partSize, numSamples - start);
        juce::AudioBuffer<float> part (audio.getArrayOfWritePointers(), audio.getNumChannels(), start, n);
        partMidi.clear();
        partMidi.addEvents (midi, start, n, -start);
        processPart (part, partMidi, start);
        wholeMidi.addEvents (partMidi, 0, -1, start);
    }
    midi.swapWith (wholeMidi);
}

void GuitarLabProcessor::processPart (juce::AudioBuffer<float>& audio, juce::MidiBuffer& midi, int partOffset)
{
    juce::ScopedNoDenormals noDenormals;
    const int numSamples = audio.getNumSamples();

    // Keep the guitar input: the buffer is shared with the output and gets cleared next.
    const int numIn = std::min (getTotalNumInputChannels(), gl::kMaxStrings);
    const int numCopied = std::min (numSamples, inputCopy.getNumSamples());
    for (int c = 0; c < numIn; ++c)
        inputCopy.copyFrom (c, 0, audio, c, 0, numCopied);
    if (numIn > 0)
        pickClock.feed (inputCopy.getArrayOfReadPointers(), numIn, numCopied, samplesProcessed.load());

    audio.clear();

    // Lighthouse tuner (only while it is open) and calibration: the chosen input, or all inputs mixed.
    if ((tunerOn.load() || calibrating.load()) && numIn > 0)
    {
        const int chosen = (int) params.getRawParameterValue (ParamIDs::trackInput)->load() - 1; // -1 = mix
        int w = tunerWrite.load();
        for (int i = 0; i < numCopied; ++i)
        {
            float v = 0.0f;
            if (chosen >= 0 && chosen < numIn) v = inputCopy.getSample (chosen, i);
            else { for (int c = 0; c < numIn; ++c) v += inputCopy.getSample (c, i); v /= (float) numIn; }
            tunerRing[(size_t) (w & (kTunerRing - 1))] = v;
            ++w;
        }
        tunerWrite.store (w & 0x3fffffff);
    }

    // --- Where are we in time? ---
    const bool sync = params.getRawParameterValue (ParamIDs::syncToHost)->load() > 0.5f;
    double bpm = params.getRawParameterValue (ParamIDs::internalBpm)->load();
    bool hostPlaying = false;
    double hostPpq = 0.0;

    if (auto* head = getPlayHead())
    {
        if (auto pos = head->getPosition())
        {
            if (auto b = pos->getBpm())
            {
                if (sync && std::abs (*b - hostBpm.load()) > 0.5)
                {
                    hostBpm = *b;
                    triggerAsyncUpdate(); // re-render strums/vibrato at the new tempo
                }
                if (sync) bpm = *b;
            }
            hostPlaying = pos->getIsPlaying();
            if (auto p = pos->getPpqPosition()) hostPpq = *p + partOffset * bpm / (60.0 * currentSampleRate);
        }
    }

    // The time signatures for the metronome and count-in, when they changed (a try-lock: never waits).
    if (audioMeterVersion != meterVersion.load())
    {
        const juce::SpinLock::ScopedTryLockType meterTry (meterLock);
        if (meterTry.isLocked())
        {
            audioMeterParts = meterParts;
            audioNumMeterParts = numMeterParts;
            audioMeterLoop = meterLoop;
            audioCountInPart = countInPart;
            audioTempoParts = tempoParts;
            audioNumTempoParts = numTempoParts;
            audioMeterVersion = meterVersion.load();
        }
    }

    // The rhythm, when it changed (before the tempo is read: under the tab, its tempo is Play's).
    if (audioPolyVersion != polyVersion.load())
    {
        const juce::SpinLock::ScopedTryLockType polyTry (polyLock);
        if (polyTry.isLocked())
        {
            audioPoly = polyShared;
            audioPolyVersion = polyVersion.load();
        }
    }
    if (audioUnderVersion != underVersion.load())
    {
        const juce::SpinLock::ScopedTryLockType polyTry (polyLock);
        if (polyTry.isLocked())
        {
            for (int k = 0; k < underShared.count; ++k) audioUnder.parts[(size_t) k] = underShared.parts[(size_t) k];
            audioUnder.count = underShared.count;
            audioUnder.open = underShared.open;
            audioUnderVersion = underVersion.load();
        }
    }

    // --- Count-in: one bar of clicks, then Guitar Lab's own Play starts (and recording, if asked) ---
    ClickPlan clicks;
    if (countingIn.load())
    {
        if (countInReset.exchange (false)) countInClock = 0.0;
        // The tempo where Play will start (the DAW's when it plays and Sync is on).
        const double countBpm = sync && hostPlaying ? bpm : tempoAt (countInStart.load(), bpm);
        const double spb = currentSampleRate * 60.0 / std::max (1.0, countBpm);
        const double from = countInClock, to = countInClock + numSamples / spb;
        const double bar = audioCountInPart.bar;
        addPartClicks (clicks, &audioCountInPart, 1, 0.0, from, std::min (to, bar), spb);
        countInClock = to;
        int count = 0;   // the clicks heard so far (for the display)
        for (int k = 0; k < audioCountInPart.numClicks; ++k) if (audioCountInPart.clicks[(size_t) k] <= from + 1e-9) ++count;
        countInBeat = std::clamp (count, 1, 16);
        if (to >= bar)
        {
            countingIn = false;
            countInBeat = 0;
            internalPpq = countInStart.load();
            internalPlaying = true;
            if (countInRecord.load()) recordingGuitar = true;
        }
    }

    // --- Playing a selection once: Play stops at its end (Guitar Lab's own Play only) ---
    double stopAt = sync && hostPlaying ? -1.0 : playStopAt.load();
    if (internalPlaying.load() && stopAt >= 0.0 && internalPpq >= stopAt - 1e-9)
    {
        internalPlaying = false;
        playStopAt = -1.0;
        stopAt = -1.0;
    }

    // --- Loop a section (Guitar Lab's own Play only; the DAW has its own loop) ---
    if (internalPlaying.load() && ! (sync && hostPlaying) && stopAt < 0.0)
    {
        const double ls = loopStart.load(), le = loopEnd.load();
        if (le > ls + 1e-6 && (internalPpq >= le - 1e-9 || internalPpq < ls - 1e-9))
            internalPpq = ls;
    }

    bool playing = false;
    double ppqStart = 0.0;
    if (sync && hostPlaying)       { playing = true; ppqStart = hostPpq; }
    else if (internalPlaying.load()) { playing = true; ppqStart = internalPpq; }
    // Guitar Lab's own Play follows the phrase's tempo changes (the DAW's tempo rules when it plays with Sync on).
    // One tempo per audio block: a change lands within a block (a few ms).
    if (playing && ! (sync && hostPlaying)) bpm = tempoAt (ppqStart, bpm);

    const double samplesPerBeat = currentSampleRate * 60.0 / std::max (1.0, bpm);
    const double ppqEnd = ppqStart + numSamples / samplesPerBeat;
    double playEnd = ppqEnd;   // where Play stops or jumps back to the loop section's start in this block
    if (internalPlaying.load() && ! (sync && hostPlaying))
    {
        if (stopAt >= 0.0) playEnd = std::min (playEnd, stopAt);
        else if (loopEnd.load() > loopStart.load() + 1e-6) playEnd = std::min (playEnd, loopEnd.load());
    }

    if (playing && (params.getRawParameterValue (ParamIDs::metronome)->load() > 0.5f || forceClicks.load()))
        addPartClicks (clicks, audioMeterParts.data(), audioNumMeterParts, audioMeterLoop, ppqStart, ppqEnd, samplesPerBeat);

    // Keep the buffer returned by the host for the next block.
    auto& out = midiOutput;
    out.clear();

    const juce::SpinLock::ScopedTryLockType lock (eventsLock);

    // --- Setup messages first (MPE zone + bend range) ---
    if (playing && ! wasPlaying)
        needSetup = true;

    if (lock.isLocked() && needSetup.exchange (false))
        for (const auto& e : *setup)
            out.addEvent (juce::MidiMessage (e.data, e.size), 0);

    // --- Stop / jump: never leave notes hanging ---
    const bool jumped = playing && wasPlaying && std::abs (ppqStart - lastPpqEnd) > 0.05;
    if ((! playing && wasPlaying) || jumped || needAllOff.exchange (false))
        allNotesOff (out, 0);

    // --- Host input ---
    const bool thru = params.getRawParameterValue (ParamIDs::passThrough)->load() > 0.5f;
    for (const auto meta : midi)
    {
        const auto m = meta.getMessage();
        if (m.isNoteOn())       externalNotes[(size_t) m.getNoteNumber()] = true;
        else if (m.isNoteOff()) externalNotes[(size_t) m.getNoteNumber()] = false;
        if (thru)
            out.addEvent (m, meta.samplePosition);
    }

    // --- Live notes from the UI ---
    if (numSamples > 0)
        liveCollector.removeNextBlockOfMessages (out, numSamples);
    renderTimed (out, numSamples);

    // --- Guitar-to-MIDI tracking ---
    {
        // Recording clock: chosen once when recording starts. DAW / Play position if running, else a free clock.
        const bool recording = recordingGuitar.load();
        if (recording && ! wasRecording)
        {
            recordUsesTransport = playing;
            recordClock = 0.0;
        }
        wasRecording = recording;
        const double recordBase = recordUsesTransport ? ppqStart : recordClock;
        recordClock += numSamples / samplesPerBeat;

        const juce::SpinLock::ScopedTryLockType trackLock (trackerLock);
        if (trackLock.isLocked() && tracker != nullptr && tracker->mode() != gl::TrackMode::Off && numIn > 0)
        {
            const float* ptrs[gl::kMaxStrings] {};
            for (int c = 0; c < numIn; ++c)
                ptrs[c] = inputCopy.getReadPointer (c);

            const bool quiet = calibrating.load(); // the wizard listens, but nothing is sent
            tracker->process (ptrs, numIn, numCopied,
                [&] (int offset, uint8_t status, uint8_t d1, uint8_t d2)
                {
                    if (quiet)
                        return;
                    out.addEvent (juce::MidiMessage (status, d1, d2), juce::jlimit (0, numSamples - 1, offset));

                    if ((status & 0xE0) == 0x80) // note-on or note-off: for the note log
                    {
                        const auto scope = trackedFifo.write (1);
                        TrackedEvent e { samplesProcessed.load() + offset, status, d1, d2 };
                        if ((status & 0xF0) == 0x90 && d2 > 0)
                            e.pick = pickClock.pickBefore (e.sample, (juce::int64) (0.25 * currentSampleRate));
                        if (scope.blockSize1 > 0)      trackedStore[(size_t) scope.startIndex1] = e;
                        else if (scope.blockSize2 > 0) trackedStore[(size_t) scope.startIndex2] = e;
                    }

                    if (recording)
                    {
                        const auto scope = recordFifo.write (1);
                        const RecordEvent e { recordBase + offset / samplesPerBeat, recordUsesTransport, status, d1, d2 };
                        if (scope.blockSize1 > 0)      recordStore[(size_t) scope.startIndex1] = e;
                        else if (scope.blockSize2 > 0) recordStore[(size_t) scope.startIndex2] = e;
                    }
                },
                [this] (const gl::AnalysisFrame& f)
                {
                    const auto scope = frameFifo.write (1);
                    if (scope.blockSize1 > 0)      frameStore[(size_t) scope.startIndex1] = f;
                    else if (scope.blockSize2 > 0) frameStore[(size_t) scope.startIndex2] = f;
                });
        }
    }

    // --- The phrase ---
    if (playing && lock.isLocked())
    {
        emitPhrase (out, ppqStart, stopAt >= 0.0 && playing && ! (sync && hostPlaying) ? std::min (ppqEnd, stopAt) : ppqEnd,
                    samplesPerBeat, numSamples);
        playheadBeat = std::fmod (ppqStart, loopLength);
        playheadMs = juce::Time::getMillisecondCounterHiRes();
    }
    else if (! playing)
    {
        playheadBeat = -1.0;
    }

    if (internalPlaying.load() && ! (sync && hostPlaying))
        internalPpq = ppqEnd;

    wasPlaying = playing;
    lastPpqEnd = ppqEnd;

    for (const auto meta : out)
        track (meta.getMessage());

    // --- Built-in sound ---
    if (params.getRawParameterValue (ParamIDs::synthOn)->load() > 0.5f)
    {
        synth.setGain (params.getRawParameterValue (ParamIDs::synthVolume)->load());
        synth.setBrightness (params.getRawParameterValue (ParamIDs::synthTone)->load());
        synth.render (audio, out);
    }

    // --- Metronome / count-in clicks ---
    renderClicks (audio, clicks);
    renderCue (audio);
    renderPolyrhythm (audio, out, playing, ppqStart, playEnd, bpm, params.getRawParameterValue (ParamIDs::synthOn)->load() > 0.5f);

    songPlayer.render (audio);

    // --- Hear the guitar itself (mixed to mono, sent to every output channel) ---
    if (numIn > 0 && params.getRawParameterValue (ParamIDs::trackMonitor)->load() > 0.5f)
        for (int ch = 0; ch < getTotalNumOutputChannels(); ++ch)
            for (int c = 0; c < numIn; ++c)
                audio.addFrom (ch, 0, inputCopy, c, 0, numCopied, 1.0f / (float) numIn);

    samplesProcessed += numSamples;
    midi.swapWith (out);
}

// ---------------------------------------------------------------------------
// State
// ---------------------------------------------------------------------------
void GuitarLabProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = params.copyState();
    juce::ValueTree extra ("GuitarLabData");

    juce::StringArray tuning;
    for (auto n : instrument.tuning()) tuning.add (juce::String (n));
    extra.setProperty ("tuning", tuning.joinIntoString (","), nullptr);

    extra.setProperty ("phrase",  juce::String (gl::phraseToText (phrase)), nullptr);
    extra.setProperty ("trainer", juce::String (trainer.serialise()), nullptr);
    extra.setProperty ("reharmInput", reharmInput, nullptr);
    extra.setProperty ("reharmShapes", reharmShapes, nullptr);
    extra.setProperty ("reharmTonic", reharmKeyTonic, nullptr);
    extra.setProperty ("reharmMinor", reharmKeyMinor, nullptr);
    extra.setProperty ("polyrhythm", juce::String (gl::polyToText (polyrhythm)), nullptr);
    extra.setProperty ("rhythmBarsFrom", rhythmBarsFrom, nullptr);   // the Rhythm switch and its flags are in the phrase
    extra.setProperty ("rhythmLevel", rhythmLevel.load(), nullptr);

    if (const auto text = gl::songToText (song); ! text.empty())
    {
        extra.setProperty ("song", juce::String (text), nullptr);
        extra.setProperty ("songName", songName, nullptr);
        extra.setProperty ("songPath", songPath, nullptr);
    }

    juce::StringArray ks;
    for (int k : midiSettings.keyswitch) ks.add (juce::String (k));
    extra.setProperty ("keyswitches", ks.joinIntoString (","), nullptr);
    extra.setProperty ("keyswitchChannel", midiSettings.keyswitchChannel, nullptr);
    extra.setProperty ("palmMuteCC", midiSettings.palmMuteCC, nullptr);
    // While a new calibration is only being tried, the project keeps the one from before.
    extra.setProperty ("calibration", juce::String ((work.calTryBackup ? *work.calTryBackup : calibration).serialise()), nullptr);
    if (work.calOpen && work.calPage == 1) // a calibration in progress (wizard page "Running"): go on with it later
        extra.setProperty ("calibrationDraft", juce::String (work.calSession.saveDraft()), nullptr);
    extra.appendChild (uiState.createCopy(), nullptr);

    state.removeChild (state.getChildWithName ("GuitarLabData"), nullptr);
    state.appendChild (extra, nullptr);

    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, destData);
}

namespace
{
    // Parts of the state that belong to the player, not to the music: a snapshot never carries them.
    const char* const kPersonalState[] { "calibration", "calibrationDraft", "trainer" };
}

juce::String GuitarLabProcessor::snapshotText()
{
    juce::MemoryBlock block;
    getStateInformation (block);
    const auto xml = getXmlFromBinary (block.getData(), (int) block.getSize());
    if (xml == nullptr) return {};
    auto state = juce::ValueTree::fromXml (*xml);
    auto extra = state.getChildWithName ("GuitarLabData");
    for (const auto* id : kPersonalState) extra.removeProperty (id, nullptr);
    extra.removeProperty ("songPath", nullptr);   // a folder on the sender's computer: the chords travel, the file does not
    state.setProperty ("guitarLabSnapshot", 1, nullptr);
    return state.toXmlString();
}

bool GuitarLabProcessor::loadSnapshot (const juce::String& xmlText)
{
    auto incoming = juce::ValueTree::fromXml (xmlText);
    if (! incoming.isValid() || ! (bool) incoming.getProperty ("guitarLabSnapshot", false)) return false;
    auto extra = incoming.getChildWithName ("GuitarLabData");
    if (! extra.isValid()) return false;
    incoming.removeProperty ("guitarLabSnapshot", nullptr);

    // This player's own calibration and Trainer scores stay: copy them from the state as it is now.
    juce::MemoryBlock mine;
    getStateInformation (mine);
    if (const auto xml = getXmlFromBinary (mine.getData(), (int) mine.getSize()))
    {
        const auto own = juce::ValueTree::fromXml (*xml).getChildWithName ("GuitarLabData");
        for (const auto* id : kPersonalState)
        {
            if (own.hasProperty (id)) extra.setProperty (id, own.getProperty (id), nullptr);
            else                      extra.removeProperty (id, nullptr);
        }
    }

    const auto xml = incoming.createXml();
    if (xml == nullptr) return false;
    juce::MemoryBlock block;
    copyXmlToBinary (*xml, block);
    setStateInformation (block.getData(), (int) block.getSize());   // the window refreshes itself (onStateLoaded)
    return true;
}

void GuitarLabProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    auto xml = getXmlFromBinary (data, sizeInBytes);
    if (xml == nullptr)
        return;

    auto state = juce::ValueTree::fromXml (*xml);
    if (! state.isValid())
        return;

    auto extra = state.getChildWithName ("GuitarLabData");
    state.removeChild (extra, nullptr);

    // Older projects had one Speed / safety and Sensitivity for every mode: Poly starts from the same values.
    for (const auto& [shared, poly] : { std::pair { ParamIDs::trackStability, ParamIDs::trackStabilityPoly },
                                        std::pair { ParamIDs::trackSensitivity, ParamIDs::trackSensitivityPoly } })
        if (! state.getChildWithProperty ("id", poly).isValid())
            if (auto old = state.getChildWithProperty ("id", shared); old.isValid())
            {
                auto copy = old.createCopy();
                copy.setProperty ("id", poly, nullptr);
                state.appendChild (copy, nullptr);
            }
    params.replaceState (state);

    if (extra.isValid())
    {
        std::vector<int> tuning;
        for (auto& t : juce::StringArray::fromTokens (extra.getProperty ("tuning").toString(), ",", ""))
            tuning.push_back (t.getIntValue());
        instrument.setTuning (tuning);

        phrase = gl::phraseFromText (extra.getProperty ("phrase").toString().toStdString());
        trainer.setInstrument (instrument);
        trainer.deserialise (extra.getProperty ("trainer").toString().toStdString());
        reharmInput    = extra.getProperty ("reharmInput", reharmInput).toString();
        reharmShapes   = extra.getProperty ("reharmShapes", "").toString();
        reharmKeyTonic = extra.getProperty ("reharmTonic", 0);
        reharmKeyMinor = extra.getProperty ("reharmMinor", false);
        setPolyLoop (0.0, 0.0);
        polyrhythm     = extra.hasProperty ("polyrhythm") ? gl::polyFromText (extra.getProperty ("polyrhythm").toString().toStdString())
                                                          : gl::Polyrhythm();
        if (phrase.rhythms.empty() && (bool) extra.getProperty ("rhythmLinked", false))   // saved by a test build with one flag
        {
            phrase.rhythms.push_back ({ std::max (0.0, (double) extra.getProperty ("rhythmStart", 0.0)), {}, {} });
            phrase.rhythmOn = true;
        }
        rhythmBarsFrom = extra.getProperty ("rhythmBarsFrom", -2);
        rhythmLevel = juce::jlimit (0.0f, 1.5f, (float) extra.getProperty ("rhythmLevel", 1.0f));

        songPlayer.cancelJob();            // it was for the song before
        song     = gl::songFromText (extra.getProperty ("song").toString().toStdString());
        songName = extra.getProperty ("songName").toString();
        songPath = extra.getProperty ("songPath").toString();   // the Song Chords tab opens the file
        work.songSelected = -1;
        work.songProblem.clear();

        auto ks = juce::StringArray::fromTokens (extra.getProperty ("keyswitches").toString(), ",", "");
        for (int i = 0; i < ks.size() && i < (int) gl::Technique::NumTechniques; ++i)
            midiSettings.keyswitch[i] = ks[i].getIntValue();
        midiSettings.keyswitchChannel = extra.getProperty ("keyswitchChannel", 0);
        midiSettings.palmMuteCC       = extra.getProperty ("palmMuteCC", -1);
        calibration.deserialise (extra.getProperty ("calibration").toString().toStdString());
        if (extra.hasProperty ("calibrationDraft")
            && work.calSession.loadDraft (extra.getProperty ("calibrationDraft").toString().toStdString()))
        {
            work.calOpen = true;
            work.calPage = 1; // the wizard opens at the same step
        }

        // Copied into the same tree object: the panels look their part up again when the state is loaded.
        const auto ui = extra.getChildWithName ("UiState");
        uiState.copyPropertiesAndChildrenFrom (ui.isValid() ? ui : juce::ValueTree ("UiState"), nullptr);
    }

    phraseChanged();
    polyChanged();
    rebuildTracker();
    autosavedWork = workSignature();   // just loaded: nothing to save yet

    if (onStateLoaded)
        // Weak: the host may delete the plugin before this runs.
        juce::MessageManager::callAsync ([self = juce::WeakReference<GuitarLabProcessor> (this)]
                                         { if (self != nullptr && self->onStateLoaded) self->onStateLoaded(); });
}

// ---------------------------------------------------------------------------
// Autosave
// ---------------------------------------------------------------------------

juce::File& GuitarLabProcessor::recoveryFolder()
{
    static juce::File folder = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                                   .getChildFile ("Guitar Lab").getChildFile ("Recovery");
    return folder;
}

juce::String GuitarLabProcessor::workSignature() const
{
    juce::String s;
    s << gl::phraseToText (phrase) << gl::polyToText (polyrhythm) << reharmInput << gl::songToText (song);
    for (int n : instrument.tuning()) s << " " << n;
    return s;
}

void GuitarLabProcessor::autosave()
{
    const auto now = workSignature();
    if (now == autosavedWork) return;
    if (autosaveId.isEmpty())
    {
        autosaveId = juce::Uuid().toString();
        autosaveLock = std::make_unique<juce::InterProcessLock> (lockName (autosaveId));
        autosaveLock->enter (0);
        runningCopies().add (autosaveId);
    }
    juce::MemoryBlock block;
    getStateInformation (block);
    const auto xml = getXmlFromBinary (block.getData(), (int) block.getSize());
    if (xml == nullptr) return;
    const auto file = recoveryFolder().getChildFile (autosaveId + ".recovery");
    // replaceWithText writes a second file first, so a crash while saving never leaves half a copy.
    if (recoveryFolder().createDirectory() && file.replaceWithText (xml->toString(), false, false, "\n"))
        autosavedWork = now;
}

juce::File GuitarLabProcessor::findCrashedCopy()
{
    juce::File newest;
    for (const auto& file : recoveryFolder().findChildFiles (juce::File::findFiles, false, "*.recovery"))
    {
        const auto id = file.getFileNameWithoutExtension();
        if (runningCopies().contains (id)) continue;
        juce::InterProcessLock lock (lockName (id));
        if (! lock.enter (0)) continue;   // another process has it: that Guitar Lab still runs
        lock.exit();
        if (newest == juce::File() || file.getLastModificationTime() > newest.getLastModificationTime()) newest = file;
    }
    return newest;
}

bool GuitarLabProcessor::loadCrashedCopy (const juce::File& file)
{
    const auto xml = juce::XmlDocument::parse (file);
    if (xml == nullptr || xml->getChildByName ("GuitarLabData") == nullptr) return false;
    juce::MemoryBlock block;
    copyXmlToBinary (*xml, block);
    setStateInformation (block.getData(), (int) block.getSize());
    autosavedWork.clear();   // it is this Guitar Lab's work now: keep a copy of it from the start
    autosave();
    return true;
}

juce::AudioProcessorEditor* GuitarLabProcessor::createEditor()
{
    return new GuitarLabEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new GuitarLabProcessor();
}
