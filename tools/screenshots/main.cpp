// Makes the pictures for the user manual (docs/manual/img). Builds the real editor off-screen, sets up scenes and
// saves JPEG files. No window is shown and no audio device is opened.
// Build and run it with tools\make-manual-images.bat (it needs the CMake option GUITAR_LAB_SCREENSHOTS=ON).

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "Midi/TabExport.h"

#include <cctype>
#include <cmath>
#include <random>
#include <sstream>

using namespace gl;

namespace
{
    juce::File outDir;

    void pump (int ms) { juce::MessageManager::getInstance()->runDispatchLoopUntil (ms); }

    template <typename T, typename Pred>
    T* findComp (juce::Component* root, Pred pred)
    {
        for (auto* c : root->getChildren())
        {
            if (auto* t = dynamic_cast<T*> (c))
                if (pred (*t)) return t;
            if (auto* r = findComp<T> (c, pred)) return r;
        }
        return nullptr;
    }

    juce::ComboBox* comboWithItem (juce::Component* root, const juce::String& text)
    {
        return findComp<juce::ComboBox> (root, [&] (juce::ComboBox& b)
        {
            for (int i = 0; i < b.getNumItems(); ++i)
                if (b.getItemText (i) == text) return true;
            return false;
        });
    }

    juce::TextButton* button (juce::Component* root, const juce::String& text)
    {
        return findComp<juce::TextButton> (root, [&] (juce::TextButton& b) { return b.getButtonText() == text; });
    }

    juce::ToggleButton* toggle (juce::Component* root, const juce::String& text)
    {
        return findComp<juce::ToggleButton> (root, [&] (juce::ToggleButton& b) { return b.getButtonText() == text; });
    }

    void selectItem (juce::ComboBox* box, const juce::String& text)
    {
        if (box == nullptr) { std::printf ("  (combo for '%s' not found)\n", text.toRawUTF8()); return; }
        for (int i = 0; i < box->getNumItems(); ++i)
            if (box->getItemText (i) == text)
                box->setSelectedId (box->getItemId (i), juce::sendNotificationSync);
    }

    float RhythmTreeViewRow (int level) { return 46.0f + 38.0f * (float) level; }   // the middle of a row of blocks in the step editor

    void click (juce::Button* b, const char* what)
    {
        if (b == nullptr) { std::printf ("  (button '%s' not found)\n", what); return; }
        if (b->onClick) b->onClick();
    }

    // Saves a picture for the manual as JPEG (name.png -> name.jpg). crop: part of the window only.
    void writePng (const juce::Image& img, const juce::String& name, juce::Rectangle<int> crop = {})
    {
        auto file = outDir.getChildFile (name.upToLastOccurrenceOf (".", false, false) + ".jpg");
        file.deleteFile();
        juce::FileOutputStream out (file);
        juce::JPEGImageFormat jpeg;
        jpeg.setQuality (0.86f);
        jpeg.writeImageToStream (crop.isEmpty() ? img : img.getClippedImage (crop), out);
        std::printf ("saved %s\n", file.getFullPathName().toRawUTF8());
    }

    juce::Image snap (juce::Component& ed)
    {
        pump (250); // let timers update the fretboard, piano and panels
        return ed.createComponentSnapshot (ed.getLocalBounds(), true, 1.0f);
    }

    void drawTooltip (juce::Image& img, juce::Component& ed, juce::Component& target)
    {
        auto* client = dynamic_cast<juce::TooltipClient*> (&target);
        if (client == nullptr) return;
        const auto tip = client->getTooltip();
        auto& lnf = ed.getLookAndFeel();
        const auto pos = ed.getLocalPoint (&target, juce::Point<int> (target.getWidth() / 2, target.getHeight() / 2));
        const auto bounds = lnf.getTooltipBounds (tip, pos, ed.getLocalBounds());

        juce::Graphics g (img);
        g.setOrigin (bounds.getPosition());
        lnf.drawTooltip (g, tip, bounds.getWidth(), bounds.getHeight());

        // A small mouse pointer where the mouse "is".
        g.setOrigin (pos - bounds.getPosition());
        juce::Path arrow;
        arrow.startNewSubPath (0, 0); arrow.lineTo (0, 16); arrow.lineTo (4, 12); arrow.lineTo (8, 19);
        arrow.lineTo (10, 18); arrow.lineTo (6, 11); arrow.lineTo (11, 11); arrow.closeSubPath();
        g.setColour (juce::Colours::white); g.fillPath (arrow);
        g.setColour (juce::Colours::black); g.strokePath (arrow, juce::PathStrokeType (1.0f));
    }

    void setParam (GuitarLabProcessor& p, const char* id, float value)
    {
        auto* param = p.params.getParameter (id);
        param->setValueNotifyingHost (param->convertTo0to1 (value));
    }

    // Plays audio into the plugin's guitar input, block by block, letting the UI timers run.
    void feed (GuitarLabProcessor& p, const std::vector<float>& audio)
    {
        juce::AudioBuffer<float> buf (2, 512);
        for (size_t pos = 0; pos < audio.size(); pos += 512)
        {
            const int n = (int) std::min<size_t> (512, audio.size() - pos);
            buf.setSize (2, n, false, false, true);
            buf.clear();
            buf.copyFrom (0, 0, audio.data() + pos, n);
            juce::MidiBuffer midi;
            p.processBlock (buf, midi);
            pump (2);
        }
    }

    template <typename FreqFn>
    std::vector<float> pluck (double seconds, FreqFn freqAt, double amp = 0.4)
    {
        std::vector<float> out ((size_t) (seconds * 48000.0));
        double phase = 0.0;
        for (size_t i = 0; i < out.size(); ++i)
        {
            const double t = i / 48000.0;
            phase += freqAt (t) / 48000.0;
            phase -= std::floor (phase);
            out[i] = (float) ((2.0 * phase - 1.0) * amp * std::exp (-t * 1.2));
        }
        return out;
    }

    // A made-up song (C Am F G, a second of silence first), 33 s, 120 BPM.
    void writeSong (const juce::File& wav)
    {
        wav.deleteFile();
        constexpr double rate = 44100.0;
        const std::vector<std::vector<int>> chords { { 36, 48, 52, 55, 60, 64 }, { 33, 45, 52, 57, 60, 64 }, { 29, 41, 48, 53, 57, 60 }, { 31, 43, 47, 50, 55, 59 } };
        juce::AudioBuffer<float> audio (2, (int) (rate * 33.0));
        audio.clear();
        for (int b = 0; b < 64; ++b)
            for (int note : chords[(size_t) (b / 4 % 4)])
                for (int i = 0; i < 22050; ++i)
                {
                    float v = 0.0f;
                    for (int h = 1; h < 6; ++h) v += (float) (0.03 / h * std::sin (6.283185307 * 440.0 * std::pow (2.0, (note - 69) / 12.0) * h * i / rate) * std::exp (-2.0 * i / rate));
                    for (int c = 0; c < 2; ++c) audio.addSample (c, 44100 + b * 22050 + i, v);
                }
        juce::WavAudioFormat format;
        std::unique_ptr<juce::OutputStream> out = wav.createOutputStream();
        if (auto writer = format.createWriterFor (out, juce::AudioFormatWriterOptions().withSampleRate (rate).withNumChannels (2).withBitsPerSample (16)))
            writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples());
    }

    std::vector<float> silence (double seconds) { return std::vector<float> ((size_t) (seconds * 48000.0), 0.0f); }

    NoteEvent note (int string, int fret, double start, double length, Technique t = Technique::Normal)
    {
        NoteEvent n;
        n.string = string; n.fret = fret; n.start = start; n.length = length; n.technique = t;
        return n;
    }

    void buildLick (GuitarLabProcessor& p)
    {
        auto& ph = p.phrase;
        ph.clear();
        ph.lengthBeats = 16.0;

        auto bend = note (2, 7, 0.0, 1.0);          bend.bend = makeBend (BendPreset::Bend, 2.0); bend.vibrato = true; ph.notes.push_back (bend);
        ph.notes.push_back (note (1, 5, 1.0, 0.5));
        ph.notes.push_back (note (1, 8, 1.5, 0.5));
        ph.notes.push_back (note (1, 5, 2.0, 0.5, Technique::PullOff));
        ph.notes.push_back (note (2, 5, 3.0, 0.5));
        ph.notes.push_back (note (2, 7, 3.5, 0.5, Technique::HammerOn));
        auto slide = note (3, 7, 4.0, 1.0);         slide.slide = SlideType::SlideTo; slide.slideToFret = 9; ph.notes.push_back (slide);
        auto br = note (1, 8, 5.0, 1.5);            br.bend = makeBend (BendPreset::BendAndRelease, 2.0); br.vibrato = true; ph.notes.push_back (br);
        auto in = note (0, 5, 6.5, 1.5);            in.slide = SlideType::SlideInBelow; in.slideDistance = 3; ph.notes.push_back (in);
        for (int i = 0; i < 4; ++i)
        {
            auto pm = note (5, 0, 8.0 + i * 0.5, 0.5, i == 3 ? Technique::HammerOn : Technique::Normal);
            if (i == 3) pm.fret = 3;   // a palm-muted hammer-on
            pm.palmMute = true;
            ph.notes.push_back (pm);
        }

        Voicing a5 { { -1, -1, -1, 7, 7, 5 } };
        ph.addChord (a5, 10.0, 2.0, 110, true, 15.0, 120.0);

        ph.notes.push_back (note (2, 12, 12.0, 0.5, Technique::NaturalHarmonic));
        ph.notes.push_back (note (1, 12, 12.5, 0.5, Technique::NaturalHarmonic));
        auto ring = note (0, 12, 13.0, 1.0, Technique::NaturalHarmonic); ring.letRing = true; ph.notes.push_back (ring);
        ph.notes.push_back (note (3, 7, 14.0, 0.25, Technique::DeadNote));
        ph.notes.push_back (note (3, 7, 14.25, 0.25, Technique::DeadNote));
        auto pinch = note (3, 7, 14.5, 1.5, Technique::PinchHarmonic); pinch.vibrato = true; pinch.vibratoDepth = 0.6; ph.notes.push_back (pinch);

        ph.sort();
        p.phraseChanged();
    }

    void practiceStats (GuitarLabProcessor& p)
    {
        QuizFocus f;
        f.strings.assign ((size_t) p.instrument.numStrings(), true);
        f.minFret = 0; f.maxFret = 12;
        p.trainer.setFocus (f);

        std::mt19937 rng (3);
        std::uniform_real_distribution<double> u (0.0, 1.0);
        for (int i = 0; i < 600; ++i)
        {
            auto q = p.trainer.next (QuizMode::NameTheNote);
            const auto spot = q.shown[0];
            const double chance = spot.string == 3 ? 0.35 : (spot.fret > 7 ? 0.6 : 0.93); // weak on the 4th string
            const bool ok = u (rng) < chance;
            p.trainer.answerPitchClass (q, ok ? q.targetPc : q.targetPc + 1, ok ? 1.5 : 4.0);
        }
    }


    // Draws the first page of a Guitar Lab PDF (our own small set of drawing commands: paths, fills, lines, text,
    // q / Q / cm) into an image at 2 pixels per point, to check the layout and for the manual.
    juce::Image renderPdfPage (const std::string& pdf)
    {
        juce::Image img (juce::Image::RGB, 1190, 1684, true);
        juce::Graphics g (img);
        g.fillAll (juce::Colours::white);
        const auto start = pdf.find ("stream\n", pdf.find ("/Contents"));
        if (start == std::string::npos) return img;
        const auto end = pdf.find ("endstream", start);
        const std::string s = pdf.substr (start + 7, end - start - 7);

        const auto device = juce::AffineTransform (1.0f, 0.0f, 0.0f, 0.0f, -1.0f, 842.0f).scaled (2.0f);
        struct State { juce::AffineTransform ctm; float fill = 0.0f, stroke = 0.0f, width = 1.0f; bool round = false; };
        State st;
        std::vector<State> stack;
        juce::Path path;
        std::vector<std::string> args;
        std::string font = "/F1";
        float fontSize = 10.0f, tx = 0.0f, ty = 0.0f;
        auto f = [&] (size_t i) { return std::stof (args[i]); };

        for (size_t i = 0; i < s.size();)
        {
            const char ch = s[i];
            if (std::isspace ((unsigned char) ch)) { ++i; continue; }
            if (ch == '(')
            {
                std::string text;
                for (++i; i < s.size() && s[i] != ')'; ++i)
                {
                    if (s[i] == '\\') ++i;
                    text += s[i];
                }
                ++i;
                args.push_back ("(" + text);
                continue;
            }
            size_t j = i;
            while (j < s.size() && ! std::isspace ((unsigned char) s[j]) && s[j] != '(') ++j;
            const std::string tok = s.substr (i, j - i);
            i = j;
            if (tok[0] == '/' || std::isdigit ((unsigned char) tok[0]) || tok[0] == '-' || tok[0] == '.') { args.push_back (tok); continue; }

            if (tok == "q") stack.push_back (st);
            else if (tok == "Q" && ! stack.empty()) { st = stack.back(); stack.pop_back(); }
            else if (tok == "cm") st.ctm = juce::AffineTransform (f (0), f (2), f (4), f (1), f (3), f (5)).followedBy (st.ctm);
            else if (tok == "g") st.fill = f (0);
            else if (tok == "G") st.stroke = f (0);
            else if (tok == "w") st.width = f (0);
            else if (tok == "J") st.round = f (0) > 0.5f;
            else if (tok == "m") path.startNewSubPath (f (0), f (1));
            else if (tok == "l") path.lineTo (f (0), f (1));
            else if (tok == "c") path.cubicTo (f (0), f (1), f (2), f (3), f (4), f (5));
            else if (tok == "h") path.closeSubPath();
            else if (tok == "re") path.addRectangle (f (0), f (1), f (2), f (3));
            else if (tok == "f" || tok == "f*" || tok == "S")
            {
                const auto t = st.ctm.followedBy (device);
                if (tok == "S")
                {
                    g.setColour (juce::Colour::greyLevel (st.stroke));
                    g.strokePath (path, juce::PathStrokeType (st.width, juce::PathStrokeType::mitered,
                                                              st.round ? juce::PathStrokeType::rounded : juce::PathStrokeType::butt), t);
                }
                else
                {
                    path.setUsingNonZeroWinding (tok == "f");
                    g.setColour (juce::Colour::greyLevel (st.fill));
                    g.fillPath (path, t);
                }
                path.clear();
            }
            else if (tok == "Tf") { font = args[0]; fontSize = f (1); }
            else if (tok == "Td") { tx = f (0); ty = f (1); }
            else if (tok == "Tj" && ! args.empty())
            {
                const bool serif = font == "/F3" || font == "/F4" || font == "/F5" || font == "/F6";
                const int style = (font == "/F2" || font == "/F4" || font == "/F6" ? juce::Font::bold : 0)
                                | (font == "/F5" || font == "/F6" ? juce::Font::italic : 0);
                auto options = juce::FontOptions (serif ? "Times New Roman" : "Arial", 10.0f, style).withPointHeight (fontSize * 2.0f);
                auto p = juce::Point<float> (tx, ty).transformedBy (st.ctm.followedBy (device));
                g.setColour (juce::Colour::greyLevel (st.fill));
                g.setFont (juce::Font (options));
                g.drawSingleLineText (juce::String (args.back().substr (1)), juce::roundToInt (p.x), juce::roundToInt (p.y));
            }
            args.clear();
        }
        return img;
    }

    void clearSounding (GuitarLabProcessor& p)
    {
        for (auto& f : p.soundingFret) f = -1;
        for (auto& b : p.soundingBend) b = 0.0f;
    }

    // Exercise the real editor without a desktop window, sound device or user presets.
    // part: 0 = everything, 1..8 = one part (they do not need each other, so they can run at the same time, each with its
    // own output folder): 1 = Guitar -> MIDI and Play & Write, 2 = shapes and Reharm Lab, 3 = Polyrhythm, 4 = the rest, 5, 6 and 7 = more
    // random clicks on the step editor, 8 = Song Chords.
    int checkEditor (GuitarLabProcessor& proc, std::unique_ptr<juce::AudioProcessorEditor>& ed, int part)
    {
        auto runs = [part] (int which) { return part == 0 || part == which; };
        int failures = 0;
        auto check = [&] (bool ok, const char* what)
        {
            if (! ok) { ++failures; std::printf ("FAIL: %s\n", what); }
        };
        auto* root = ed.get();
        auto* tabs = findComp<juce::TabbedComponent> (root, [] (auto&) { return true; });
        ed->setSize (1100, 560);
        // 375 random clicks on the Polyrhythm tab's step editor (four series: seeds 7 .. 10).
        auto randomClicks = [] (RhythmTreeView& tree, int seed)
        {
            juce::Random rng (seed);
            const juce::ModifierKeys mods[] = {
                {}, juce::ModifierKeys (juce::ModifierKeys::shiftModifier | juce::ModifierKeys::leftButtonModifier),
                juce::ModifierKeys (juce::ModifierKeys::altModifier | juce::ModifierKeys::leftButtonModifier),
                juce::ModifierKeys (juce::ModifierKeys::shiftModifier | juce::ModifierKeys::rightButtonModifier),
                juce::ModifierKeys (juce::ModifierKeys::altModifier | juce::ModifierKeys::rightButtonModifier),
                juce::ModifierKeys (juce::ModifierKeys::ctrlModifier | juce::ModifierKeys::leftButtonModifier) };
            auto source = juce::Desktop::getInstance().getMainMouseSource();
            for (int n = 0; n < 375; ++n)
            {
                const juce::Point<float> at (rng.nextFloat() * (float) tree.getWidth(), 30.0f + 38.0f * (float) rng.nextInt (5) + 10.0f);
                const int pick = rng.nextInt (10); const auto m = mods[pick < 4 ? 1 + (pick & 1) : pick < 6 ? 0 : pick - 3 < 6 ? pick - 3 : 5];
                const auto now = juce::Time::getCurrentTime();
                juce::MouseEvent e (source, at, m, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &tree, &tree, now, at, now, 1, false);
                tree.mouseMove (e);
                tree.mouseDown (e);
                if (rng.nextInt (20) == 0) tree.zoomTo ({});
                pump (1);
                tree.setSize (tree.getWidth(), tree.heightFor());
                juce::Image img (juce::Image::ARGB, tree.getWidth(), std::max (1, tree.getHeight()), true);
                juce::Graphics g (img);
                tree.paintEntireComponent (g, false);
                juce::ignoreUnused (tree.getTooltip());
            }
        };
        auto picture = [&] (const juce::String& name)
        {
            auto* panel = tabs->getCurrentContentComponent();
            pump (80);
            auto area = panel->getLocalBounds();
            area.setHeight (juce::jmin (area.getHeight(), 600));
            writePng (panel->createComponentSnapshot (area), name + ".jpg");
            for (auto* c : panel->getChildren())
                if (c->isVisible() && (dynamic_cast<juce::Button*> (c) || dynamic_cast<juce::Slider*> (c)
                                      || dynamic_cast<juce::ComboBox*> (c)))
                    check (c->getWidth() >= 24 && panel->getLocalBounds().contains (c->getBounds()),
                           (name + " clipped control " + c->getName()).toRawUTF8());
        };
        if (runs (1))
        {
        picture ("mono");
        click (button (root, "MIDI / Sound..."), "MIDI settings");
        pump (250);
        auto* box = findComp<juce::CallOutBox> (root, [] (auto&) { return true; });
        check (box && root->getLocalBounds().contains (box->getBounds()), "MIDI settings fit inside the editor");
        if (box)
        {
            auto* view = findComp<juce::Viewport> (box, [] (auto&) { return true; });
            check (view && view->isVerticalScrollBarShown(), "short windows can scroll to the last setting");
            box->dismiss();
            pump (300);
        }
        setParam (proc, ParamIDs::trackMode, 3);
        picture ("poly");
        setParam (proc, ParamIDs::trackMode, 2);
        }
        selectItem (comboWithItem (root, "8 strings"), "8 strings");
        if (runs (1)) picture ("hex");
        setParam (proc, ParamIDs::trackMode, 1);
        if (runs (1))
        {
        tabs->setCurrentTabIndex (1);
        picture ("write");
        {
            // The curve strip: a bend up and back (fast start into the top), then a slide that ends early.
            auto* writePanel = dynamic_cast<PhrasePanel*> (tabs->getCurrentContentComponent());
            gl::NoteEvent bent;
            bent.string = 1; bent.fret = 8; bent.start = 0.0; bent.length = 2.0;
            bent.bend = { { 0.0, 0.0 }, { 0.375, 2.0, 3 }, { 0.75, 2.0, 1 }, { 1.0, 0.0, 2 } };
            gl::NoteEvent slid;
            slid.string = 2; slid.fret = 5; slid.start = 2.0; slid.length = 2.0;
            slid.slide = gl::SlideType::SlideTo; slid.slideToFret = 9; slid.slideStart = 0.25; slid.slideEnd = 0.6;
            const auto before = proc.phrase;
            proc.phrase.notes = { bent, slid };
            writePanel->refresh();
            auto* view = findComp<gl::TabView> (root, [] (auto&) { return true; });
            auto* strip = findComp<gl::CurveStrip> (root, [] (auto&) { return true; });
            check (view != nullptr && strip != nullptr && strip->isVisible() && strip->getHeight() > 100, "the curve strip is under the tab");
            if (view != nullptr && strip != nullptr)
            {
                for (int which : { 0, 1 })
                {
                    view->selected = which;
                    view->selection = { which };
                    pump (40);
                    writePng (strip->createComponentSnapshot (strip->getLocalBounds()), which == 0 ? "curve-bend.jpg" : "curve-slide.jpg");
                }
                // While playing: the playhead passes through the selected note (here 0.6 beats into the bend).
                view->selected = 0;
                view->selection = { 0 };
                proc.playheadBeat = 0.6;
                proc.playheadMs = juce::Time::getMillisecondCounterHiRes() + 1.0e6;   // no time added since the block
                pump (40);
                writePng (strip->createComponentSnapshot (strip->getLocalBounds()), "curve-playing.jpg");
                proc.playheadBeat = -1.0;
                pump (20);
                view->selected = -1;
                view->selection.clear();
            }
            proc.phrase = before;
            writePanel->refresh();
        }
        {
            // The writing settings flow into rows: at any width no control is squeezed or lies on another.
            auto* write = tabs->getCurrentContentComponent();
            for (int w : { 1100, 1500, 2000 })
            {
                ed->setSize (w, 900);
                pump (40);
                writePng (write->createComponentSnapshot (write->getLocalBounds()), "write-" + juce::String (w) + ".jpg");
                std::vector<juce::Component*> shown;
                for (auto* c : write->getChildren())
                    if (c->isVisible() && ! c->getBounds().isEmpty()
                        && (dynamic_cast<juce::Button*> (c) || dynamic_cast<juce::Slider*> (c) || dynamic_cast<juce::ComboBox*> (c)))
                        shown.push_back (c);
                for (size_t i = 0; i < shown.size(); ++i)
                {
                    check (write->getLocalBounds().contains (shown[i]->getBounds()), ("write control outside: " + shown[i]->getName()).toRawUTF8());
                    for (size_t j = i + 1; j < shown.size(); ++j)
                        check (! shown[i]->getBounds().intersects (shown[j]->getBounds()), "write controls overlap");
                }
            }
            ed->setSize (1100, 560);
            pump (40);
        }
        {
            // Tap rhythm: the count-in follows the Tempo (one bar of 4/4 = 4 beats).
            auto* tabView = findComp<TabView> (tabs->getCurrentContentComponent(), [] (auto&) { return true; });
            const auto oldPhrase = proc.phrase;
            proc.phrase.notes.clear();
            for (int i = 0; i < 4; ++i)
            {
                NoteEvent n;
                n.string = 0; n.fret = 3; n.start = 4.0 + i; n.length = 0.5;
                proc.phrase.notes.push_back (n);
            }
            proc.phraseChanged();
            juce::AudioBuffer<float> tapAudio (2, 512);
            juce::MidiBuffer tapMidi;
            for (int bpm : { 60, 180 })
            {
                setParam (proc, ParamIDs::internalBpm, (float) bpm);
                tabView->selection = { 0, 1, 2, 3 };
                tabView->selected = 0;
                click (button (root, "Tap rhythm"), "Tap rhythm");
                int blocks = 0;
                while (! proc.isInternalPlaying() && blocks < 2000) { tapAudio.clear(); tapMidi.clear(); proc.processBlock (tapAudio, tapMidi); ++blocks; }
                const double expected = 4.0 * 60.0 / bpm * 48000.0 / 512.0;
                check (std::abs (blocks - expected) < 3.0, "tap rhythm count-in follows the tempo");
                click (button (root, "Tap rhythm"), "Tap rhythm");
                pump (40);
            }
            // A new tempo typed while tapping plays at once.
            auto* tempoLabel = findComp<juce::Label> (tabs->getCurrentContentComponent(),
                                                      [] (juce::Label& l) { return l.getTooltip().startsWith ("Tempo (BPM)"); });
            tabView->cursor = 0.0;
            tempoLabel->setText ("60", juce::sendNotificationSync);
            tabView->selection = { 0, 1, 2, 3 };
            tabView->selected = 0;
            click (button (root, "Tap rhythm"), "Tap rhythm");
            for (int i = 0; i < 400; ++i) { tapAudio.clear(); tapMidi.clear(); proc.processBlock (tapAudio, tapMidi); }
            const double before = proc.playheadBeat.load();
            tempoLabel->setText ("180", juce::sendNotificationSync);
            for (int i = 0; i < 100; ++i) { tapAudio.clear(); tapMidi.clear(); proc.processBlock (tapAudio, tapMidi); }
            check (proc.isInternalPlaying() && std::abs (proc.playheadBeat.load() - before - 100 * 512 / 48000.0 * 3.0) < 0.1,
                   "tap rhythm: a tempo typed while tapping plays at once");
            click (button (root, "Tap rhythm"), "Tap rhythm");
            pump (40);
            proc.phrase = oldPhrase;
            proc.phraseChanged();
        }
        {
            // Rhythm on: the Polyrhythm tab's rhythm plays under the tab from the flag on, at its own tempo.
            const auto oldPhrase = proc.phrase;
            const auto oldRhythm = proc.polyrhythm;
            proc.phrase.clear();
            proc.phrase.lengthBeats = 16.0;
            for (int i = 0; i < 16; ++i)
            {
                NoteEvent n;
                n.string = 0; n.fret = 3; n.start = i; n.length = 0.5;
                proc.phrase.notes.push_back (n);
            }
            setParam (proc, ParamIDs::internalBpm, 120.0f);
            proc.phrase.setTempoFrom (2, 200.0, 120.0);   // waits while Rhythm is on
            proc.phraseChanged();
            proc.polyrhythm = Polyrhythm();
            polySetPulses (proc.polyrhythm, { 4 });
            proc.polyrhythm.bpm = 90.0;
            proc.polyChanged();

            auto* tabView = findComp<TabView> (root, [] (auto&) { return true; });
            auto* rhythm = toggle (root, "Rhythm");
            check (rhythm != nullptr && rhythm->isVisible(), "the Rhythm switch is there");
            tabView->playMark = 6.0;
            rhythm->setToggleState (true, juce::dontSendNotification);
            click (rhythm, "Rhythm");
            check (proc.isRhythmLinked() && std::abs (proc.rhythmStart() - 6.0) < 1.0e-9, "Rhythm starts where you last clicked");
            pump (120);
            auto* tempoLabel = findComp<juce::Label> (tabs->getCurrentContentComponent(),
                                                      [] (juce::Label& l) { return l.getTooltip().startsWith ("Tempo (BPM)"); });
            check (tempoLabel->getText() == "90", "Rhythm on: the tempo box shows the rhythm's tempo");
            picture ("rhythm-under-tab");

            // Note-ons by sample: the tab's (channel 2) and the rhythm's (channel 10).
            std::vector<int> tabOns, hitOns;
            juce::AudioBuffer<float> audio (2, 512);
            juce::MidiBuffer midi;
            auto run = [&] (int blocks)
            {
                tabOns.clear(); hitOns.clear();
                for (int b = 0; b < blocks; ++b)
                {
                    audio.clear(); midi.clear();
                    proc.processBlock (audio, midi);
                    for (const auto meta : midi)
                        if (meta.getMessage().isNoteOn())
                            (meta.getMessage().getChannel() == 10 ? hitOns : tabOns).push_back (b * 512 + meta.samplePosition);
                }
            };
            const double beat = 48000.0 * 60.0 / 90.0;   // samples
            proc.setInternalPlaying (true, 0.0);
            run ((int) (24.0 * beat / 512.0));   // 1.5 rounds of the phrase
            proc.setInternalPlaying (false);
            check (tabOns.size() == 24 && hitOns.size() == 12, "Rhythm: silent before the flag, then every hit, in both rounds");
            bool together = ! hitOns.empty(), tempoOk = tabOns.size() > 15;
            for (int h : hitOns)
                together = together && std::any_of (tabOns.begin(), tabOns.end(), [h] (int t) { return std::abs (t - h) <= 2; });
            for (size_t i = 0; i < tabOns.size(); ++i)
                tempoOk = tempoOk && std::abs (tabOns[i] - (double) i * beat) < 4.0;
            check (together, "Rhythm: its hits land on the tab's notes");
            check (tempoOk, "Rhythm: the whole tab plays at the rhythm's tempo");
            check (! hitOns.empty() && std::abs (hitOns[0] - 6.0 * beat) < 4.0, "Rhythm: the first hit is on the flag");
            run (4);

            // Started after the flag, inside a loop section: no hit twice at the jump back.
            proc.loopStart = 8.0; proc.loopEnd = 12.0;
            proc.setInternalPlaying (true, 8.0);
            run ((int) (11.5 * beat / 512.0));
            proc.setInternalPlaying (false);
            check (hitOns.size() == 12, "Rhythm: goes round with a loop section");
            proc.loopStart = 0.0; proc.loopEnd = 0.0;
            run (4);
            check (hitOns.empty(), "Rhythm: stops with Play");

            // One tempo for both tabs, and Undo.
            tempoLabel->setText ("75", juce::sendNotificationSync);
            check (std::abs (proc.polyrhythm.bpm - 75.0) < 1.0e-9 && std::abs (proc.playBpmAt (9.0) - 75.0) < 1.0e-9,
                   "Rhythm on: the tempo box sets the rhythm's tempo");
            check (std::abs (proc.params.getRawParameterValue (ParamIDs::internalBpm)->load() - 120.0f) < 0.01f, "Rhythm on: the own tempo is kept");
            // Saved with the project.
            juce::MemoryBlock saved;
            proc.getStateInformation (saved);
            proc.setRhythmLink (false, 0.0);
            check (std::abs (proc.playBpmAt (0.0) - 120.0) < 1.0e-6 && std::abs (proc.playBpmAt (9.0) - 200.0) < 1.0e-6,
                   "Rhythm off: the own tempo and tempo changes are back");
            proc.setStateInformation (saved.getData(), (int) saved.getSize());
            pump (120);
            check (proc.isRhythmLinked() && std::abs (proc.rhythmStart() - 6.0) < 1.0e-9 && rhythm->getToggleState(), "Rhythm is saved with the project");

            // Bars from: the rhythm's time signatures and groups, live, with Undo; Rhythm off = the own bars.
            {
                auto* write = findComp<PhrasePanel> (root, [] (auto&) { return true; });
                auto* from = findComp<juce::ComboBox> (root, [] (juce::ComboBox& b) { return b.getTooltip().startsWith ("Bars from"); });
                proc.polyrhythm.cycleBeats = 3.5;
                polySetPattern (proc.polyrhythm.layers[0], "1 - - 2 - 3 -");
                proc.polyChanged();
                pump (80);
                check (from != nullptr && from->getItemText (1) == "The rhythm: 7/8 (3+2+2)", "Bars from names the rhythm's bar");
                const auto own = phraseToText (proc.phrase);
                from->setSelectedId (2, juce::sendNotificationSync);
                check (proc.phrase.meterAt (2).name() == "7/8 (3+2+2)" && std::abs (proc.phrase.barStart (2) - 6.0) < 1.0e-9,
                       "Bars from: the rhythm's bars from the flag on");
                tabView->cursor = 7.0;
                write->refresh();
                auto* length = findComp<juce::ComboBox> (root, [] (juce::ComboBox& b) { return b.getItemText (0) == "1 bar"; });
                check (length != nullptr && length->getText().endsWith ("bars"), "the Length box shows any number of bars");
                picture ("rhythm-bars");
                writePng (write->createComponentSnapshot (write->getLocalBounds()), "rhythm-bars-full.jpg");
                proc.polyrhythm.cycleBeats = 2.5;
                polySetPattern (proc.polyrhythm.layers[0], "1 - 2 - -");
                proc.polyChanged();
                check (proc.phrase.meterAt (2).name() == "5/8", "Bars from: a change of the rhythm changes the bars");
                proc.setRhythmLink (true, 4.0);
                check (proc.phrase.meterAt (1).name() == "5/8", "Bars from: the bars move with the flag");
                proc.setRhythmLink (true, 6.0);
                const auto with = phraseToText (proc.phrase);
                rhythm->setToggleState (false, juce::dontSendNotification);
                click (rhythm, "Rhythm");
                auto off = proc.phrase;
                off.rhythmOn = true;   // the switch itself is part of the phrase
                check (! proc.phrase.rhythmOn && phraseToText (off) == own, "Rhythm off: the own bars are back");
                write->onUndo();
                check (phraseToText (proc.phrase) == with && proc.isRhythmLinked() && rhythm->getToggleState(), "Undo: Rhythm and its bars are back");
                write->onUndo();
                check (phraseToText (proc.phrase) == own && proc.rhythmBarsFrom == -2 && from->getSelectedId() == 1, "Undo: the own bars again");
            }

            // More rhythms: a second flag with its own rhythm and tempo; the Polyrhythm tab edits the one you open.
            {
                auto* write = findComp<PhrasePanel> (root, [] (auto&) { return true; });
                const auto before = phraseToText (proc.phrase);
                const auto firstRhythm = polyToText (proc.polyrhythm);
                Polyrhythm two;
                polySetPulses (two, { 2 });
                two.bpm = 180.0;
                tabView->playMark = 10.0;
                write->addRhythmFlag ("Chorus", polyToText (two));
                check (proc.rhythmParts().size() == 2 && std::abs (proc.playBpmAt (11.0) - 180.0) < 1.0e-9 && proc.phrase.openRhythm == 0, "Rhythms: a second flag with its own tempo");
                write->addRhythmFlag ("Again", polyToText (two));
                check (proc.rhythmParts().size() == 2, "Rhythms: one flag at a place");
                proc.setInternalPlaying (true, 0.0);
                run ((int) ((10.0 * 48000.0 * 60.0 / proc.polyrhythm.bpm + 6.0 * 48000.0 * 60.0 / 180.0) / 512.0));
                proc.setInternalPlaying (false);
                check (tabOns.size() >= 15 && tabOns.size() <= 16 && std::abs ((tabOns[13] - tabOns[12]) - 16000) < 600, "Rhythms: Play changes tempo at the second flag");
                run (4);
                tabView->cursor = 12.0;
                write->refresh();
                pump (80);
                check (tempoLabel->getText() == "180", "Rhythms: the tempo box shows the tempo at the cursor");
                tempoLabel->setText ("170", juce::sendNotificationSync);
                check (std::abs (proc.playBpmAt (11.0) - 170.0) < 1.0e-9 && polyToText (proc.polyrhythm) == firstRhythm, "Rhythms: the tempo box changes that one");
                picture ("rhythm-two-flags");

                write->openRhythmFlag (1);
                pump (60);
                check (tabs->getCurrentTabIndex() == 5 && proc.phrase.openRhythm == 1 && std::abs (proc.polyrhythm.bpm - 170.0) < 1.0e-9
                       && proc.phrase.rhythms[0].rhythm == firstRhythm, "Rhythms: a flag opens in the Polyrhythm tab");
                picture ("rhythm-open-second");
                auto* undo = button (tabs->getCurrentContentComponent(), "Undo");
                check (undo != nullptr && undo->isEnabled(), "Rhythms: opening one can be undone");
                write->onUndo();
                check (proc.phrase.openRhythm == 0 && polyToText (proc.polyrhythm) == firstRhythm, "Undo: the first one is open again");
                tabs->setCurrentTabIndex (1);
                write->openRhythmFlag (1);
                tabs->setCurrentTabIndex (1);

                // The MIDI file: the tab, and the rhythm on a second track, silent at Rhythm volume 0.
                const auto notes = rhythmNotes (proc.phrase, proc.rhythmParts(), 1.0f);
                check (! notes.empty() && notes.front().beat >= 6.0 - 1.0e-9, "Rhythms: hits for the file");
                auto tracks = [write]
                {
                    juce::MidiFile file;
                    auto* drag = findComp<DragMidiArea> (write, [] (auto&) { return true; });
                    juce::FileInputStream in (drag->makeFile());
                    file.readFrom (in);
                    return file;
                };
                auto file = tracks();
                int ons = 0;
                if (file.getNumTracks() == 2)
                    for (const auto* e : *file.getTrack (1)) ons += e->message.isNoteOn() ? 1 : 0;
                check (file.getNumTracks() == 2 && ons == (int) notes.size(), "The MIDI file has the rhythm on its own track");
                auto* level = findComp<juce::Slider> (write, [] (juce::Slider& s) { return s.getTooltip().startsWith ("Rhythm volume"); });
                check (level != nullptr && level->isVisible(), "the Rhythm volume slider is there");
                level->setValue (0.0, juce::sendNotificationSync);
                check (tracks().getNumTracks() == 1, "Rhythm volume 0: no rhythm track");
                proc.setInternalPlaying (true, 6.0);
                run (200);
                proc.setInternalPlaying (false);
                check (hitOns.empty() && ! tabOns.empty(), "Rhythm volume 0: only the tab plays");
                run (4);
                level->setValue (100.0, juce::sendNotificationSync);

                write->removeRhythmFlag (1);
                check (proc.rhythmParts().size() == 1 && polyToText (proc.polyrhythm) == firstRhythm, "Rhythms: removing the open one opens the other");
                write->removeRhythmFlag (0);
                check (! proc.isRhythmLinked() && ! rhythm->getToggleState(), "Rhythms: removing the last one turns Rhythm off");
                for (int i = 0; i < 8 && phraseToText (proc.phrase) != before; ++i) write->onUndo();
                check (phraseToText (proc.phrase) == before && polyToText (proc.polyrhythm) == firstRhythm, "Undo: back to one rhythm");
                tabs->setCurrentTabIndex (1);
            }
            // Sections: named parts, jumping, looping; the view follows Play; Space; the copy kept for a crash.
            {
                auto* write = findComp<PhrasePanel> (root, [] (auto&) { return true; });
                const auto before = phraseToText (proc.phrase);
                proc.phrase.lengthBeats = 128.0;
                proc.phraseChanged();
                write->refresh();
                write->addSection (0.5, "Intro");
                write->addSection (17.0, "Verse");
                write->addSection (66.0, "Verse");
                check (proc.phrase.sections.size() == 3 && proc.phrase.sections[2].name == "Verse 2"
                       && std::abs (proc.phrase.sections[1].at - proc.phrase.barStart (proc.phrase.barAt (17.0))) < 1.0e-9, "Sections: from the bar line, Verse 2");
                auto* view = findComp<juce::Viewport> (write, [] (juce::Viewport& v) { return (bool) v.getProperties()["tipOutside"]; });
                write->jumpToSection (2);
                const double verse2 = proc.phrase.sections[2].at;
                check (std::abs (tabView->playMark - verse2) < 1.0e-9 && view->getViewPositionX() > 0, "Sections: a click goes there");
                picture ("sections");
                write->loopSection (1);
                check (std::abs (proc.loopStart.load() - proc.phrase.sections[1].at) < 1.0e-9 && std::abs (proc.loopEnd.load() - verse2) < 1.0e-9, "Sections: loop one");
                write->jumpToSection (0);
                check (std::abs (proc.loopEnd.load() - proc.phrase.sections[1].at) < 1.0e-9, "Sections: the loop goes along");
                proc.loopStart = 0.0; proc.loopEnd = 0.0;

                view->setViewPosition (0, 0);
                write->timerTick();
                auto playedTo = [&] (double beat) { proc.playheadBeat = beat; write->timerTick(); return tabView->beatToX (beat); };
                playedTo (1.0);
                check (view->getViewPositionX() == 0, "Follow: the page stays while the line is in it");
                const double nearEnd = tabView->xToBeat ((float) view->getViewWidth() * 0.95f);
                check (playedTo (nearEnd) < (float) view->getViewWidth() * 0.3f && view->getViewPositionX() > 0, "Follow: the page turns");
                check (playedTo (0.5) >= 0.0f, "Follow: back at the start, the view too");
                view->setViewPosition (2500, 0);
                playedTo (1.0);
                playedTo (1.5);
                check (view->getViewPositionX() == 2500, "Follow: scrolled away by hand, it waits");
                proc.playheadBeat = -1.0;
                write->timerTick();
                view->setViewPosition (0, 0);

                check (! proc.isInternalPlaying() && ed->keyPressed (juce::KeyPress (juce::KeyPress::spaceKey)) && proc.isInternalPlaying(), "Space: Play");
                check (ed->keyPressed (juce::KeyPress (juce::KeyPress::spaceKey)) && ! proc.isInternalPlaying(), "Space: Stop");
                run (4);

                // Autosave: kept while this Guitar Lab runs (never offered), offered when it is from a crash.
                const auto folder = GuitarLabProcessor::recoveryFolder();
                proc.autosave();
                const auto files = folder.findChildFiles (juce::File::findFiles, false, "*.recovery");
                check (files.size() == 1 && GuitarLabProcessor::findCrashedCopy() == juce::File(), "Autosave: a copy is kept, not offered while it runs");
                const auto time = files.isEmpty() ? juce::Time() : files[0].getLastModificationTime();
                pump (30);
                proc.autosave();
                check (! files.isEmpty() && files[0].getLastModificationTime() == time, "Autosave: nothing changed, nothing written");
                const auto crashed = folder.getChildFile ("crashed.recovery");
                if (! files.isEmpty()) files[0].copyFileTo (crashed);
                check (GuitarLabProcessor::findCrashedCopy() == crashed, "Autosave: a copy from a crash is found");
                {
                    const auto other = std::make_unique<GuitarLabProcessor>();   // too big for the stack
                    check (other->loadCrashedCopy (crashed) && phraseToText (other->phrase) == phraseToText (proc.phrase)
                           && polyToText (other->polyrhythm) == polyToText (proc.polyrhythm), "Autosave: the work is back");
                    check (folder.getNumberOfChildFiles (juce::File::findFiles, "*.recovery") == 3, "Autosave: each Guitar Lab has its own copy");
                }
                check (folder.getNumberOfChildFiles (juce::File::findFiles, "*.recovery") == 2, "Autosave: closed normally, its copy is gone");
                crashed.deleteFile();

                {
                    // The longest phrase: 2048 bars from the Length box, notes on the last bars, one Undo back.
                    const auto was = phraseToText (proc.phrase);
                    selectItem (comboWithItem (root, "2048 bars"), "2048 bars");
                    check (proc.phrase.barCount() == kMaxPhraseBars, "Length: 2048 bars");
                    const double last = proc.phrase.barStart (kMaxPhraseBars - 1);
                    view->setViewPosition (view->getViewedComponent()->getWidth(), 0);
                    pump (50);
                    check (tabView->beatToX (last + 1.0) > 0.0f && tabView->beatToX (last + 1.0) < (float) view->getViewWidth()
                           && std::abs (tabView->xToBeat (tabView->beatToX (last + 1.0)) - last - 1.0) < 1.0e-3, "longest phrase: the view reaches the last bar");
                    ed->keyPressed (juce::KeyPress ('z', juce::ModifierKeys::ctrlModifier, 0));
                    pump (50);
                    check (phraseToText (proc.phrase) == was, "Length: Undo brings the old one back");

                    // A long real song (1000 bars, 8 notes each): how long one change takes.
                    proc.phrase = Phrase {};
                    proc.phrase.lengthBeats = 4000.0;
                    for (int i = 0; i < 8000; ++i)
                    {
                        NoteEvent n;
                        n.string = i % 6; n.fret = (i * 7) % 12; n.start = i * 0.5; n.length = 0.5;
                        proc.phrase.notes.push_back (n);
                    }
                    const double t0 = juce::Time::getMillisecondCounterHiRes();
                    proc.rememberStep (1);
                    proc.phraseChanged();
                    write->refresh();
                    std::printf ("   a change in a song of 1000 bars, 8000 notes: %.0f ms\n", juce::Time::getMillisecondCounterHiRes() - t0);
                    proc.dropLastStep();
                }

                proc.phrase = phraseFromText (before);
                proc.phraseChanged();
                write->refresh();
            }

            // The Polyrhythm tab runs with it, and its Stop stops Play.
            proc.setInternalPlaying (true, 7.0);
            tabs->setCurrentTabIndex (5);
            run (10);
            check (proc.isInternalPlaying() && proc.polyPosition.load() > 1.0, "Rhythm: the Polyrhythm tab follows Play");
            pump (80);
            click (findComp<juce::TextButton> (tabs->getCurrentContentComponent(),   // its text only changes on a real screen
                                               [] (juce::TextButton& b) { return b.getTooltip().startsWith ("Play / Stop"); }), "Stop");
            check (! proc.isInternalPlaying(), "Rhythm: Stop in the Polyrhythm tab stops Play");
            run (4);
            tabs->setCurrentTabIndex (1);

            proc.setRhythmLink (false, 0.0);
            proc.polyrhythm = oldRhythm;
            proc.polyChanged();
            proc.phrase = oldPhrase;
            proc.phraseChanged();
            pump (60);
        }
        }
        if (runs (2))
        {
        tabs->setCurrentTabIndex (2);
        picture ("shapes");
        tabs->setCurrentTabIndex (3);
        picture ("reharm");
        auto* panel = dynamic_cast<ReharmPanel*> (tabs->getCurrentContentComponent());
        auto* strip = findComp<ChordStrip> (panel, [] (ChordStrip& s) { return s.title.startsWith ("New chords"); });
        panel->setProgression ("Dm7 G7 Cmaj7");
        // Everything is always there: no More button.
        auto shown = [&] (const char* text)
        {
            return findComp<juce::Button> (panel, [&] (auto& b) { return b.isVisible() && b.getButtonText() == text; }) != nullptr;
        };
        for (auto* text : { "Reharmonize", "Play", "Undo", "Send to phrase", "Recommend", "Shuffle", "Tritone sub", "Reset",
                            "Add at cursor", "Root in bass", "Guitar notes" })
            check (shown (text), (juce::String ("reharm: always there: ") + text).toRawUTF8());
        check (! shown ("More") && ! shown ("Use it"), "reharm: no More button");
        // The Tonnetz is behind its switch, off at first.
        {
            auto* map = findComp<TonnetzView> (panel, [] (auto&) { return true; });
            auto* show = findComp<juce::ToggleButton> (panel, [] (auto& b) { return b.isVisible() && b.getButtonText() == "Tonnetz"; });
            check (map && show && ! show->getToggleState() && ! map->isVisible() && ! shown ("Tonnetz walk"), "reharm: the Tonnetz is hidden at first");
            if (show)
            {
                const int low = panel->getHeight();
                show->setToggleState (true, juce::dontSendNotification);
                click (show, "Tonnetz on");
                pump (40);
                check (map->isVisible() && map->getHeight() > 100 && shown ("Tonnetz walk") && panel->getHeight() > low, "reharm: the switch shows it");
            }
        }
        strip->onClick (1);
        pump (40);
        picture ("substitutions");
        auto cardFor = [&] (const juce::String& name) -> juce::TextButton*
        {
            return findComp<juce::TextButton> (panel, [&] (auto& b) { return b.isVisible() && b.getButtonText() == name && b.getTooltip().contains ("drag it up into a row"); });
        };
        auto chords = [&]
        {
            juce::StringArray names;
            for (auto& tc : strip->chords) names.add (juce::String (tc.chord.name (true)) + ":" + juce::String (tc.beats));
            return names.joinIntoString (" ");
        };
        auto is = [&] (const juce::String& want, const char* what) { check (chords() == want, (juce::String (what) + ", got " + chords()).toRawUTF8()); };
        auto* card = cardFor ("Db7");
        check (card && card->getY() > strip->getBottom() && card->getY() < strip->getBottom() + 60, "the cards are right under the chords");
        for (auto* sub : panel->getChildren())
            if (auto* b = dynamic_cast<juce::TextButton*> (sub); b && b->isVisible())
                check (! b->getButtonText().contains (">"), "no card has two chords");
        if (card)
        {
            auto mouseEvent = [] (juce::Component* c, int clicks, juce::ModifierKeys mods = {})
            {
                const auto pos = c->getLocalBounds().getCentre().toFloat();
                const auto now = juce::Time::getCurrentTime();
                return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), pos, mods, 0, 0, 0, 0, 0,
                                         c, c, now, pos, now, clicks, false);
            };
            const juce::ModifierKeys right (juce::ModifierKeys::rightButtonModifier);
            proc.prepareToPlay (48000.0, 512);
            auto heard = [&]   // the notes started since the last time
            {
                juce::AudioBuffer<float> audio (juce::jmax (proc.getTotalNumInputChannels(), proc.getTotalNumOutputChannels()), 512);
                int notes = 0;
                for (int i = 0; i < 8; ++i)
                {
                    juce::MidiBuffer midi;
                    audio.clear();
                    proc.processBlock (audio, midi);
                    for (const auto m : midi) notes += m.getMessage().isNoteOn() ? 1 : 0;
                }
                return notes;
            };
            juce::Component* target = card;
            target->mouseEnter (mouseEvent (target, 0));
            auto* shape = findComp<ShapeGrid> (panel, [] (auto& grid) { return grid.isVisible() && ! grid.clickUses; });
            check (shape && shape->shapes.size() == 1 && shape->shapes.front().numPlayed() > 0, "hover shows a playable shape");
            target->mouseExit (mouseEvent (target, 0));
            check (shape && ! shape->isVisible(), "leaving a card hides the diagram");

            // A card is pressed, dragged into a row and let go (as JUCE does it: the card first, then the panel that listens to it).
            auto* topRow = findComp<ChordStrip> (panel, [] (ChordStrip& s) { return s.title.startsWith ("Your chords"); });
            auto cardEvent = [] (juce::Component* on, juce::Point<float> p, juce::Point<float> down)
            {
                const auto now = juce::Time::getCurrentTime();
                return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), p, juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier),
                                         0, 0, 0, 0, 0, on, on, now, down, now, 1, p != down);
            };
            auto letGo = [&] (juce::Component* on, juce::Point<float> down, juce::Point<float> to)   // `to`: in the panel
            {
                const auto e = cardEvent (on, on->getLocalPoint (panel, to), down);
                on->mouseUp (e);
                panel->mouseUp (e);
            };
            auto carryTo = [&] (juce::Component* on, juce::Point<float> down, juce::Point<float> to, bool drop = true)
            {
                const auto end = on->getLocalPoint (panel, to);
                for (const auto p : { down, down + (end - down) * 0.5f, end })
                {
                    const auto e = cardEvent (on, p, down);
                    if (p == down) { on->mouseDown (e); panel->mouseDown (e); }
                    else           { on->mouseDrag (e); panel->mouseDrag (e); }
                }
                if (drop) letGo (on, down, to);
            };
            auto press = [&] (juce::Component* on, juce::Point<float> at)   // a click
            {
                const auto e = cardEvent (on, at, at);
                on->mouseDown (e);
                panel->mouseDown (e);
                const bool plays = button (panel, "Stop") != nullptr;   // then the chords of Play sound
                check (plays || heard() == 0, "a press is silent");
                on->mouseUp (e);
                panel->mouseUp (e);
            };
            auto spot = [&] (ChordStrip* s, int place)   // where to let go so that it comes before that chord (all of them: at the end)
            {
                const float x = place <= 0 ? 4.0f : place >= (int) s->chords.size() ? (float) s->getWidth() - 4.0f : (float) s->cardArea (place).getX();
                return s->getPosition().toFloat() + juce::Point<float> (x, 50.0f);
            };
            auto carry = [&] (juce::Component* on, ChordStrip* s, int place)
            {
                check (on != nullptr && s != nullptr, "a card to drag, and a row");
                if (on && s) carryTo (on, on->getLocalBounds().getCentre().toFloat(), spot (s, place));
            };
            auto plusCard = [&] { return findComp<juce::TextButton> (panel, [] (auto& b) { return b.isVisible() && b.getButtonText().startsWith ("+ "); }); };

            // A click on a card: only heard. Right click: nothing at all.
            const auto typedRow = proc.reharmInput;
            heard();
            strip->onClick (1);
            check (heard() >= 3, "a left click on a chord of the rows plays it");
            const int steps = (int) proc.work.undoSteps.size();
            for (auto button : { right })
            {
                target->mouseDown (mouseEvent (target, 1, button));
                target->mouseDrag (mouseEvent (target, 1, button));
                target->mouseUp (mouseEvent (target, 1, button));
            }
            check (heard() == 0, "a right click on a card is silent");
            const auto centre = card->getLocalBounds().getCentre().toFloat();
            press (card, centre);
            check (heard() >= 3, "a click on a card plays it");
            press (card, centre);
            is ("Dm7:4 G7:4 Cmaj7:4", "clicks on a card change nothing");
            check (heard() >= 3 && strip->selected == 1 && (int) proc.work.undoSteps.size() == steps, "but play the chord, and the chosen chord stays chosen");

            // Dragged into New chords: the cards make room, then it is in. Only that row changes.
            const int before = strip->cardArea (2).getX();
            carryTo (card, centre, spot (strip, 2), false);
            pump (400);
            is ("Dm7:4 G7:4 Cmaj7:4", "nothing changes while the card is held");
            check (strip->cardArea (2).getX() > before + 20 && topRow->cardArea (2).getX() == before, "New chords makes room for it, Your chords does not");
            writePng (panel->createComponentSnapshot (panel->getLocalBounds()), "reharm-carry.jpg");
            check (heard() == 0, "and it is silent while it is held");
            letGo (card, centre, spot (strip, 2));
            is ("Dm7:4 G7:4 Db7:4 Cmaj7:4", "let go: it is in, after G7");
            check (heard() >= 3 && strip->selected == 1 && proc.reharmInput == typedRow, "you hear it, G7 stays chosen, Your chords stay");
            check (strip->chords[2].substituted, "it is yellow");
            strip->onRightClick (1);
            is ("Dm7:4 Db7:4 Cmaj7:4", "right click the old chord: now it is swapped");
            for (int i = 0; i < 2; ++i) click (button (panel, "Undo"), "undo");
            is ("Dm7:4 G7:4 Cmaj7:4", "undo twice");

            // Let go anywhere else: nothing changes, the cards close up again.
            strip->onClick (1);
            card = cardFor ("Db7");
            const auto low = juce::Point<float> (300.0f, (float) strip->getBottom() + 60.0f);
            carryTo (card, centre, spot (strip, 1), false);
            for (auto p : { spot (topRow, 1), low })
                panel->mouseDrag (cardEvent (card, card->getLocalPoint (panel, p), centre));
            letGo (card, centre, low);
            pump (400);
            is ("Dm7:4 G7:4 Cmaj7:4", "let go outside the rows: nothing changes");
            check (strip->cardArea (2).getX() == before && topRow->cardArea (2).getX() == before && (int) proc.work.undoSteps.size() == steps, "and the rows are as before");
            carryTo (card, centre, centre + card->getPosition().toFloat() + juce::Point<float> (3.0f, 0.0f));
            is ("Dm7:4 G7:4 Cmaj7:4", "a small wobble is a click");

            // Dragged into Your chords: the row below gets it too.
            const auto into = spot (topRow, 1);
            carryTo (cardFor ("+ Bdim7"), centre, into, false);
            pump (400);
            check (strip->cardArea (1).getX() > before / 2 + 20 && strip->cardArea (1) == topRow->cardArea (1), "both rows make room");
            writePng (panel->createComponentSnapshot (panel->getLocalBounds()), "reharm-carry-top.jpg");
            letGo (cardFor ("+ Bdim7"), centre, into);
            is ("Dm7:4 Bdim7:4 G7:4 Cmaj7:4", "dropped in Your chords: below too");
            check (proc.reharmInput == "Dm7 Bdim7 G7 Cmaj7", ("Your chords have it, got " + proc.reharmInput).toRawUTF8());
            check (strip->selected == 2 && cardFor ("Db7") != nullptr, "G7 stays chosen, one place on");
            click (button (panel, "Undo"), "undo");
            is ("Dm7:4 G7:4 Cmaj7:4", "one Undo takes it out of both rows");
            check (proc.reharmInput == typedRow && strip->selected == 1, "G7 is still chosen");
            carry (cardFor ("Db7"), strip, 0);
            carry (cardFor ("Db7"), strip, 9);
            is ("Db7:4 Dm7:4 G7:4 Cmaj7:4 Db7:4", "at the front and at the end");
            for (int i = 0; i < 2; ++i) click (button (panel, "Undo"), "undo");

            // After the last chord (before the first one again): the ii, then the V, each on its own.
            strip->onClick (2);
            carry (cardFor ("+ Em7b5"), strip, 3);
            is ("Dm7:4 G7:4 Cmaj7:4 Em7b5:4", "one chord after the last one");
            strip->onClick (3);
            carry (cardFor ("+ A7b9"), strip, 4);
            is ("Dm7:4 G7:4 Cmaj7:4 Em7b5:4 A7b9:4", "the second chord of the ii-V, on its own");
            click (button (panel, "Undo"), "undo");
            is ("Dm7:4 G7:4 Cmaj7:4 Em7b5:4", "undo takes back only the last one");
            check (strip->selected == 3 && cardFor ("+ A7b9"), "undo keeps the chord chosen, with its cards");
            strip->onRightClick (3);
            is ("Dm7:4 G7:4 Cmaj7:4", "a right click deletes the chord, no other length changes");
            check (strip->selected == -1 && ! shown ("Remove") && ! shown ("Remove last"), "nothing chosen then; no Remove buttons");

            // Typed chords, one at a time: they come after the chosen chord. Nothing can be replaced directly.
            strip->onClick (2);
            auto* typeAfter = findComp<juce::TextEditor> (panel, [] (auto& e) { return e.getTooltip().startsWith ("Insert your own"); });
            check (findComp<juce::TextEditor> (panel, [] (auto& e) { return e.getTooltip().startsWith ("Replace"); }) == nullptr, "no box to replace a chord");
            if (typeAfter)
            {
                typeAfter->setText ("Fm6", false);
                typeAfter->onReturnKey();
                is ("Dm7:4 G7:4 Cmaj7:4 Fm6:4", "a typed chord comes after the last one");
                check (typeAfter->isEmpty() && strip->selected == 3, "the new chord is chosen, the box is empty again");
                typeAfter->setText ("Am D7", false);
                typeAfter->onReturnKey();
                is ("Dm7:4 G7:4 Cmaj7:4 Fm6:4", "two typed chords are refused");
                // A chord inserted early moves the others along: a click in the top row still finds its own chord.
                strip->onClick (0);
                typeAfter->setText ("Am7", false);
                typeAfter->onReturnKey();
                topRow->onClick (2);
                check (findComp<juce::Label> (panel, [] (auto& l) { return l.isVisible() && l.getText() == "After Cmaj7"; }) != nullptr,
                       "the top row's third chord is still Cmaj7 below");
            }
            else check (false, "a box for typed chords");

            // Play is on: listening to a chord or a card stops it. A typed chord goes in and Play goes on.
            const juce::KeyPress space (juce::KeyPress::spaceKey);
            check (ed->keyPressed (space) && button (panel, "Stop") != nullptr, "Space: Play");
            check (ed->keyPressed (space) && button (panel, "Stop") == nullptr, "Space: Stop");
            click (button (panel, "Play"), "play");
            strip->onClick (0);
            check (button (panel, "Stop") == nullptr && button (panel, "Play") != nullptr, "a click on a chord stops Play");
            click (button (panel, "Play"), "play");
            if (auto* ideaRow = findComp<ChordStrip> (panel, [] (ChordStrip& s) { return s.ideaCards; }))
                press (ideaRow, ideaRow->cardArea (0).getCentre().toFloat());
            check (button (panel, "Stop") == nullptr, "listening to a card stops Play");
            strip->onClick (0);
            click (button (panel, "Play"), "play");
            if (typeAfter)
            {
                typeAfter->setText ("Am7", false);
                typeAfter->onReturnKey();
            }
            check (button (panel, "Stop") != nullptr, "Play goes on when a typed chord goes in");
            click (button (panel, "Stop"), "stop");

            // Reharmonize brings another version with every press.
            panel->setProgression ("C G Am F");
            click (button (panel, "Reharmonize"), "reharmonize");
            const auto one = chords();
            click (button (panel, "Reharmonize"), "reharmonize again");
            check (chords() != one, "Reharmonize: another version with every press");

            // Next chord ideas and the Tonnetz: click = hear, drag into a row = insert. The changes made stay.
            strip->onClick (-1);
            auto* ideas = findComp<ChordStrip> (panel, [] (ChordStrip& s) { return s.ideaCards; });
            check (ideas && ideas->chords.size() == 4, "ideas for the next chord are there at once");
            if (auto* map = findComp<TonnetzView> (panel, [] (auto&) { return true; }); map && ideas)
            {
                strip->onClick (0);
                const auto row = chords();
                heard();
                const int y = ideas->getY();
                auto at = [&] (juce::Component* c, juce::Point<float> p, juce::ModifierKeys mods)
                {
                    const auto now = juce::Time::getCurrentTime();
                    c->mouseDown (juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), p, mods, 0, 0, 0, 0, 0, c, c, now, p, now, 1, false));
                };
                const auto idea = ideas->cardArea (1).getCentre().toFloat();
                at (ideas, idea, right);
                check (chords() == row && heard() == 0, "a right click on an idea does nothing");
                press (ideas, idea);
                check (chords() == row && heard() >= 3 && ideas->selected == 1, "a click on an idea plays it and changes nothing");
                check (strip->selected == 0 && ideas->getY() == y, "nothing moves under the mouse");
                const auto name = juce::String (chordNameInKey (ideas->chords[1].chord, ideas->key));
                carryTo (ideas, idea, spot (topRow, 99));
                check (chords().startsWith (row + " ") && strip->chords.size() == juce::StringArray::fromTokens (row, " ", "").size() + 1
                           && juce::String (chordNameInKey (strip->chords.back().chord, strip->key)) == name && heard() >= 3
                           && topRow->chords.size() == 5 && proc.reharmInput.endsWith (" " + name),
                       "an idea dragged to the end of Your chords: in both rows, once, the changes stay");
                check (strip->selected == 0, "the chosen chord stays chosen");
                const auto longer = chords();
                const auto middle = map->getLocalBounds().getCentre().toFloat();
                at (map, middle, right);
                check (chords() == longer && heard() == 0, "Tonnetz: a right click does nothing");
                press (map, middle);
                check (chords() == longer && heard() >= 3, "Tonnetz: a click plays the chord");
                carryTo (map, middle, spot (strip, 99));
                check (chords().startsWith (longer + " ") && heard() >= 3 && topRow->chords.size() == 5, "Tonnetz: dragged into New chords, only there");
                click (button (panel, "Undo"), "undo");
                is (longer, "undo takes the Tonnetz chord back");
                click (button (panel, "Undo"), "undo");
                is (row, "undo takes the idea back");
                // With no chords at all it goes into both rows.
                click (button (panel, "Clear all"), "clear all");
                carryTo (map, middle, spot (strip, 0));
                check (strip->chords.size() == 1 && topRow->chords.size() == 1 && strip->chords[0].beats == 4.0, "the first chord: both rows");
                for (int i = 0; i < 2; ++i) click (button (panel, "Undo"), "undo");
                is (row, "undo: as before");
            }
            else check (false, "ideas and Tonnetz");
            // Cards dragged to another place: they follow the mouse, the others make room, then all ease into place.
            {
                panel->setProgression ("C G:2 Am F");
                strip->onClick (0);
                carry (plusCard(), strip, 1);
                pump (400);   // the cards ease into place
                const auto inserted = juce::String (strip->chords[1].chord.name (true)) + ":4";
                is ("C:4 " + inserted + " G:2 Am:4 F:4", "a chord inserted after C");
                auto drag = [&] (ChordStrip* s, int from, juce::Point<float> to, bool drop = true)
                {
                    const auto now = juce::Time::getCurrentTime();
                    const auto down = s->cardArea (from).getCentre().toFloat();
                    auto event = [&] (juce::Point<float> p)
                    {
                        return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), p, juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier),
                                                 0, 0, 0, 0, 0, s, s, now, down, now, 1, p != down);
                    };
                    s->mouseDown (event (down));
                    s->mouseDrag (event (down + (to - down) * 0.5f));
                    s->mouseDrag (event (to));
                    if (drop) s->mouseUp (event (to));
                    return event (to);
                };
                auto rightEnd = [&] (ChordStrip* s) { return juce::Point<float> ((float) s->getWidth() - 3.0f, 50.0f); };
                const auto last = strip->cardArea (4);
                const auto up = drag (strip, 2, rightEnd (strip), false);
                check (strip->cardArea (2).getX() > last.getX(), "the dragged card follows the mouse");
                pump (400);
                check (strip->cardArea (4).getRight() < last.getRight() - 20, "the others make room");
                writePng (strip->createComponentSnapshot (strip->getLocalBounds()), "reharm-drag.jpg");
                strip->mouseUp (up);
                is ("C:4 " + inserted + " Am:4 F:4 G:2", "New chords: G dragged to the end, every length stays");
                const int early = strip->cardArea (4).getX();
                pump (500);
                check (early != strip->cardArea (4).getX() && strip->cardArea (4).getRight() >= strip->getWidth() - 8, "it eases into its place");
                check (strip->selected == 4 && proc.reharmInput == "C G:2 Am F", "it stays chosen, the top row does not change");
                click (button (panel, "Undo"), "undo");
                is ("C:4 " + inserted + " G:2 Am:4 F:4", "undo of the move");
                auto* top = findComp<ChordStrip> (panel, [] (ChordStrip& s) { return s.title.startsWith ("Your chords"); });
                drag (top, 0, rightEnd (top));
                check (proc.reharmInput == "G:2 Am F C", ("Your chords: C dragged to the end, got " + proc.reharmInput).toRawUTF8());
                is ("G:2 Am:4 F:4 C:4 " + inserted, "below, C goes along with the chord inserted after it");
                pump (400);
                drag (top, 3, { 3.0f, 50.0f });
                check (proc.reharmInput == "C G:2 Am F", "and back to the front");
                is ("C:4 " + inserted + " G:2 Am:4 F:4", "below too");
                pump (400);
                drag (top, 1, top->cardArea (1).getCentre().toFloat() + juce::Point<float> (3.0f, 0.0f));
                check (proc.reharmInput == "C G:2 Am F", "a small wobble moves nothing");
                // Right click = delete. Top row: the chord below goes too, an inserted one stays. Bottom row: only there.
                strip->onClick (4);
                heard();
                top->mouseDown (mouseEvent (top, 1, right));
                check (proc.reharmInput == "C G:2 F", ("right click deletes Am in the top row, got " + proc.reharmInput).toRawUTF8());
                is ("C:4 " + inserted + " G:2 F:4", "and below");
                check (strip->selected == 3 && heard() == 0, "F stays chosen, nothing sounds");
                strip->onRightClick (0);
                is (inserted + " G:2 F:4", "right click in New chords deletes C there");
                check (proc.reharmInput == "C G:2 F", "Your chords stay");
                top->onClick (2);
                check (findComp<juce::Label> (panel, [] (auto& l) { return l.isVisible() && l.getText() == "After F"; }) != nullptr, "the top row still finds its chord below");
                for (int i = 0; i < 2; ++i) click (button (panel, "Undo"), "undo");
                is ("C:4 " + inserted + " G:2 Am:4 F:4", "undo brings both back");
                for (int i = 0; i < 4; ++i) top->onRightClick (0);
                check (proc.reharmInput.isEmpty() && strip->chords.size() <= 1, "every chord can be deleted");

                // A box drawn over the cards marks them; Backspace deletes them all, in one Undo step.
                panel->setProgression ("C G Am F");
                strip->onClick (0);
                carry (plusCard(), strip, 1);
                pump (400);   // the cards ease into place
                const auto five = chords();
                auto box = [&] (juce::Component* on, juce::Point<float> down, juce::Point<float> to, bool drop = true)
                {
                    // As JUCE does it: the component first, then the panel that listens to it.
                    const auto now = juce::Time::getCurrentTime();
                    auto event = [&] (juce::Point<float> p)
                    {
                        return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), p, juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier),
                                                 0, 0, 0, 0, 0, on, on, now, down, now, 1, p != down);
                    };
                    auto send = [&] (void (juce::Component::*what) (const juce::MouseEvent&), juce::Point<float> p)
                    {
                        if (on != panel) (on->*what) (event (p));
                        (panel->*what) (event (p));
                    };
                    send (&juce::Component::mouseDown, down);
                    send (&juce::Component::mouseDrag, to);
                    if (drop) send (&juce::Component::mouseUp, to);
                };
                const juce::KeyPress backspace (juce::KeyPress::backspaceKey), del (juce::KeyPress::deleteKey), escape (juce::KeyPress::escapeKey);
                auto inTop = [&] (int card) { return top->cardArea (card).getCentre().toFloat(); };
                check (! panel->keyPressed (backspace) && chords() == five, "Backspace without a box does nothing");
                box (top, { inTop (1).x, 6.0f }, inTop (2), false);   // from the title line down over G and Am
                check (top->marked == std::set<int> { 1, 2 } && strip->marked.empty() && strip->selected < 0, "the box marks G and Am");
                writePng (panel->createComponentSnapshot (panel->getLocalBounds()), "reharm-box.jpg");
                box (top, { inTop (1).x, 6.0f }, inTop (2));
                check (panel->keyPressed (escape) && top->marked.empty() && proc.reharmInput == "C G Am F", "Esc lets go");
                box (top, { inTop (1).x, 6.0f }, inTop (2));
                check (panel->keyPressed (backspace) && proc.reharmInput == "C F", ("Backspace deletes them, got " + proc.reharmInput).toRawUTF8());
                check (strip->chords.size() == 3 && top->marked.empty(), ("their chords below go too, the inserted one stays, got " + chords()).toRawUTF8());
                click (button (panel, "Undo"), "undo");
                check (proc.reharmInput == "C G Am F" && chords() == five, "one Undo brings all of them back");
                // From the panel below the rows, up over New chords only.
                const auto below = strip->getBounds().getBottomLeft().toFloat() + juce::Point<float> (2.0f, 3.0f);
                box (panel, below, (strip->getPosition() + strip->cardArea (1).getCentre()).toFloat());
                check (strip->marked == std::set<int> { 0, 1 } && top->marked.empty(), "a box from below marks New chords");
                strip->onRightClick (1);
                check (strip->chords.size() == 3 && proc.reharmInput == "C G Am F", "right click on a marked card deletes all marked ones");
                box (panel, below, (strip->getPosition() + juce::Point<int> (strip->getWidth() - 4, 40)).toFloat());
                check (strip->marked.size() == 3 && panel->keyPressed (del) && strip->chords.size() == 1, "New chords keeps one chord");
                box (panel, below, (top->getPosition() + juce::Point<int> (top->getWidth() - 4, 40)).toFloat());
                check (top->marked.size() == 4 && strip->marked.size() == 1, "a box over both rows");
                check (panel->keyPressed (del) && proc.reharmInput.isEmpty() && strip->chords.empty() && top->chords.empty(), "it deletes both rows");
                for (int i = 0; i < 3; ++i) click (button (panel, "Undo"), "undo");
                check (chords() == five, "undo: all back");
                // A drag on a card still moves the card.
                box (top, inTop (0), rightEnd (top));
                check (proc.reharmInput == "G Am F C" && top->marked.empty(), "a drag on a card moves it, no box");
                click (button (panel, "Undo"), "undo");
                pump (400);

                // The rows: silent while a chord is held, heard when it is let go.
                pump (400);
                heard();
                const auto away = drag (top, 0, rightEnd (top), false);
                check (heard() == 0, "a chord dragged in the row is silent");
                top->mouseUp (away);
                check (heard() >= 3 && proc.reharmInput == "G Am F C", "it sounds where it is dropped");
                click (button (panel, "Undo"), "undo");
                pump (400);
                heard();
                drag (top, 1, top->cardArea (1).getCentre().toFloat() + juce::Point<float> (2.0f, 0.0f));
                check (heard() >= 3 && top->selected == 1, "a click plays the chord and chooses it");
                pump (400);

                // Copy and paste.
                const juce::KeyPress copy ('c', juce::ModifierKeys::commandModifier, 0), paste ('v', juce::ModifierKeys::commandModifier, 0);
                const auto names = [&] { juce::StringArray all; for (auto& tc : strip->chords) all.add (juce::String (tc.chord.name (true))); return all.joinIntoString (" "); };
                const auto extra = juce::String (strip->chords[1].chord.name (true));
                strip->onClick (-1);
                check (! ed->keyPressed (copy) && ! ed->keyPressed (paste), "nothing chosen, nothing copied");
                box (top, { inTop (1).x, 6.0f }, inTop (2));
                check (panel->keyPressed (copy) && top->marked.size() == 2, "Ctrl + C: G and Am");
                check (ed->keyPressed (paste) && proc.reharmInput == "C G Am G Am F", ("Ctrl + V puts them in after the marked ones, got " + proc.reharmInput).toRawUTF8());
                check (names() == "C " + extra + " G Am G Am F", ("below too, got " + names()).toRawUTF8());
                check (top->marked == std::set<int> { 3, 4 } && strip->marked == std::set<int> { 4, 5 }, "the pasted chords are marked");
                writePng (panel->createComponentSnapshot (panel->getLocalBounds()), "reharm-paste.jpg");
                check (panel->keyPressed (paste) && proc.reharmInput == "C G Am G Am G Am F", "once more: after them");
                click (button (panel, "Undo"), "undo");
                click (button (panel, "Undo"), "undo");
                check (proc.reharmInput == "C G Am F" && chords() == five, "one Undo for each paste");
                // C with the chord inserted after it, from both rows, to the end.
                box (panel, (top->getPosition() + juce::Point<int> (20, 6)).toFloat(), (strip->getPosition() + strip->cardArea (1).getCentre()).toFloat());
                check (top->marked == std::set<int> { 0, 1 } && strip->marked == std::set<int> { 0, 1 } && panel->keyPressed (copy), "a box over both rows is copied");
                strip->onClick (-1);
                panel->keyPressed (escape);
                const auto copied = top->marked.size();
                panel->keyPressed (paste);
                check (copied == 0 && proc.reharmInput == "C G Am F C G" && names() == "C " + extra + " G Am F C " + extra + " G", ("no chord chosen: at the end, got " + names() + " / " + proc.reharmInput).toRawUTF8());
                top->onRightClick (4);
                click (button (panel, "Undo"), "undo");
                click (button (panel, "Undo"), "undo");
                // One clicked chord, and New chords only.
                strip->onClick (4);
                check (panel->keyPressed (copy), "the clicked chord is copied");
                strip->onClick (0);
                panel->keyPressed (paste);
                check (names() == "C F " + extra + " G Am F" && proc.reharmInput == "C G Am F" && strip->chords[1].substituted, ("New chords: only there, got " + names()).toRawUTF8());
                top->onClick (1);
                panel->keyPressed (paste);
                check (proc.reharmInput == "C G F Am F" && names() == "C F " + extra + " G F Am F", ("from New chords to Your chords, got " + proc.reharmInput + " / " + names()).toRawUTF8());
                for (int i = 0; i < 2; ++i) click (button (panel, "Undo"), "undo");
                check (proc.reharmInput == "C G Am F" && chords() == five, "undo: as before");
                // An own fingering goes along.
                for (gl::FretPos p : { gl::FretPos { 4, 3 }, gl::FretPos { 3, 2 }, gl::FretPos { 2, 0 } })
                {
                    panel->fretPressed (p, juce::ModifierKeys (juce::ModifierKeys::shiftModifier | juce::ModifierKeys::leftButtonModifier));
                    panel->fretReleased();
                }
                panel->timerTick();
                const auto own = panel->topShape (4).frets;
                top->onClick (4);
                panel->keyPressed (copy);
                top->onClick (0);
                panel->keyPressed (paste);
                check (proc.reharmInput == "C C G Am F C" && panel->topShape (1).frets == own && panel->topShape (0).frets != own, "the copy has the same fingering");
                click (button (panel, "Undo"), "undo");
                click (button (panel, "Undo"), "undo");
                check (chords() == five, "undo: the copy and the chord are gone");

                click (button (panel, "Play"), "play");
                click (button (panel, "Clear all"), "clear all");
                check (proc.reharmInput.isEmpty() && strip->chords.empty() && top->chords.empty() && button (panel, "Stop") == nullptr, "Clear all: both rows are empty");
                writePng (panel->createComponentSnapshot (panel->getLocalBounds()), "reharm-empty.jpg");
                click (button (panel, "Undo"), "undo");
                check (proc.reharmInput == "C G Am F" && chords() == five, "Clear all: one Undo brings everything back");
                panel->setProgression ("C G Am F");
                click (button (panel, "Reharmonize"), "reharmonize");
                strip->onClick (-1);
                pump (60);
            }

            // Shift + click on the neck: letting go of Shift adds the chord (the editor's timer sees that no Shift is held).
            {
                const auto row = chords();
                const juce::ModifierKeys shift (juce::ModifierKeys::shiftModifier | juce::ModifierKeys::leftButtonModifier), plain (juce::ModifierKeys::leftButtonModifier);
                auto press = [&] (int string, int fret, double slide = 0.0)
                {
                    panel->fretPressed ({ string, fret }, shift);
                    if (slide != 0.0) panel->fretDragged ({ string, fret }, slide);
                    panel->fretReleased();
                };
                auto shape = [&] { return juce::String (gl::voicingToText (panel->topShape ((int) strip->chords.size() - 1))); };
                panel->fretPressed ({ 1, 1 }, plain);
                panel->fretReleased();
                panel->timerTick();
                is (row, "a click without Shift only sounds");
                strip->onClick (0);   // a chord on the neck, and Play on
                click (button (panel, "Play"), "play");
                check (panel->marks().size() > 2 && ! panel->chordLayer().empty(), "the neck and the piano show the chord");
                press (4, 3);
                check (button (panel, "Stop") == nullptr, "Shift + click stops Play");
                check (panel->marks().size() == 1 && panel->chordLayer().empty(), "Shift + click: only the chosen note is on the neck");
                press (3, 2); press (2, 0); press (1, 1);
                check (panel->marks().size() == 4, "4 notes chosen, 4 on the neck");
                panel->timerTick();
                is (row + " C:4", "Shift + clicks: C");
                {
                    std::set<std::pair<int, int>> onNeck, wanted;
                    for (const auto& m : panel->marks()) onNeck.insert ({ m.pos.string, m.pos.fret });
                    for (auto p : panel->topShape ((int) strip->chords.size() - 1).positions()) wanted.insert ({ p.string, p.fret });
                    check (onNeck == wanted, "then the neck shows the chord just added");
                }
                strip->onClick (-1);
                check (shape().endsWith ("x3201x"), ("the chord keeps the clicked notes, got " + shape()).toRawUTF8());
                // Am at the 5th fret; its A on the high string slides down to G: Am, then Am7 (or C6).
                press (5, 5); press (4, 7); press (3, 7); press (2, 5); press (1, 5); press (0, 5, -2.0);
                panel->timerTick();
                check (chords().startsWith (row + " C:4 Am:4 Am7") && strip->chords.back().beats == 4.0, ("a slide in the chord adds the second chord too, got " + chords()).toRawUTF8());
                check (gl::Voicing { strip->chords.back().frets }.lowestFrettedFret() >= 3, ("it stays at its place on the neck, got " + shape()).toRawUTF8());
                // One note taken out again: no chord, nothing is added.
                const auto three = chords();
                press (4, 3); press (4, 3);
                panel->timerTick();
                is (three, "a second Shift + click takes the note out");

                // Its other fingerings: a click = use and hear. They stay after a project was saved and opened.
                strip->onClick ((int) strip->chords.size() - 2);
                auto* others = findComp<ShapeGrid> (panel, [&] (ShapeGrid& s) { return s.isVisible() && s.clickUses; });
                check (others && others->shapes.size() >= 6 && others->selected >= 0, "the chosen chord shows its other fingerings");
                if (others)
                {
                    const int other = others->selected == 0 ? 1 : 0;
                    const auto wanted = others->shapes[(size_t) other];
                    const auto now = strip->chords[strip->chords.size() - 2].frets;
                    heard();
                    others->mouseDown (mouseEvent (others, 1, right));
                    check (heard() == 0 && strip->chords[strip->chords.size() - 2].frets == now, "a right click on a fingering does nothing");
                    others->onClick (other);
                    check (strip->chords[strip->chords.size() - 2].frets == wanted.frets && heard() >= 3, "a click uses it and plays it");
                    is (three, "the chords stay the same");
                    writePng (panel->createComponentSnapshot (panel->getLocalBounds()), "reharm-shapes.jpg");
                    juce::MemoryBlock saved;
                    proc.getStateInformation (saved);
                    GuitarLabProcessor again;
                    again.setStateInformation (saved.getData(), (int) saved.getSize());
                    check (again.reharmShapes == proc.reharmShapes && proc.reharmShapes.containsAnyOf ("0123456789"), "the fingerings are saved with the project");
                    click (button (panel, "Undo"), "undo");
                    check (strip->chords[strip->chords.size() - 2].frets == now, "undo brings the fingering back");
                }
                for (int i = 0; i < 3; ++i) click (button (panel, "Undo"), "undo");
                is (row, "undo takes the three chords back, one by one");

                // Exactly the clicked frets, also when a chord note is missing (C E Bb), when the name has a comma (C(b9,no3)) and
                // when the notes have no name at all (C.E, C.E.A#.B). Beside it: the shape most guitarists use.
                {
                    using Spots = std::vector<std::pair<int, int>>;   // string, fret
                    struct Case { const char* name; Spots spots; const char* suggested; };
                    for (const auto& [name, spots, suggested] : { Case { "C", { { 4, 3 }, { 3, 2 }, { 2, 0 } }, "x32010" },
                                                                  Case { "C7", { { 4, 3 }, { 3, 2 }, { 2, 3 } }, "" },
                                                                  Case { "C", { { 5, 8 }, { 3, 10 }, { 2, 9 }, { 1, 8 } }, "" },
                                                                  Case { "", { { 4, 3 }, { 3, 2 }, { 1, 3 } }, "" },
                                                                  Case { "C(b9,no3)", { { 4, 3 }, { 3, 5 }, { 2, 6 } }, "" },
                                                                  Case { "C.E", { { 4, 3 }, { 3, 2 } }, "" },
                                                                  Case { "", { { 4, 3 }, { 3, 2 }, { 2, 3 }, { 1, 0 } }, "" } })
                    {
                        std::vector<int> wanted ((size_t) proc.instrument.numStrings(), gl::kMuted);
                        for (auto [s, f] : spots) { press (s, f); wanted[(size_t) s] = f; }
                        const auto count = strip->chords.size();
                        panel->timerTick();
                        const auto got = juce::String (strip->chords.back().chord.name());
                        const auto what = got + " " + juce::String (gl::voicingToText (gl::Voicing { wanted })) + ", got " + shape();
                        printf ("   chord from the neck: %s\n", what.toRawUTF8());
                        check (strip->chords.size() == count + 1 && (*name == 0 || got == name), ("a chord is added: " + what).toRawUTF8());
                        check (panel->topShape ((int) count).frets == wanted, ("kept as clicked: " + what).toRawUTF8());
                        strip->onClick ((int) count);
                        auto* cards = findComp<ShapeGrid> (panel, [] (ShapeGrid& s) { return s.isVisible() && s.clickUses; });
                        check (cards && cards->selected == 0 && cards->shapes[0].frets == wanted && cards->kinds[0] == "Your fingering",
                               ("its diagram is first and lit: " + what).toRawUTF8());
                        if (cards && *suggested != 0)
                        {
                            check (cards->kinds[1] == "Suggested" && juce::String (gl::voicingToText (cards->shapes[1])).endsWith (suggested), "then the suggested shape");
                            writePng (panel->createComponentSnapshot (panel->getLocalBounds()), "reharm-yours.jpg");
                            const auto other = cards->shapes[1].frets;
                            cards->onClick (1);
                            check (panel->topShape ((int) count).frets == other && cards->selected == 1 && cards->shapes[0].frets == wanted, "the suggested shape in use, yours is still there");
                            juce::MemoryBlock saved;
                            proc.getStateInformation (saved);
                            auto again = std::make_unique<GuitarLabProcessor>();   // not on the stack: it is big
                            again->setStateInformation (saved.getData(), (int) saved.getSize());
                            check (again->reharmShapes == proc.reharmShapes && proc.reharmShapes.containsChar ('/'), "both are saved with the project");
                            cards->onClick (0);
                            check (panel->topShape ((int) count).frets == wanted, "and back to yours");
                            click (button (panel, "Undo"), "undo");
                            click (button (panel, "Undo"), "undo");
                        }
                        click (button (panel, "Undo"), "undo");
                    }
                    is (row, "undo takes the chords from the neck back");
                    press (4, 3); press (2, 5);
                    panel->timerTick();
                    is (row, "one note twice is no chord");

                    // Many chords: no limit.
                    juce::StringArray many;
                    for (int i = 0; i < 200; ++i) many.add (i % 2 ? "G7" : "Cmaj7");
                    panel->setProgression (many.joinIntoString (" ").toStdString());
                    check (strip->chords.size() == 200, "200 chords fit");
                    many.removeRange (24, 200);
                    panel->setProgression (many.joinIntoString (" ").toStdString());
                    writePng (panel->createComponentSnapshot (panel->getLocalBounds()), "reharm-24.jpg");
                    click (button (panel, "Undo"), "undo");
                    click (button (panel, "Undo"), "undo");
                    is (row, "undo: back from many chords");
                }

                // Guitar notes: Enter adds them.
                auto* guitar = findComp<juce::ToggleButton> (panel, [] (auto& b) { return b.getButtonText() == "Guitar notes"; });
                guitar->setToggleState (true, juce::dontSendNotification);
                panel->guitarNote (5, 0, -1); panel->guitarNote (4, 2, -1); panel->guitarNote (3, 2, -1); panel->guitarNote (2, 0, -1);
                check (ed->keyPressed (juce::KeyPress (juce::KeyPress::returnKey)), "Enter is taken");
                is (row + " Em:4", "Guitar notes: Enter adds the chord");
                click (button (panel, "Undo"), "undo");
                guitar->setToggleState (false, juce::dontSendNotification);
                strip->onClick (-1);
            }
            check (! shown ("Add chord") && ! shown ("Next voicing"), "no Add chord and no Next voicing button");
            pump (60);
            for (int width : { 1088, 1300 })
            {
                const auto old = panel->getBounds();
                panel->setBounds (old.withSize (width, panel->heightFor (width)));
                writePng (panel->createComponentSnapshot (panel->getLocalBounds()), "reharm-all-" + juce::String (width) + ".jpg");
                panel->setBounds (old);
            }
            click (button (panel, "Reset"), "reset");
            is ("C:4 G:4 Am:4 F:4", "Reset");
            if (auto* list = findComp<juce::ListBox> (panel, [] (auto&) { return true; }))
            {
                heard();
                pump (100);
                auto* line = list->getComponentAt (60, 8);
                check (line != nullptr && line != list, "the first line of the list");
                if (line) press (line, { 60.0f, 8.0f });
                is ("C:4 G:4 Am:4 F:4", "a click in the list changes nothing");
                check (heard() >= 3, "but plays the chord");
                if (line) carryTo (line, { 60.0f, 8.0f }, spot (strip, 1));
                check (strip->chords.size() == 5 && strip->chords[1].substituted && topRow->chords.size() == 4, ("a line dragged into New chords, got " + chords()).toRawUTF8());
                click (button (panel, "Undo"), "undo");
                is ("C:4 G:4 Am:4 F:4", "undo of the list");
            }
            strip->onClick (-1);
        }
        }
        if (runs (3))
        {
        tabs->setCurrentTabIndex (5);
        picture ("polyrhythm");
        {
            // Seven layers, played for a moment: the hits sound (audio only) and the picture moves.
            auto* polyPanel = tabs->getCurrentContentComponent();

            // Split steps: 4:3 with the 4 as 1 (2 3) 4 (5 6 7 8), then the 3's first step dragged up into 3 parts.
            selectItem (comboWithItem (root, "4:3"), "4:3");
            gl::polySetPattern (proc.polyrhythm.layers[0], "1 (2 3) 4 (5 6 7 8)");
            dynamic_cast<PolyrhythmPanel*> (polyPanel)->refresh();
            if (auto* lanes = findComp<LanesView> (polyPanel, [] (auto&) { return true; }))
            {
                auto mouse = [lanes] (juce::Point<float> at, juce::Point<float> down, juce::ModifierKeys mods = {})
                {
                    const auto now = juce::Time::getCurrentTime();
                    return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), at, mods, 0, 0, 0, 0, 0,
                                             lanes, lanes, now, down, now, 1, false);
                };
                const juce::Point<float> hit (12.0f, (float) (LanesView::kRuler + LanesView::kRow + 19));
                lanes->mouseDown (mouse (hit, hit));
                lanes->mouseDrag (mouse (hit.translated (0.0f, -34.0f), hit));
                lanes->mouseUp (mouse (hit.translated (0.0f, -34.0f), hit));
                check (proc.polyrhythm.layers[1].patternText() == "(1 2 3) 4 5", "dragging a hit up splits its step");
                auto* panel = dynamic_cast<PolyrhythmPanel*> (polyPanel);
                panel->keyPressed (juce::KeyPress ('z', juce::ModifierKeys::commandModifier, 0));
                check (proc.polyrhythm.layers[1].patternText() == "1 2 3", "Ctrl + Z takes the split back (one step for the drag)");
                panel->keyPressed (juce::KeyPress ('y', juce::ModifierKeys::commandModifier, 0));
                check (proc.polyrhythm.layers[1].patternText() == "(1 2 3) 4 5", "Ctrl + Y brings it back");
                lanes->mouseDown (mouse (hit, hit));
                lanes->mouseUp (mouse (hit, hit));
                check (proc.polyrhythm.layers[1].hitRest[0], "a click without a drag makes the hit silent");
                lanes->mouseDown (mouse (hit, hit));
                lanes->mouseUp (mouse (hit, hit));
            }
            juce::AudioBuffer<float> splitAudio (2, 512);
            juce::MidiBuffer splitMidi;
            proc.setPolyPlaying (true);
            for (int i = 0; i < 70; ++i) { splitAudio.clear(); splitMidi.clear(); proc.processBlock (splitAudio, splitMidi); }
            pump (40);
            writePng (polyPanel->createComponentSnapshot (polyPanel->getLocalBounds()), "polyrhythm-split.jpg");
            proc.setPolyPlaying (false);
            // Many small and nested groups: the bracket numbers must not run into each other.
            gl::polySetPattern (proc.polyrhythm.layers[0], "(1 (2 3 4) 5) (6 7 (8 9)) (10 (11 12 (13 14)) 15 16 17) 18 (19 20 21 22 23)");
            dynamic_cast<PolyrhythmPanel*> (polyPanel)->refresh();
            pump (40);
            writePng (polyPanel->createComponentSnapshot (polyPanel->getLocalBounds()), "polyrhythm-nested.jpg");
            // The step editor: zoom into the first step's group, split a part, remove it again, zoom out.
            if (auto* tree = findComp<RhythmTreeView> (polyPanel, [] (auto&) { return true; }))
            {
                dynamic_cast<PolyrhythmPanel*> (polyPanel)->selectLayer (0);
                tree->zoomTo ({ 0 });
                pump (40);
                writePng (polyPanel->createComponentSnapshot (polyPanel->getLocalBounds()), "polyrhythm-zoomed.jpg");
                const auto before = proc.polyrhythm.layers[0].patternText();
                tree->split ({ 0, 0 });
                check (proc.polyrhythm.layers[0].patternText() == "((1 2) (3 4 5) 6) (7 8 (9 10)) (11 (12 13 (14 15)) 16 17 18) 19 (20 21 22 23 24)",
                       ("step editor: + splits a part, got " + proc.polyrhythm.layers[0].patternText()).c_str());
                tree->remove ({ 0, 0 });
                check (proc.polyrhythm.layers[0].patternText() == "((1 2 3) 4) (5 6 (7 8)) (9 (10 11 (12 13)) 14 15 16) 17 (18 19 20 21 22)",
                       ("step editor: - removes a part, got " + proc.polyrhythm.layers[0].patternText()).c_str());
                juce::ignoreUnused (before);
                tree->zoomTo ({});
                check (tree->zoomed().empty(), "step editor: zoom out");

                // Random clicks (plain, Shift / Alt, left / right, Ctrl) anywhere on the step editor never crash it.
                {
                    auto source = juce::Desktop::getInstance().getMainMouseSource();
                    randomClicks (*tree, 7);
                    if (part == 0) for (int seed : { 8, 9, 10 }) randomClicks (*tree, seed);
                    // Then the pattern changes under the zoom (a preset): the step editor must not read the old path.
                    tree->zoomTo ({ 0 });
                    selectItem (comboWithItem (root, "3:2"), "3:2");
                    const juce::Point<float> p0 (40.0f, 50.0f);
                    tree->mouseMove (juce::MouseEvent (source, p0, {}, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, tree, tree,
                                                       juce::Time::getCurrentTime(), p0, juce::Time::getCurrentTime(), 1, false));
                    juce::ignoreUnused (tree->heightFor(), tree->getTooltip());
                    {
                        juce::Image img (juce::Image::ARGB, tree->getWidth(), std::max (1, tree->getHeight()), true);
                        juce::Graphics g (img);
                        tree->paintEntireComponent (g, false);
                    }
                    check (tree->zoomed().empty(), "step editor: a preset under the zoom goes back to the whole cycle");

                    // Every layer removed (the last one too): the tab still paints, plays, writes and saves; + Layer = 1 step.
                    auto* panelP = dynamic_cast<PolyrhythmPanel*> (polyPanel);
                    while (proc.polyrhythm.numLayers > 0) { panelP->removeLayer (0); pump (20); }
                    writePng (polyPanel->createComponentSnapshot (polyPanel->getLocalBounds()), "polyrhythm-empty.jpg");
                    {
                        juce::AudioBuffer<float> ea (2, 512);
                        juce::MidiBuffer em;
                        proc.setPolyPlaying (true);
                        for (int k = 0; k < 50; ++k) { ea.clear(); em.clear(); proc.processBlock (ea, em); }
                        proc.setPolyPlaying (false);
                    }
                    check (gl::polyFromText (gl::polyToText (proc.polyrhythm)).numLayers == 0, "no layers: saved and loaded as none");
                    click (button (polyPanel, "+ Layer"), "+ Layer");
                    pump (20);
                    check (proc.polyrhythm.numLayers == 1 && proc.polyrhythm.layers[0].pulses == 1, "+ Layer adds a layer with one step");
                    panelP->keyPressed (juce::KeyPress ('d', juce::ModifierKeys::commandModifier, 0));
                    pump (10);
                    check (proc.polyrhythm.numLayers == 2 && proc.polyrhythm.layers[1].patternText() == proc.polyrhythm.layers[0].patternText()
                           && proc.polyrhythm.layers[1].colour != proc.polyrhythm.layers[0].colour, "Ctrl + D copies the selected layer");
                    panelP->undo();
                    panelP->undo();
                    panelP->undo();
                }
            }
            // A polymeter: 5 against 7 on 16ths over the beat, seen in its 2nd cycle (the groups have moved).
            selectItem (comboWithItem (root, "5 vs 7 on 16ths (own lengths)"), "5 vs 7 on 16ths (own lengths)");
            check (proc.polyrhythm.layers[0].length == 1.25, "polymeter preset sets own lengths");
            {
                juce::AudioBuffer<float> meterAudio (2, 512);
                juce::MidiBuffer meterMidi;
                proc.setPolyPlaying (true);
                for (int i = 0; i < 300; ++i) { meterAudio.clear(); meterMidi.clear(); proc.processBlock (meterAudio, meterMidi); }
                pump (40);
                writePng (polyPanel->createComponentSnapshot (polyPanel->getLocalBounds()), "polymeter.jpg");
                check (findComp<juce::ToggleButton> (polyPanel, [] (juce::ToggleButton& t) { return t.getButtonText() == "Full period"; }) == nullptr, "no Full period switch");
                {
                    // The lanes always show the full period, over the whole width.
                    auto* panel = dynamic_cast<PolyrhythmPanel*> (polyPanel);
                    auto* wideLanes = findComp<LanesView> (polyPanel, [] (LanesView&) { return true; });
                    check (wideLanes != nullptr && wideLanes->getWidth() == polyPanel->getWidth() - 24, "the lanes have the whole width");
                    check (std::abs (panel->windowLength() - gl::polyPeriod (proc.polyrhythm)) < 1.0e-9, "the lanes show until all layers start together again");
                    writePng (polyPanel->createComponentSnapshot (polyPanel->getLocalBounds()), "polymeter-full.jpg");
                    // Only the own lengths heard (the beat muted): the ruler counts 1 to 35 sixteenths, not cycles.
                    proc.polyrhythm.layers[2].muted = true;
                    dynamic_cast<PolyrhythmPanel*> (polyPanel)->refresh();
                    pump (40);
                    check (gl::polyPeriod (proc.polyrhythm) == 8.75, "5 and 7 sixteenths line up after 35 sixteenths");
                    writePng (polyPanel->createComponentSnapshot (polyPanel->getLocalBounds()), "polymeter-count.jpg");
                    proc.polyrhythm.layers[2].muted = false;
                    dynamic_cast<PolyrhythmPanel*> (polyPanel)->refresh();
                    pump (20);
                    // A muted layer with its own length stands still while the others play.
                    {
                        const auto kept = proc.polyrhythm;
                        proc.polyrhythm = gl::polyFromText ("POLY 1\nC 4 120 0 0.8 0 0 160 5 4\nM 0 0 0 1\nL 4 0 0 76 0.8 0 0 0 0 0 0 1 0\nP 1 2 3 4\n"
                                                            "L 3 0 5 60 0.8 0 0 0 2.75 1 0 1 0\nP 1 2 3\n");
                        proc.polyChanged();
                        auto* lanes = findComp<LanesView> (polyPanel, [] (auto&) { return true; });
                        auto moved = [&] (bool muted)
                        {
                            proc.polyrhythm.layers[1].muted = muted;
                            proc.polyChanged();
                            dynamic_cast<PolyrhythmPanel*> (polyPanel)->refresh();
                            proc.setPolyPlaying (true);
                            auto play = [&] (int blocks)
                            {
                                for (int i = 0; i < blocks; ++i) { meterAudio.clear(); meterMidi.clear(); proc.processBlock (meterAudio, meterMidi); }
                                return lanes->createComponentSnapshot (lanes->getLocalBounds());
                            };
                            const auto a = play (60), b = play (188);   // one cycle (2 s) later
                            int columns = 0;   // the second row: where it differs, the playhead with its glow left out
                            for (int x = 0; x < a.getWidth(); ++x)
                                for (int y = a.getHeight() / 2 + 10; y < a.getHeight(); ++y)
                                    if (a.getPixelAt (x, y) != b.getPixelAt (x, y)) { ++columns; break; }
                            return columns;
                        };
                        const int muted = moved (true);
                        auto* still = dynamic_cast<PolyrhythmPanel*> (polyPanel);
                        check (muted < 60 && still->windowStart() == 4.0 && still->windowStart (1) == 0.0,
                               ("a muted layer stands still in the lanes while they go on (columns changed: " + juce::String (muted) + ")").toRawUTF8());
                        writePng (polyPanel->createComponentSnapshot (polyPanel->getLocalBounds()), "muted-stands-still.jpg");
                        // Loop part: a drag in the ruler marks it (it snaps to the beats), a click ends it.
                        proc.polyrhythm.layers[1].length = 0.0;
                        dynamic_cast<PolyrhythmPanel*> (polyPanel)->changed (true);
                        pump (30);
                        auto at = [&] (double beat, double down)
                        {
                            const auto now = juce::Time::getCurrentTime();
                            const juce::Point<float> pos (LanesView::xAt (beat / 4.0, lanes->getWidth()), 8.0f), start (LanesView::xAt (down / 4.0, lanes->getWidth()), 8.0f);
                            return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), pos, juce::ModifierKeys::leftButtonModifier, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                                     lanes, lanes, now, start, now, 1, beat != down);
                        };
                        proc.setPolyPlaying (false);   // stopped: the lanes show the first cycle
                        lanes->mouseDown (at (2.95, 2.95)); lanes->mouseDrag (at (1.04, 2.95)); lanes->mouseUp (at (1.04, 2.95));
                        check (std::abs (proc.polyLoopStart.load() - 1.0) < 1.0e-9 && std::abs (proc.polyLoopEnd.load() - 3.0) < 1.0e-9,
                               ("Loop part: marked " + juce::String (proc.polyLoopStart.load()) + " to " + juce::String (proc.polyLoopEnd.load())).toRawUTF8());
                        proc.setPolyPlaying (true);
                        for (int i = 0; i < 300; ++i) { meterAudio.clear(); meterMidi.clear(); proc.processBlock (meterAudio, meterMidi); }
                        const double inside = dynamic_cast<PolyrhythmPanel*> (polyPanel)->position();
                        check (inside >= 1.0 && inside < 3.0, "Loop part: the picture stays inside the part");
                        writePng (polyPanel->createComponentSnapshot (polyPanel->getLocalBounds()), "loop-part.jpg");
                        proc.setPolyPlaying (false);
                        lanes->mouseDown (at (2.0, 2.0)); lanes->mouseUp (at (2.0, 2.0));
                        check (proc.polyLoopEnd.load() <= proc.polyLoopStart.load(), "Loop part: a click on the ruler ends it");
                        // The loop stops at the hits of every layer you hear, not only of the selected one.
                        {
                            auto* panel = dynamic_cast<PolyrhythmPanel*> (polyPanel);
                            const auto saved = proc.polyrhythm;
                            proc.polyrhythm = gl::polyFromText ("POLY 1\nC 4 120 0 0.8 0 0 160 5 1\nM 0 10 0 1\nL 4 0 5 36 0.8 0 0 0 0 0 0 1 0\nP 1 2 3 4\n"
                                                                "L 5 0 0 76 0.8 0 0 0 0 1 0 1 0\nP 1 2 3 4 5\nL 7 0 0 76 0.8 1 0 0 0 2 0 1 0\nP 1 2 3 4 5 6 7\n");
                            proc.polyChanged();
                            panel->refresh();
                            panel->selectLayer (0);
                            lanes->mouseDown (at (0.78, 0.78)); lanes->mouseDrag (at (2.42, 0.78)); lanes->mouseUp (at (2.42, 0.78));
                            check (std::abs (proc.polyLoopStart.load() - 0.8) < 1.0e-9 && std::abs (proc.polyLoopEnd.load() - 2.4) < 1.0e-9,
                                   ("Loop part: stops at the other layer's hits: " + juce::String (proc.polyLoopStart.load()) + " to " + juce::String (proc.polyLoopEnd.load())).toRawUTF8());
                            lanes->mouseDown (at (0.57, 0.57)); lanes->mouseDrag (at (2.0, 0.57)); lanes->mouseUp (at (2.0, 0.57));
                            check (std::abs (proc.polyLoopStart.load() - 0.8) < 1.0e-9, "Loop part: a muted layer has no stops");
                            proc.setPolyLoop (0.0, 0.0);

                            // Copy and paste: a block between the others, a layer as a new one, a pattern as a new layer; the rest stays as it was.
                            auto* editor = findComp<RhythmTreeView> (polyPanel, [] (RhythmTreeView&) { return true; });
                            auto point = [&] (float share)
                            {
                                const auto now = juce::Time::getCurrentTime();
                                const juce::Point<float> pos (share * (float) editor->getWidth(), 40.0f);
                                editor->mouseMove (juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), pos, juce::ModifierKeys(), 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, editor, editor, now, pos, now, 1, false));
                            };
                            check (editor != nullptr, "copy and paste: the step editor is there");
                            gl::polySetPattern (proc.polyrhythm.layers[0], "(1 - 3 (4 5)) 2 3 4");
                            panel->changed (true);
                            const auto others = proc.polyrhythm;
                            point (0.125f);   // the first step (a group)
                            const auto block = panel->copyText();
                            check (block == "PART 2\nB 1\nR\nS 1 0 (1 - 3 (4 5))\n", ("copy: the block under the mouse: " + block).toRawUTF8());
                            point (0.55f);    // the third step, near its start
                            panel->pasteText (block);
                            check (proc.polyrhythm.layers[0].patternText() == "(1 - 3 (4 5)) 6 (7 - 9 (10 11)) 12 13" && gl::polyLayerBeats (proc.polyrhythm, 0) == gl::polyLayerBeats (others, 0), ("paste: before the block, nothing is lost: " + proc.polyrhythm.layers[0].patternText()).c_str());
                            check (proc.polyrhythm.layers[1] == others.layers[1] && proc.polyrhythm.layers[2] == others.layers[2], "paste: the other layers stay");
                            writePng (polyPanel->createComponentSnapshot (polyPanel->getLocalBounds()), "paste-block.jpg");
                            const auto oneIn = proc.polyrhythm;
                            panel->pasteText (block);   // the mouse did not move: one more, right after it
                            check (proc.polyrhythm.layers[0].patternText() == "(1 - 3 (4 5)) 6 (7 - 9 (10 11)) (12 - 14 (15 16)) 17 18", ("paste again: after the last one: " + proc.polyrhythm.layers[0].patternText()).c_str());
                            panel->undo();
                            check (proc.polyrhythm == oneIn, "paste again: Undo takes one back");
                            // A silent block stays silent, with its parts.
                            gl::polySetPattern (proc.polyrhythm.layers[0], "(- - (- -)) (1 - (- -)) 3 4");
                            panel->changed (true);
                            for (float at : { 0.05f, 0.3f })
                            {
                                point (at);
                                const auto rests = panel->copyText();
                                point (0.99f);
                                panel->pasteText (rests);
                            }
                            check (proc.polyrhythm.layers[0].patternText() == "(- - (- -)) (5 - (- -)) 9 10 (- - (- -)) (15 - (- -))", ("paste: silent parts stay silent: " + proc.polyrhythm.layers[0].patternText()).c_str());
                            proc.polyrhythm = oneIn;
                            panel->changed (true);
                            point (0.95f);   // near the end of the last step
                            panel->pasteText ("1 -");
                            check (proc.polyrhythm.layers[0].patternText() == "(1 - 3 (4 5)) 6 (7 - 9 (10 11)) 12 13 (14 -)", ("paste: a typed pattern at the end: " + proc.polyrhythm.layers[0].patternText()).c_str());
                            panel->undo();
                            const auto now = juce::Time::getCurrentTime();
                            editor->mouseExit (juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), {}, juce::ModifierKeys(), 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, editor, editor, now, {}, now, 1, false));
                            const auto pasted = proc.polyrhythm;
                            const auto layerText = panel->copyText();
                            panel->pasteText (layerText);
                            auto copyOf = pasted.layers[0];
                            copyOf.colour = proc.polyrhythm.layers[1].colour;
                            check (proc.polyrhythm.numLayers == 4 && proc.polyrhythm.layers[1] == copyOf && proc.polyrhythm.layers[0] == pasted.layers[0]
                                   && proc.polyrhythm.layers[2] == pasted.layers[1] && panel->selectedLayer == 1, "paste: a layer as a new layer, the others stay");
                            panel->pasteText ("- - 3 -\n- - 7 -");
                            check (proc.polyrhythm.numLayers == 5 && proc.polyrhythm.layers[2].pulses == 8 && panel->selectedLayer == 2, "paste: a pattern as a new layer");
                            const auto last = proc.polyrhythm;
                            for (auto* junk : { "", "hello, this is no rhythm", "1", "POLY 1", "(1 2" })
                            {
                                panel->pasteText (junk);
                                check (proc.polyrhythm == last, ("paste: other text changes nothing: '" + juce::String (junk) + "'").toRawUTF8());
                            }
                            panel->undo();
                            check (proc.polyrhythm.numLayers == 4, "paste: one Undo takes it back");

                            // The box: a drag over the lanes selects time and layers, in steps of the hits and rests there.
                            proc.polyrhythm = gl::polyFromText ("POLY 1\nC 4 120 0 0.8 0 0 160 5 1\nM 0 10 0 1\nL 4 0 5 36 0.8 0 0 0 0 0 0 1 0\nP (1 2 3 4 5 6 7 8) - 3 4\n"
                                                                "L 4 0 0 76 0.8 0 0 0 0 1 0 1 0\nP (1 2 3) 2 3 4\nL 7 0 0 76 0.8 0 0 0 0 2 0 1 0\nP 1 2 3 4 5 6 7\n");
                            proc.polyChanged();
                            panel->refresh();
                            panel->changed (true);
                            pump (400);   // the rows have slid to their places
                            auto spot = [&] (double beat, float row, double downBeat, float downRow)
                            {
                                const auto t = juce::Time::getCurrentTime();
                                auto pos = [&] (double b, float r) { return juce::Point<float> (LanesView::xAt (b / 4.0, lanes->getWidth()), (float) LanesView::kRuler + (r + 0.5f) * (float) LanesView::kRow); };
                                return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), pos (beat, row), juce::ModifierKeys::leftButtonModifier, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                                         lanes, lanes, t, pos (downBeat, downRow), t, 1, true);
                            };
                            auto drag = [&] (double b1, float r1, double b2, float r2)
                            {
                                lanes->mouseDown (spot (b1, r1, b1, r1)); lanes->mouseDrag (spot ((b1 + b2) / 2.0, r1, b1, r1)); lanes->mouseDrag (spot (b2, r2, b1, r1)); lanes->mouseUp (spot (b2, r2, b1, r1));
                            };
                            auto boxIs = [&] (int first, int last, double from, double to) { return panel->hasBox() && panel->box.first == first && panel->box.last == last
                                                                                                    && std::abs (panel->box.from - from) < 1.0e-7 && std::abs (panel->box.to - to) < 1.0e-7; };
                            auto boxText = [&] { return ("box: " + juce::String (panel->box.first) + "-" + juce::String (panel->box.last) + ", " + juce::String (panel->box.from) + " to " + juce::String (panel->box.to)); };
                            const auto start = proc.polyrhythm;
                            // Zoom: Ctrl + wheel keeps the place under the mouse; Shift + wheel moves; a longer rhythm keeps the view.
                            {
                                auto wheel = [&] (float x, float dy, juce::ModifierKeys keys)
                                {
                                    const auto t = juce::Time::getCurrentTime();
                                    juce::MouseWheelDetails w {};
                                    w.deltaY = dy;
                                    lanes->mouseWheelMove (juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), { x, 60.0f }, keys, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, lanes, lanes, t, { x, 60.0f }, t, 1, false), w);
                                };
                                const float middle = LanesView::xAt (0.5, lanes->getWidth());
                                const double share = 0.5;
                                wheel (middle, 1.0f, juce::ModifierKeys::ctrlModifier);
                                const double z = lanes->viewZoom();
                                check (z > 2.0 && std::abs (lanes->viewStart() + share / z - 0.5) < 1.0e-9, ("lanes zoom: " + juce::String (z) + " from " + juce::String (lanes->viewStart())).toRawUTF8());
                                writePng (polyPanel->createComponentSnapshot (polyPanel->getLocalBounds()), "lanes-zoomed.jpg");
                                // Zoomed in, a drag still marks what is under the mouse: from the 4th to the 5th of the 7 hits in 4 beats.
                                auto zoomedSpot = [&] (double beat, double down)
                                {
                                    const auto t = juce::Time::getCurrentTime();
                                    auto pos = [&] (double b) { return juce::Point<float> (LanesView::xAt ((b / 4.0 - lanes->viewStart()) * z, lanes->getWidth()), 8.0f); };
                                    return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), pos (beat), juce::ModifierKeys::leftButtonModifier, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, lanes, lanes, t, pos (down), t, 1, true);
                                };
                                lanes->mouseDown (zoomedSpot (1.7, 1.7)); lanes->mouseDrag (zoomedSpot (2.3, 1.7)); lanes->mouseUp (zoomedSpot (2.3, 1.7));
                                check (std::abs (proc.polyLoopStart.load() - 12.0 / 7.0) < 1.0e-9 && std::abs (proc.polyLoopEnd.load() - 16.0 / 7.0) < 1.0e-9,
                                       ("lanes zoom: the loop goes from " + juce::String (proc.polyLoopStart.load()) + " to " + juce::String (proc.polyLoopEnd.load())).toRawUTF8());
                                lanes->mouseDown (zoomedSpot (2.0, 2.0)); lanes->mouseUp (zoomedSpot (2.0, 2.0));
                                wheel (middle, 0.2f, juce::ModifierKeys::shiftModifier);
                                check (lanes->viewZoom() == z && lanes->viewStart() < 0.5 - share / z - 0.01, "lanes zoom: Shift + wheel moves the view");
                                const double was = lanes->viewStart();
                                {
                                    PolyrhythmPanel again (proc);   // the window closed and opened again
                                    auto* lanesAgain = findComp<LanesView> (&again, [] (LanesView&) { return true; });
                                    check (lanesAgain != nullptr && std::abs (lanesAgain->viewZoom() - z) < 1.0e-9 && std::abs (lanesAgain->viewStart() - was) < 1.0e-9, "lanes zoom: it comes back when the window is opened again");
                                }
                                wheel (middle, 0.2f, juce::ModifierKeys());
                                check (lanes->viewZoom() == z && lanes->viewStart() == was, "lanes zoom: the wheel alone is for the page");
                                proc.polyrhythm.cycleBeats = 8.0;
                                panel->changed (true);
                                lanes->createComponentSnapshot (lanes->getLocalBounds());
                                check (std::abs (lanes->viewZoom() - 2.0 * z) < 1.0e-9 && std::abs (lanes->viewStart() * 2.0 - was) < 1.0e-9, ("lanes zoom: a longer rhythm keeps the view (" + juce::String (z) + " -> " + juce::String (lanes->viewZoom()) + ")").toRawUTF8());
                                // It turns the page with the playhead.
                                proc.setPolyPlaying (true);
                                bool seen = true;
                                for (int i = 0; i < 400; ++i)
                                {
                                    meterAudio.clear(); meterMidi.clear(); proc.processBlock (meterAudio, meterMidi);
                                    if (i % 20 != 0) continue;
                                    lanes->createComponentSnapshot (lanes->getLocalBounds());
                                    const double head = std::fmod (panel->position(), 8.0) / 8.0;
                                    seen = seen && head >= lanes->viewStart() - 0.01 && head <= lanes->viewStart() + 1.0 / lanes->viewZoom() + 0.01;
                                }
                                check (seen, "lanes zoom: the view follows the playhead");
                                proc.setPolyPlaying (false);
                                for (int i = 0; i < 12; ++i) wheel (middle, -1.0f, juce::ModifierKeys::ctrlModifier);
                                check (lanes->viewZoom() == 1.0 && lanes->viewStart() == 0.0, "lanes zoom: all the way out fits again");
                                proc.polyrhythm = start;
                                panel->changed (true);
                            }
                            drag (0.14, 0.0f, 0.61, 0.0f);   // from a hit, sideways: the smallest parts are 1/8 beat
                            check (boxIs (0, 0, 0.125, 0.625), boxText().toRawUTF8());
                            check (proc.polyrhythm == start, "box: selecting changes no hit");
                            drag (0.26, 0.0f, 0.27, 0.0f);   // too short for a drag: a click
                            check (! panel->hasBox(), "box: a click ends it");
                            proc.polyrhythm = start;
                            panel->changed (true);
                            drag (0.02, 0.0f, 1.02, 1.0f);   // two layers, the first beat
                            check (boxIs (0, 1, 0.0, 1.0), boxText().toRawUTF8());
                            const auto part = panel->copyText();
                            lanes->mouseMove (spot (2.05, 0.0f, 2.05, 0.0f));
                            writePng (polyPanel->createComponentSnapshot (polyPanel->getLocalBounds()), "box-copied.jpg");
                            panel->pasteText (part);
                            check (proc.polyrhythm.layers[0].patternText() == "(1 2 3 4 5 6 7 8) - (10 11 12 13 14 15 16 17) 18 19" && proc.polyrhythm.layers[1].patternText() == "(1 2 3) 4 (5 6 7) 8 9" && proc.polyrhythm.cycleBeats == 4.0 && proc.polyrhythm.layers[1].length == 0.0
                                   && proc.polyrhythm.layers[2] == start.layers[2], ("box: pasted on two layers: " + proc.polyrhythm.layers[0].patternText() + " | " + proc.polyrhythm.layers[1].patternText()).c_str());
                            check (boxIs (0, 1, 1.6, 2.4), ("after the paste, " + boxText()).toRawUTF8());
                            writePng (polyPanel->createComponentSnapshot (polyPanel->getLocalBounds()), "box-pasted.jpg");
                            panel->keyPressed (juce::KeyPress (juce::KeyPress::deleteKey));
                            check (proc.polyrhythm.layers[0].patternText() == "(1 2 3 4 5 6 7 8) - (- - - - - - - -) 18 19" && proc.polyrhythm.layers[1].patternText() == "(1 2 3) 4 (- - -) 8 9", "box: Delete makes it silent");
                            panel->undo();
                            check (proc.polyrhythm.layers[1].patternText() == "(1 2 3) 4 (5 6 7) 8 9", "box: Undo brings the hits back");
                            panel->undo();
                            check (proc.polyrhythm == start, "box: Undo takes the paste back");
                            drag (0.02, 0.0f, 3.98, 2.0f);   // everything twice: the cycle stays, all layers play twice as fast
                            check (boxIs (0, 2, 0.0, 4.0), boxText().toRawUTF8());
                            panel->pasteText (panel->copyText());
                            check (proc.polyrhythm.cycleBeats == 4.0 && proc.polyrhythm.layers[0].length == 0.0 && proc.polyrhythm.layers[2].length == 0.0 && proc.polyrhythm.layers[2].pulses == 14
                                   && boxIs (0, 2, 2.0, 4.0), ("box: all layers twice, " + boxText()).toRawUTF8());
                            writePng (polyPanel->createComponentSnapshot (polyPanel->getLocalBounds()), "box-all.jpg");
                            panel->keyPressed (juce::KeyPress (juce::KeyPress::backspaceKey));   // the pasted half is still selected
                            check (proc.polyrhythm == start && ! panel->hasBox(), "box: Backspace takes the part out of all layers");
                            panel->undo();
                            panel->undo();
                            check (proc.polyrhythm == start, "box: Undo takes that back too");
                            drag (3.02, 0.0f, 3.9, 0.0f);
                            panel->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
                            check (! panel->hasBox(), "box: Esc ends it");
                            lanes->mouseDown (spot (1.0, 1.0f, 1.0, 1.0f)); lanes->mouseDrag (spot (1.0, 1.0f - 32.0f / (float) LanesView::kRow, 1.0, 1.0f)); lanes->mouseUp (spot (1.0, 1.0f - 32.0f / (float) LanesView::kRow, 1.0, 1.0f));   // 32 px = 2 parts more
                            check (! panel->hasBox() && proc.polyrhythm.layers[1].patternText() == "(1 2 3) (4 5 6) 7 8", ("a drag up on a dot still splits it: " + proc.polyrhythm.layers[1].patternText()).c_str());
                            panel->clearBox();

                            // The same in the step editor: a drag over its blocks (6 and 9 parts, as in a real kick pattern).
                            proc.polyrhythm = gl::polyFromText ("POLY 1\nC 4 120 0 0.8 0 0 160 5 1\nM 0 10 0 1\nL 4 0 5 36 0.8 0 0 0 0 0 0 1 0\nP (- 2 3 4 5 6) (1 2 3 4 5 6) (1 2 - - - -) (- - - 4 5 6 - - -)\n"
                                                                "L 4 0 0 76 0.8 0 0 0 0 1 0 1 0\nP 1 2 3 4\n");
                            proc.polyChanged();
                            panel->selectLayer (0);
                            panel->refresh();
                            panel->changed (true);
                            const auto first = proc.polyrhythm;
                            auto cell = [&] (double beat, double down, int mods)
                            {
                                const auto t = juce::Time::getCurrentTime();
                                auto pos = [&] (double b) { return juce::Point<float> ((float) (b / 4.0) * (float) editor->getWidth(), 85.0f); };   // the row of the small parts
                                return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), pos (beat), juce::ModifierKeys (mods), 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, editor, editor, t, pos (down), t, 1, beat != down);
                            };
                            const int leftButton = juce::ModifierKeys::leftButtonModifier;
                            auto sweep = [&] (double a, double b) { editor->mouseDown (cell (a, a, leftButton)); editor->mouseDrag (cell (b, a, leftButton)); editor->mouseUp (cell (b, a, leftButton)); };
                            auto selected = [&] (double a, double b) { return editor->hasSelection() && std::abs (editor->selectionFrom() * 4.0 - a) < 1.0e-9 && std::abs (editor->selectionTo() * 4.0 - b) < 1.0e-9; };
                            auto selText = [&] { return ("step editor: selected " + juce::String (editor->selectionFrom() * 4.0) + " to " + juce::String (editor->selectionTo() * 4.0)); };
                            sweep (3.4, 3.6);   // the 3 hits in the middle of the 9: its 4th to 6th part
                            check (selected (3.0 + 3.0 / 9.0, 3.0 + 6.0 / 9.0) && proc.polyrhythm == first, selText().toRawUTF8());
                            const auto three = panel->copyText();
                            editor->mouseMove (cell (2.4, 2.4, 0));   // a silent part of the third step (its 3rd sixth)
                            writePng (polyPanel->createComponentSnapshot (polyPanel->getLocalBounds()), "editor-copied.jpg");
                            panel->pasteText (three);
                            const double total = 4.0;   // on Cycle: the 6 parts and the 3 share their beat
                            check (std::abs (gl::polyLayerBeats (proc.polyrhythm, 0) - total) < 1.0e-9 && proc.polyrhythm.layers[0].patternText().find ("23 24 25") == std::string::npos
                                   && std::abs (editor->selectionFrom() * total - 20.0 / 9.0) < 1.0e-9 && std::abs (editor->selectionTo() * total - 23.0 / 9.0) < 1.0e-9
                                   && proc.polyrhythm.layers[1] == first.layers[1], ("step editor: 3 of 9 put between sixths: " + proc.polyrhythm.layers[0].patternText() + ", " + selText().toStdString()).c_str());
                            writePng (polyPanel->createComponentSnapshot (polyPanel->getLocalBounds()), "editor-pasted.jpg");
                            panel->keyPressed (juce::KeyPress (juce::KeyPress::deleteKey));
                            {
                                int hits = 0;
                                gl::polyForEachHit (proc.polyrhythm, 0, 20.0 / 9.0 - 1.0e-6, 23.0 / 9.0 - 1.0e-6, [&] (double, int k, long long, double) { hits += proc.polyrhythm.layers[0].hitRest[(size_t) k] ? 0 : 1; });
                                check (hits == 0, "step editor: Delete makes it silent");
                            }
                            panel->undo(); panel->undo();
                            check (proc.polyrhythm == first, "step editor: Undo twice = as it was");
                            sweep (3.4, 3.6);   // Backspace: out with its time, one Undo brings it back
                            panel->keyPressed (juce::KeyPress (juce::KeyPress::backspaceKey));
                            check (std::abs (gl::polyLayerBeats (proc.polyrhythm, 0) - 4.0) < 1.0e-9 && proc.polyrhythm.layers[0].numHits == first.layers[0].numHits - 3 && proc.polyrhythm.layers[0].patternText().find ("- - - - - -)") != std::string::npos
                                   && ! editor->hasSelection() && proc.polyrhythm.layers[1] == first.layers[1], ("step editor: Backspace takes it out: " + proc.polyrhythm.layers[0].patternText()).c_str());
                            panel->undo();
                            check (proc.polyrhythm == first, "step editor: Undo brings it back");
                            sweep (1.9, 0.6);   // to the left, over two steps
                            check (selected (0.5, 2.0), selText().toRawUTF8());
                            editor->mouseDown (cell (0.25, 0.25, leftButton)); editor->mouseUp (cell (0.25, 0.25, leftButton));   // a click: silent, no selection
                            check (! editor->hasSelection() && proc.polyrhythm.layers[0].patternText() == "(- - 3 4 5 6) (7 8 9 10 11 12) (13 14 - - - -) (- - - 22 23 24 - - -)", ("step editor: a click still makes a hit silent: " + proc.polyrhythm.layers[0].patternText()).c_str());
                            panel->undo();
                            editor->zoomTo ({ 3 });   // opened: the fourth step fills the width
                            sweep (0.1, 1.2);         // the first three of its nine parts
                            check (selected (3.0, 3.0 + 3.0 / 9.0), ("opened group, " + selText()).toRawUTF8());
                            panel->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
                            check (! editor->hasSelection() && editor->zoomed().size() == 1, "step editor: Esc ends the selection");
                            editor->zoomTo ({});

                            // Many bars, some very short: every name has room.
                            {
                                const auto kept = proc.polyrhythm;
                                auto& l = proc.polyrhythm.layers[0];
                                const double lengths[] { 0.75, 1.0, 0.5, 0.75, 1.0, 0.5, 0.75, 1.0, 0.5, 0.75, 1.0, 0.5, 3.0, 1.0, 0.5, 3.0, 1.0, 0.5, 4.0, 0.25, 1.0 / 3.0 };
                                std::string text;
                                l.loops = (int) std::size (lengths);
                                l.ownBars = true;
                                for (int b = 0; b < l.loops; ++b)
                                {
                                    l.barBeats[(size_t) b] = lengths[b];
                                    text += lengths[b] == 0.75 ? "(1 2 3) " : lengths[b] == 0.5 ? "(- -) " : lengths[b] >= 3.0 ? "((1 2 3) (4 5 6) 7) " : "- ";
                                }
                                check (gl::polySetPattern (l, text), "short bars: the pattern");
                                panel->changed (true);
                                pump (400);
                                auto* barStrip = findComp<BarsView> (polyPanel, [] (BarsView&) { return true; });
                                auto whites = [&]   // how much of the strip is pure white (the frame)
                                {
                                    const auto shot = barStrip->createComponentSnapshot (barStrip->getLocalBounds());
                                    int n = 0;
                                    for (int x = 0; x < shot.getWidth(); ++x) if (shot.getPixelAt (x, 33).getBrightness() > 0.93f && shot.getPixelAt (x, 33).getSaturation() < 0.1f) ++n;
                                    return n;
                                };
                                const int plain = whites();
                                editor->mouseMove (cell (2.6, 2.6, 0));   // the mouse on a note: marked in the lanes and the Bar view too
                                const int marked = whites();
                                check (marked > plain + 10, ("a note under the mouse marks its bar in the Bar view (white: " + juce::String (plain) + " -> " + juce::String (marked) + ")").toRawUTF8());
                                writePng (polyPanel->createComponentSnapshot (polyPanel->getLocalBounds()), "short-bars.png");
                                proc.polyrhythm = kept;
                                panel->changed (true);
                                pump (400);
                            }

                            // 20 steps in 29/8 and an 8th more at the end: the hits stay where they are.
                            {
                                std::string steps;
                                for (int i = 0; i < 20; ++i) steps += i % 3 == 0 ? "(1 2 3 - - - - - -) " : "(1 2 3 4 5 6) ";
                                proc.polyrhythm = gl::polyFromText ("POLY 1\nC 14.5 70 0 0.8 0 0 160 5 1\nM 0 10 0 1\nL 20 0 5 36 0.8 0 0 0 0 0 0 1 0\nP " + steps + "\n");
                                proc.polyChanged();
                                panel->selectLayer (0);
                                panel->refresh();
                                panel->changed (true);
                                auto* cycleBox = findComp<juce::Slider> (polyPanel, [] (juce::Slider& sl) { return sl.getTextValueSuffix() == " beats"; });
                                check (cycleBox != nullptr && cycleBox->getTextFromValue (14.5) == "14 1/2 beats" && cycleBox->getValueFromText ("14 1/2 beats") == 14.5 && cycleBox->getValueFromText ("29/2") == 14.5
                                       && cycleBox->getValueFromText ("3.5") == 3.5, "the cycle is shown and read as a fraction");
                                const auto was = proc.polyrhythm;
                                auto* bars = findComp<BarsView> (polyPanel, [] (BarsView&) { return true; });
                                bars->addTime (0, 0.5);
                                bool same = proc.polyrhythm.layers[0].loops == 2;
                                std::vector<double> a, b;
                                gl::polyForEachHit (was, 0, 0.0, 14.5, [&] (double t, int, long long, double) { a.push_back (t); });
                                gl::polyForEachHit (proc.polyrhythm, 0, 0.0, 14.5, [&] (double t, int, long long, double) { b.push_back (t); });
                                same = same && a.size() == b.size();
                                for (size_t i = 0; same && i < a.size(); ++i) same = std::abs (a[i] - b[i]) < 1.0e-9;
                                check (same && std::abs (gl::polyLayerBeats (proc.polyrhythm, 0) - 15.0) < 1.0e-9, "add time: an 8th at the end, the hits stay");
                                pump (400);
                                pump (100);
                                writePng (polyPanel->createComponentSnapshot (polyPanel->getLocalBounds()), "add-time.jpg");
                                panel->undo();
                                check (proc.polyrhythm == was, "add time: Undo takes it back");

                                // Accents: Ctrl + right click on any note; no bar is made.
                                gl::polySetStepBeats (proc.polyrhythm, 0, 1.0);   // a step = a beat: the bars are 7/4 7/4 6/4
                                panel->changed (true);
                                const auto plain = proc.polyrhythm;
                                auto accent = [&] (double share, int row)
                                {
                                    const auto t = juce::Time::getCurrentTime();
                                    const juce::Point<float> pos ((float) share * (float) editor->getWidth(), RhythmTreeViewRow (row));
                                    editor->mouseDown (juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), pos, juce::ModifierKeys (juce::ModifierKeys::rightButtonModifier | juce::ModifierKeys::ctrlModifier),
                                                                         1.0f, 0.0f, 0.0f, 0.0f, 0.0f, editor, editor, t, pos, t, 1, false));
                                };
                                auto marks = [&]
                                {
                                    juce::String out;
                                    const auto& l = proc.polyrhythm.layers[0];
                                    // Where they are, in steps from 1 (a step = a beat): "3.33" = the 3rd of 6 parts of step 3.
                                    for (int k = 0; k < l.numHits; ++k)
                                        if (gl::polyAccented (proc.polyrhythm, l, k)) out << juce::String (std::round ((1.0 + l.hitAt[(size_t) k] * gl::polyLayerBeats (proc.polyrhythm, 0)) * 100.0) / 100.0) << " ";
                                    return out.trim();
                                };
                                auto* accentSwitch = findComp<juce::ToggleButton> (polyPanel, [] (juce::ToggleButton& b2) { return b2.getButtonText() == "Accent bar starts"; });
                                check (! proc.polyrhythm.accentFirst && marks().isEmpty(), "accents: off at first");
                                accent (0.5 / 20.0, 0);
                                check (marks() == "1", "accents: the first step gets one");
                                accent (0.5 / 20.0, 0);
                                check (proc.polyrhythm == plain, "accents: again on the first step = no accent");
                                accent (7.5 / 20.0, 0); accent (14.5 / 20.0, 0);
                                auto tip = [&] (double step, int row) { return editor->tooltipAt ({ (float) (step / 20.0) * (float) editor->getWidth(), RhythmTreeViewRow (row) }); };
                                check (tip (0.05, 1).contains ("Ctrl + right click = an accent (louder)") && tip (7.05, 1).contains ("Ctrl + right click = no accent")
                                       && tip (2.5, 0).startsWith ("Group of 6") && tip (2.5, 0).contains ("an accent (louder) on its first note"), ("accents: the help text of a note and a group tells how: " + tip (0.05, 1) + " | " + tip (7.05, 1) + " | " + tip (2.5, 0)).toRawUTF8());
                                check (marks() == "8 15" && proc.polyrhythm.layers[0].loops == 1 && ! accentSwitch->getToggleState(), ("accents: on steps 8 and 15, still one bar: " + marks()).toRawUTF8());
                                accent ((2.0 + 2.5 / 6.0) / 20.0, 1);   // step 3 has 6 parts
                                check (marks() == "3.33 8 15", ("accents: a part inside a step: " + marks()).toRawUTF8());
                                pump (400);
                                writePng (polyPanel->createComponentSnapshot (polyPanel->getLocalBounds()), "accents.jpg");
                                accent ((2.0 + 2.5 / 6.0) / 20.0, 1);
                                check (marks() == "8 15", "accents: the part's accent off again");
                                // Bars: 7/4, 7/4 and 6/4; the accents stay on their notes.
                                // With B held: click = a bar starts at that step, right click = joined with the one before.
                                auto withB = [&] (double share, int row, bool right)
                                {
                                    const auto realKey = std::exchange (panel->barKeyDown, [] { return true; });
                                    const auto t = juce::Time::getCurrentTime();
                                    const juce::Point<float> pos ((float) share * (float) editor->getWidth(), RhythmTreeViewRow (row));
                                    editor->mouseDown (juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), pos,
                                                                         juce::ModifierKeys (right ? juce::ModifierKeys::rightButtonModifier : juce::ModifierKeys::leftButtonModifier),
                                                                         1.0f, 0.0f, 0.0f, 0.0f, 0.0f, editor, editor, t, pos, t, 1, false));
                                    panel->barKeyDown = realKey;
                                };
                                withB (7.5 / 20.0, 0, false); withB (14.5 / 20.0, 1, false);
                                check (proc.polyrhythm.layers[0].loops == 3 && gl::polyBeatsAsMeter (gl::polyBarBeats (proc.polyrhythm, 0, 0)) == "7/4" && gl::polyBeatsAsMeter (gl::polyBarBeats (proc.polyrhythm, 0, 2)) == "6/4"
                                       && marks() == "8 15" && bars->isVisible(), "accents: bars of 7/4, 7/4 and 6/4 with B + click, the accents stay");
                                accentSwitch->setToggleState (true, juce::sendNotificationSync);
                                accentSwitch->onClick();
                                check (marks() == "1 8 15", "accents: the switch adds the bar starts");
                                accent (0.5 / 20.0, 1);
                                check (marks() == "8 15" && accentSwitch->getToggleState(), "accents: bar 1 off, the others stay");
                                accent (0.5 / 20.0, 1);
                                check (marks() == "1 8 15", "accents: bar 1 on again");
                                accentSwitch->setToggleState (false, juce::sendNotificationSync);
                                accentSwitch->onClick();
                                check (marks() == "8 15", "accents: the switch off leaves those set by hand");
                                const auto three = proc.polyrhythm;
                                withB (7.5 / 20.0, 1, false); withB (0.5 / 20.0, 1, true);
                                check (proc.polyrhythm == three, "bars: B + click on a bar's first step, or joining the first bar, changes nothing");
                                withB (14.5 / 20.0, 1, true); withB (7.5 / 20.0, 1, true);
                                check (panel->keyPressed (juce::KeyPress ('b')), "bars: the B key does not go to the DAW");
                                check (proc.polyrhythm.layers[0].loops == 1 && marks() == "8 15", "accents: one bar again, the accents stay");
                                accent (14.5 / 20.0, 0); accent (7.5 / 20.0, 0);   // again: no accent
                                check (proc.polyrhythm.layers[0] == plain.layers[0], "accents: again on them = the layer as it was");
                            }
                            proc.polyrhythm = saved;
                            proc.polyChanged();
                            panel->selectLayer (0);
                            panel->refresh();
                        }
                        // Add in time: Shift = a beat more / a block away with its time, Alt = divide into more / fewer. The speed stays.
                        {
                            const auto wasRhythm = proc.polyrhythm;
                            auto* panel = dynamic_cast<PolyrhythmPanel*> (polyPanel);
                            auto* editor = findComp<RhythmTreeView> (polyPanel, [] (RhythmTreeView&) { return true; });
                            auto* inTime = findComp<juce::ToggleButton> (polyPanel, [] (juce::ToggleButton& b) { return b.getButtonText() == "Add in time"; });
                            check (inTime != nullptr && ! inTime->getToggleState(), "in time: the switch is there, off at first");
                            proc.polyrhythm = gl::polyFromText ("POLY 1\nC 1 113 0 0.8 0 0 160 5 1\nM 0 10 0 1\nL 1 0 5 36 0.8 0 0 0 0 0 0 1 0\nP 1\n");
                            proc.polyChanged();
                            panel->selectLayer (0);
                            panel->refresh();
                            panel->changed (true);
                            if (inTime != nullptr) inTime->setToggleState (true, juce::sendNotificationSync);
                            // A click at this share of the width, on this row of blocks (0 = the top one).
                            auto press = [&] (double share, int row, int key, bool right)
                            {
                                const auto t = juce::Time::getCurrentTime();
                                const juce::Point<float> pos ((float) share * (float) editor->getWidth(), RhythmTreeViewRow (row));
                                editor->mouseDown (juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), pos,
                                                                     juce::ModifierKeys (key | (right ? juce::ModifierKeys::rightButtonModifier : juce::ModifierKeys::leftButtonModifier)),
                                                                     1.0f, 0.0f, 0.0f, 0.0f, 0.0f, editor, editor, t, pos, t, 1, false));
                            };
                            constexpr int shift = juce::ModifierKeys::shiftModifier, alt = juce::ModifierKeys::altModifier;
                            auto is = [&] (const char* pattern, double beats, const char* what)
                            {
                                const auto& r = proc.polyrhythm;
                                check (r.layers[0].patternText() == pattern && std::abs (gl::polyLayerBeats (r, 0) - beats) < 1.0e-9 && r.bpm == 113.0,
                                       (juce::String ("in time: ") + what + ": " + r.layers[0].patternText() + ", " + juce::String (gl::polyLayerBeats (r, 0)) + " beats").toRawUTF8());
                            };
                            press (0.5, 0, shift, false);
                            is ("1 2", 2.0, "Shift + left = a beat more");
                            press (0.75, 0, alt, false); press (0.75, 0, alt, false); press (0.75, 0, alt, false);
                            is ("1 (2 3 4 5)", 2.0, "Alt + left = divided, as long");
                            press (0.75, 0, alt, true);
                            is ("1 (2 3 4)", 2.0, "Alt + right = one part fewer, as long");
                            press (0.75, 0, alt, false);
                            press (0.95, 1, shift, true);   // the last quarter of beat 2
                            is ("1 (2 3 4)", 1.75, "Shift + right on a part = it goes with its time");
                            check (std::abs (proc.polyrhythm.layers[0].hitLength[2] * 1.75 - 0.25) < 1.0e-9, "in time: the other parts are as fast as before");
                            press (0.9, 0, shift, false);
                            is ("1 (2 3 4) 5", 2.75, "a beat after the short block");
                            press (0.9, 0, shift, true);
                            is ("1 (2 3 4)", 1.75, "and away again");
                            panel->undo();
                            is ("1 (2 3 4) 5", 2.75, "Undo brings it back");
                            press (0.9, 0, shift, false);
                            is ("1 (2 3 4) (5 6)", 3.75, "one beat more in that bar");
                            press (0.9, 0, alt, false); press (0.9, 0, alt, true);
                            is ("1 (2 3 4) (5 6)", 3.75, "Alt on a whole bar changes nothing");
                            press (0.9, 1, alt, false); press (0.9, 1, alt, false);
                            is ("1 (2 3 4) (5 (6 7 8))", 3.75, "Alt on one beat in it divides that beat");
                            pump (300);
                            writePng (polyPanel->createComponentSnapshot (polyPanel->getLocalBounds()), "in-time.jpg");
                            // The part that repeats stays on its notes.
                            proc.polyrhythm = gl::polyFromText ("POLY 1\nC 4 113 0 0.8 0 0 160 5 1\nM 0 10 0 1\nL 4 0 5 36 0.8 0 0 0 0 0 0 1 0\nP 1 2 3 4\n");
                            proc.polyChanged();
                            panel->selectLayer (0);
                            panel->refresh();
                            panel->changed (true);
                            auto loopIs = [&] (double from, double to, const char* what)
                            {
                                check (std::abs (proc.polyLoopStart.load() - from) < 1.0e-9 && std::abs (proc.polyLoopEnd.load() - to) < 1.0e-9,
                                       (juce::String ("loop: ") + what + ": " + juce::String (proc.polyLoopStart.load()) + " to " + juce::String (proc.polyLoopEnd.load())).toRawUTF8());
                            };
                            proc.setPolyLoop (2.0, 3.0);
                            press (0.1, 0, shift, false);
                            is ("1 2 3 4 5", 5.0, "a beat before the loop");
                            loopIs (3.0, 4.0, "it moves with its notes");
                            press (0.95, 0, shift, false);
                            loopIs (3.0, 4.0, "a beat after it: it stays");
                            press (0.1, 0, shift, true);
                            loopIs (2.0, 3.0, "the first beat away: it moves back");
                            panel->undo();
                            loopIs (3.0, 4.0, "Undo moves it too");
                            panel->redo();
                            loopIs (2.0, 3.0, "Redo as well");
                            editor->mouseMove (juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), { 3.0f, RhythmTreeViewRow (0) }, juce::ModifierKeys(), 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                                                 editor, editor, juce::Time::getCurrentTime(), { 3.0f, RhythmTreeViewRow (0) }, juce::Time::getCurrentTime(), 1, false));
                            panel->pasteText (panel->copyText());   // a copy of the first beat, before it
                            loopIs (2.0, 3.0, "a paste on Cycle moves no time");
                            panel->keyPressed (juce::KeyPress (juce::KeyPress::backspaceKey));
                            loopIs (2.0, 3.0, "Backspace before it");
                            proc.setPolyLoop (1.0, 3.0);   // marked anew: Undo leaves it alone
                            panel->undo();
                            loopIs (1.0, 3.0, "Undo does not touch a loop marked after the change");
                            {
                                const auto was = proc.polyrhythm;
                                const double step = gl::polyLayerBeats (was, 0) / gl::polyLoopSteps (was.layers[0]);
                                panel->setStepBeats (0, step / 2.0);
                                loopIs (0.5, 1.5, "1 step = half as long: the loop goes along");
                                panel->undo();
                                check (proc.polyrhythm == was, "1 step = ...: Undo brings the rhythm back");
                                loopIs (1.0, 3.0, "1 step = ...: Undo brings the loop back too");
                                panel->redo();
                                loopIs (0.5, 1.5, "1 step = ...: Redo moves the loop again");
                                panel->undo();
                            }
                            proc.setPolyLoop (0.0, 0.0);

                            // A whole cycle copied and pasted on one layer: twice as many notes in the same cycle.
                            proc.polyrhythm = gl::polyFromText ("POLY 1\nC 1 113 0 0.8 0 0 160 5 1\nM 0 10 0 1\nL 1 0 5 36 0.8 0 0 0 0 0 0 1 0\nP 1\nL 2 0 5 76 0.8 1 0 0 0 1 0 1 0\nP (- 2 3 4 5) -\n");
                            proc.polyChanged();
                            panel->refresh();
                            panel->selectLayer (1);
                            panel->changed (true);
                            pump (30);
                            editor->select (0.0, 1.0);
                            {
                                const auto copied = panel->copyText();
                                panel->pasteText (copied);
                                pump (300);
                                const auto& two = proc.polyrhythm.layers[1];
                                bool cycleShown = false;
                                std::function<void (juce::Component&)> look = [&] (juce::Component& c)
                                {
                                    if (auto* row = dynamic_cast<LayerRow*> (&c))
                                        for (auto* child : row->getChildren())
                                            if (auto* combo = dynamic_cast<juce::ComboBox*> (child); combo != nullptr && combo->getTooltip().startsWith ("Length") && row->getY() > 0 && proc.polyrhythm.numLayers == 2)
                                                cycleShown = combo->getText() == "Cycle";   // the last row = layer 2
                                    for (auto* child : c.getChildren()) look (*child);
                                };
                                look (*polyPanel);
                                writePng (polyPanel->createComponentSnapshot (polyPanel->getLocalBounds()), "cycle-pasted.jpg");
                                check (two.length == 0.0 && two.loops == 1 && two.patternText() == "(- 2 3 4 5) - (- 8 9 10 11) -" && proc.polyrhythm.cycleBeats == 1.0 && cycleShown, ("a whole cycle pasted: the layer stays on Cycle (" + two.patternText() + ", " + std::to_string (two.length) + ")").c_str());
                            }

                            // Steps - / + and + Layer in beats.
                            proc.polyrhythm = gl::polyFromText ("POLY 1\nC 2 113 0 0.8 0 0 160 5 1\nM 0 10 0 1\nL 2 0 5 36 0.8 0 0 0 0 0 0 1 0\nP 1 2\n");
                            proc.polyChanged();
                            panel->selectLayer (0);
                            panel->refresh();
                            panel->changed (true);
                            auto stepsBox = [&] { return findComp<juce::Slider> (polyPanel, [] (juce::Slider& sl) { return sl.getTooltip().startsWith ("Steps\n"); }); };
                            stepsBox()->setValue (5.0, juce::sendNotificationSync);
                            is ("1 2 3 4 5", 5.0, "Steps 5 = 5 beats");
                            stepsBox()->setValue (4.0, juce::sendNotificationSync);
                            is ("1 2 3 4", 4.0, "Steps 4 = the last beat away");
                            click (button (polyPanel, "+ Layer"), "+ Layer");
                            check (proc.polyrhythm.numLayers == 2 && proc.polyrhythm.layers[1].length == 0.0 && gl::polyLayerBeats (proc.polyrhythm, 1) == 4.0 && gl::polyLayerBeats (proc.polyrhythm, 0) == 4.0, "in time: a new layer is in the cycle");
                            check (panel->selectedLayer == 1, "+ Layer: the new layer is the selected one");
                            pump (30);
                            stepsBox()->setValue (6.0, juce::sendNotificationSync);
                            check (proc.polyrhythm.layers[0].length == 0.0 && proc.polyrhythm.layers[0].pulses == 6 && proc.polyrhythm.cycleBeats == 4.0, "in time: Steps on a Cycle layer next to another one keeps it in the cycle");
                            stepsBox()->setValue (4.0, juce::sendNotificationSync);
                            if (inTime != nullptr) inTime->setToggleState (false, juce::sendNotificationSync);
                            panel->selectLayer (0);
                            press (0.1, 0, shift, false);
                            is ("1 2 3 4 5", 4.0, "off: Shift + left shares the time, as before");
                            proc.polyrhythm = wasRhythm;
                            proc.polyChanged();
                            panel->selectLayer (0);
                            panel->refresh();
                            panel->changed (true);
                        }
                        // Tap tempo: the button and the T key, half a second apart = about 120 BPM; not with Follow DAW tempo.
                        {
                            const auto wasRhythm = proc.polyrhythm;
                            auto* panel = dynamic_cast<PolyrhythmPanel*> (polyPanel);
                            auto* tap = findComp<juce::TextButton> (polyPanel, [] (juce::TextButton& b) { return b.getButtonText() == "Tap"; });
                            check (tap != nullptr && tap->isShowing() == polyPanel->isShowing() && tap->getWidth() >= 40, "tap tempo: the button is there");
                            proc.polyrhythm.followTempo = false;
                            proc.polyrhythm.bpm = 60.0;
                            panel->refresh();
                            const juce::KeyPress t ('t');
                            const double start = juce::Time::getMillisecondCounterHiRes();
                            if (tap != nullptr) tap->onClick();
                            check (proc.polyrhythm.bpm == 60.0, "tap tempo: one tap changes nothing");
                            pump (500); panel->keyPressed (t);
                            pump (500); panel->keyPressed (t);
                            const double real = 120000.0 / (juce::Time::getMillisecondCounterHiRes() - start);
                            check (std::abs (proc.polyrhythm.bpm - real) <= 2.0 && proc.polyrhythm.bpm == std::round (proc.polyrhythm.bpm), ("tap tempo: " + juce::String (proc.polyrhythm.bpm) + " BPM, tapped " + juce::String (real)).toRawUTF8());
                            const double tapped = proc.polyrhythm.bpm;
                            proc.polyrhythm.followTempo = true;
                            panel->refresh();
                            pump (200); panel->keyPressed (t);
                            check (proc.polyrhythm.bpm == tapped && tap != nullptr && ! tap->isEnabled(), "tap tempo: off with Follow DAW tempo");
                            proc.polyrhythm = wasRhythm;
                            proc.polyChanged();
                            panel->refresh();
                        }
                        // Fine: it stops at every small part of a split step (a silent one too), and Shift + drag anywhere.
                        const auto beforeFine = proc.polyrhythm;
                        gl::polySetPattern (proc.polyrhythm.layers[(size_t) 0], "(1 2 3 4 5 6 7 8) (- - 3 4 5 6 7 8) 3 4");
                        proc.polyChanged();
                        dynamic_cast<PolyrhythmPanel*> (polyPanel)->refresh();
                        lanes->mouseDown (at (0.13, 0.13)); lanes->mouseDrag (at (1.12, 0.13)); lanes->mouseUp (at (1.12, 0.13));
                        check (std::abs (proc.polyLoopStart.load() - 0.125) < 1.0e-9 && std::abs (proc.polyLoopEnd.load() - 1.125) < 1.0e-9,
                               ("Loop part: snaps to small parts: " + juce::String (proc.polyLoopStart.load()) + " to " + juce::String (proc.polyLoopEnd.load())).toRawUTF8());
                        auto shifted = [&] (double beat, double down)
                        {
                            const auto e = at (beat, down);
                            return juce::MouseEvent (e.source, e.position, juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier | juce::ModifierKeys::shiftModifier), 1.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                                     lanes, lanes, e.eventTime, e.mouseDownPosition, e.mouseDownTime, 1, beat != down);
                        };
                        lanes->mouseDown (shifted (2.3, 2.3)); lanes->mouseDrag (shifted (3.21, 2.3)); lanes->mouseUp (shifted (3.21, 2.3));
                        check (std::abs (proc.polyLoopStart.load() - 2.3) < 0.01 && std::abs (proc.polyLoopEnd.load() - 3.21) < 0.01,
                               ("Loop part: Shift + drag is free: " + juce::String (proc.polyLoopStart.load()) + " to " + juce::String (proc.polyLoopEnd.load())).toRawUTF8());
                        proc.setPolyLoop (0.0, 0.0);
                        proc.polyrhythm = beforeFine;
                        proc.polyChanged();
                        dynamic_cast<PolyrhythmPanel*> (polyPanel)->refresh();
                        // The mouse wheel over a knob, slider or number box scrolls the page: it never changes the value.
                        int sliders = 0, turned = 0;
                        std::function<void (juce::Component&)> wheelOver = [&] (juce::Component& c)
                        {
                            if (auto* sl = dynamic_cast<juce::Slider*> (&c))
                            {
                                const auto now = juce::Time::getCurrentTime();
                                const double before = sl->getValue();
                                const juce::Point<float> mid = sl->getLocalBounds().toFloat().getCentre();
                                for (float turn : { 0.5f, -0.5f, -0.5f })
                                {
                                    juce::MouseWheelDetails w {};
                                    w.deltaY = turn;
                                    sl->mouseWheelMove (juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), mid, juce::ModifierKeys(), 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                                                          sl, sl, now + juce::RelativeTime (turn), mid, now, 1, false), w);
                                    if (sl->getValue() != before) { ++turned; break; }
                                }
                                ++sliders;
                            }
                            for (auto* child : c.getChildren()) wheelOver (*child);
                        };
                        juce::Slider plain;   // the wheel is on here: the check does see a change
                        plain.setBounds (0, 0, 100, 24);
                        plain.setValue (5.0, juce::dontSendNotification);
                        wheelOver (plain);
                        check (turned == 1, "the wheel check works on a plain slider");
                        sliders = turned = 0;
                        wheelOver (*polyPanel);
                        check (sliders >= 9 && turned == 0, ("the wheel changes no knob in the Polyrhythm tab: " + juce::String (turned) + " of " + juce::String (sliders)).toRawUTF8());
                        proc.polyrhythm = kept;
                        proc.setPolyPlaying (true);
                        for (int i = 0; i < 300; ++i) { meterAudio.clear(); meterMidi.clear(); proc.processBlock (meterAudio, meterMidi); }
                        dynamic_cast<PolyrhythmPanel*> (polyPanel)->refresh();
                        pump (20);
                    }
                    // Own presets: a snapshot saved, the tab changed, the snapshot loaded = everything back (a test folder).
                    {
                        auto* panel = dynamic_cast<PolyrhythmPanel*> (polyPanel);
                        panel->snapshotFolder = outDir.getChildFile ("rhythm-presets-test");
                        panel->snapshotFolder.deleteRecursively();
                        const auto before = gl::polyToText (proc.polyrhythm);
                        check (panel->saveSnapshot ("Test 5 vs 7") && comboWithItem (root, "Test 5 vs 7") != nullptr
                               && comboWithItem (root, "Save as preset...") != nullptr, "a rhythm preset is saved and listed");
                        proc.polyrhythm.bpm = 133.0;
                        proc.polyrhythm.layers[0].pulses = 3;
                        panel->refresh();
                        pump (10);
                        check (panel->loadSnapshot (panel->snapshotFolder.getChildFile ("Test 5 vs 7.glpoly"))
                               && gl::polyToText (proc.polyrhythm) == before,
                               "loading a rhythm preset brings everything back");
                        panel->snapshotFolder.deleteRecursively();
                        panel->refreshPresetBox();
                        pump (10);

                        // One Undo for the whole app: a rhythm change, then a write into Play & Write; Ctrl + Z takes back
                        // the write (Play & Write opens), then the rhythm change (the Polyrhythm tab opens); Ctrl + Y redoes.
                        const auto rhythm0 = gl::polyToText (proc.polyrhythm);
                        const auto phrase0 = gl::phraseToText (proc.phrase);
                        panel->duplicateLayer (0);
                        const auto rhythm1 = gl::polyToText (proc.polyrhythm);
                        click (button (root, "Write to Play & Write"), "Write to Play & Write");
                        pump (10);
                        const auto phrase1 = gl::phraseToText (proc.phrase);
                        const juce::KeyPress undoKey ('z', juce::ModifierKeys::commandModifier, 0), redoKey ('y', juce::ModifierKeys::commandModifier, 0);
                        ed->keyPressed (undoKey);
                        pump (10);
                        check (gl::phraseToText (proc.phrase) == phrase0 && gl::polyToText (proc.polyrhythm) == rhythm1 && tabs->getCurrentTabIndex() == 1,
                               "Ctrl + Z takes back the write (Play & Write opens)");
                        ed->keyPressed (undoKey);
                        pump (10);
                        check (gl::polyToText (proc.polyrhythm) == rhythm0 && tabs->getCurrentTabIndex() == 5, "Ctrl + Z then takes back the rhythm change");
                        ed->keyPressed (redoKey);
                        ed->keyPressed (redoKey);
                        pump (10);
                        check (gl::polyToText (proc.polyrhythm) == rhythm1 && gl::phraseToText (proc.phrase) == phrase1 && tabs->getCurrentTabIndex() == 1,
                               "Ctrl + Y redoes both");
                        ed->keyPressed (undoKey);
                        ed->keyPressed (undoKey);
                        pump (10);
                        tabs->setCurrentTabIndex (5);
                        pump (10);
                        // Keep accents: on = the first hits come over as accented notes, off = none.
                        {
                            const auto phraseWas = gl::phraseToText (proc.phrase);
                            const auto stepsWas = proc.work.undoSteps, redoWas = proc.work.redoSteps;
                            auto* keep = findComp<juce::ToggleButton> (polyPanel, [] (juce::ToggleButton& t) { return t.getButtonText() == "Keep accents while writing"; });
                            check (keep != nullptr && keep->getToggleState(), "Keep accents is there, and on at first");
                            auto accented = [&] { return std::count_if (proc.phrase.notes.begin(), proc.phrase.notes.end(), [] (const gl::NoteEvent& n) { return n.accent; }); };
                            const auto before = accented();
                            click (button (root, "Write to Play & Write"), "Write to Play & Write");
                            pump (20);
                            check (accented() > before, "Write to Play & Write keeps the accents");
                            if (auto* play = findComp<PhrasePanel> (root, [] (auto&) { return true; })) writePng (play->createComponentSnapshot (play->getLocalBounds()), "accents-in-tab.png");
                            proc.phrase = gl::phraseFromText (phraseWas);
                            tabs->setCurrentTabIndex (5);
                            if (keep != nullptr) keep->setToggleState (false, juce::sendNotificationSync);
                            click (button (root, "Write to Play & Write"), "Write to Play & Write");
                            pump (20);
                            check (accented() == before, "Keep accents off: none are written");
                            if (keep != nullptr) keep->setToggleState (true, juce::sendNotificationSync);
                            proc.phrase = gl::phraseFromText (phraseWas);
                            proc.phraseChanged();
                            proc.work.undoSteps = stepsWas;
                            proc.work.redoSteps = redoWas;
                            tabs->setCurrentTabIndex (5);
                            pump (10);
                        }
                    }
                    check (findComp<juce::TextButton> (polyPanel, [] (juce::TextButton& b) { return b.getButtonText() == "1 step = ..." && b.isEnabled(); }) != nullptr,
                           "the 1 step = ... button is there");
                    {
                        const auto was = gl::polyToText (proc.polyrhythm);
                        gl::polySetStepBeats (proc.polyrhythm, 0, 1.0);   // 5 steps in 5 sixteenths: 4 times the BPM ... out of range at 90
                        check (gl::polyToText (proc.polyrhythm) == was, "1 step = 1 beat at 360 BPM: refused");
                        gl::polySetStepBeats (proc.polyrhythm, 0, 1.0 / 3.0);
                        dynamic_cast<PolyrhythmPanel*> (polyPanel)->refresh();
                        pump (20);
                        auto* box = findComp<juce::Slider> (polyPanel, [] (juce::Slider& c) { return c.getTooltip().startsWith ("Cycle"); });
                        check (box != nullptr && box->getTextFromValue (box->getValue()) == "5 1/3 beats", "a cycle between half beats is shown as it is");
                        proc.polyrhythm = gl::polyFromText (was);
                        dynamic_cast<PolyrhythmPanel*> (polyPanel)->refresh();
                        pump (20);
                    }
                    // A long cycle: up to 256 beats.
                    if (auto* cycleBox = findComp<juce::Slider> (polyPanel, [] (juce::Slider& c) { return c.getTooltip().startsWith ("Cycle"); }))
                    {
                        const double cycleWas = proc.polyrhythm.cycleBeats;
                        cycleBox->setValue (64.0, juce::sendNotificationSync);
                        pump (20);
                        check (proc.polyrhythm.cycleBeats == 64.0, "the Cycle box goes to 64 beats");
                        writePng (polyPanel->createComponentSnapshot (polyPanel->getLocalBounds()), "polymeter-cycle64.jpg");
                        cycleBox->setValue (300.0, juce::sendNotificationSync);
                        pump (20);
                        check (proc.polyrhythm.cycleBeats == 256.0, "the Cycle box stops at 256 beats");
                        writePng (polyPanel->createComponentSnapshot (polyPanel->getLocalBounds()), "polymeter-cycle256.jpg");
                        {
                            // The biggest layer: 256 steps of 4 = 1024 hits.
                            const auto was = gl::polyToText (proc.polyrhythm);
                            auto* rhythmPanel = dynamic_cast<PolyrhythmPanel*> (polyPanel);
                            std::vector<gl::PolyNode> steps (256);
                            for (auto& n : steps) n.parts.resize (4);
                            check (gl::polyStoreSteps (proc.polyrhythm.layers[0], steps) && proc.polyrhythm.layers[0].numHits == 1024, "a layer holds 1024 hits");
                            rhythmPanel->selectLayer (0);
                            rhythmPanel->changed (true);
                            pump (20);
                            writePng (polyPanel->createComponentSnapshot (polyPanel->getLocalBounds()), "polymeter-1024.jpg");
                            proc.polyrhythm = gl::polyFromText (was);
                            rhythmPanel->refresh();
                            pump (20);
                        }
                        cycleBox->setValue (cycleWas, juce::sendNotificationSync);
                        pump (20);
                    }
                    else check (false, "the Cycle box is there");
                    // Bar view: always there, the bars of the selected layer; the clicks on them change only that layer.
                    auto* rhythmPanel = dynamic_cast<PolyrhythmPanel*> (polyPanel);
                    rhythmPanel->selectLayer (0);
                    check (findComp<juce::TextButton> (polyPanel, [] (juce::TextButton& b)
                           { return b.getTooltip().startsWith ("Play / Stop") && b.getProperties()["look"].toString() == "round" && b.getWidth() == 40 && b.getHeight() == 40; }) != nullptr,
                           "Play is the round button of Play & Write");
                    auto* strip = findComp<BarsView> (polyPanel, [] (BarsView&) { return true; });
                    check (findComp<juce::ToggleButton> (polyPanel, [] (juce::ToggleButton& b) { return b.getButtonText().startsWith ("Bar view"); }) == nullptr, "no Bar view switch");
                    check (strip != nullptr && strip->isVisible() && proc.polyrhythm.layers[0].loops == 1, "the bars always show, 1 bar too");
                    if (strip != nullptr)
                    {
                        auto& l = proc.polyrhythm.layers[0];
                        const auto others = proc.polyrhythm.layers[1].patternText();
                        pump (40);
                        writePng (polyPanel->createComponentSnapshot (polyPanel->getLocalBounds()), "polymeter-one-bar.jpg");
                        // + Bar: a new bar at the end, as long as the box next to it says.
                        {
                            const auto before = proc.polyrhythm;
                            auto* size = findComp<juce::TextEditor> (strip, [] (juce::TextEditor&) { return true; });
                            auto* plus = findComp<juce::TextButton> (strip, [] (juce::TextButton& b) { return b.getButtonText() == "+ Bar"; });
                            check (size != nullptr && plus != nullptr && size->getText() == "4/4" && size->getRight() <= plus->getX(), "+ Bar: the size box is next to it");
                            size->setText ("7/8", juce::sendNotificationSync);
                            plus->onClick();
                            check (l.loops == 2 && gl::polyBarBeats (proc.polyrhythm, 0, 1) == 3.5 && gl::polyStepsPerBar (l)[1] == 7 && gl::polyBarBeats (proc.polyrhythm, 0, 0) == gl::polyBarBeats (before, 0, 0)
                                   && proc.polyrhythm.layers[1] == before.layers[1], "+ Bar with 7/8: a 7/8 bar at the end, bar 1 stays");
                            size->setText ("3/16", juce::sendNotificationSync);
                            size->onReturnKey();
                            check (l.loops == 3 && gl::polyBarBeats (proc.polyrhythm, 0, 2) == 0.75, "+ Bar: Enter in the box adds it too");
                            if (auto* typed = findComp<juce::TextEditor> (polyPanel, [] (juce::TextEditor& t) { return t.getTooltip().startsWith ("Pattern\n"); }))
                            {
                                const auto bars3 = proc.polyrhythm;
                                typed->setText ("x x x x", juce::sendNotificationSync);
                                typed->onReturnKey();
                                check (proc.polyrhythm == bars3 && typed->getTooltip().contains ("3 bars"), "typing a pattern never joins the bars");
                                typed->onEscapeKey();
                            }
                            else check (false, "the pattern box is there");
                            pump (300);
                            writePng (polyPanel->createComponentSnapshot (polyPanel->getLocalBounds()), "new-bar.jpg");
                            {
                                PolyrhythmPanel again (proc);   // the window closed and opened again
                                auto* sizeAgain = findComp<juce::TextEditor> (findComp<BarsView> (&again, [] (BarsView&) { return true; }), [] (juce::TextEditor&) { return true; });
                                check (sizeAgain != nullptr && sizeAgain->getText() == "3/16", "+ Bar: the box keeps its size when the window is opened again");
                            }
                            const auto three = proc.polyrhythm;
                            for (const char* wrong : { "", "7", "1/32" }) { size->setText (wrong, juce::sendNotificationSync); plus->onClick(); }
                            check (proc.polyrhythm == three, "+ Bar: a size that is not right adds nothing");
                            rhythmPanel->undo();
                            rhythmPanel->undo();
                            check (proc.polyrhythm == before, "+ Bar: two Undos take the two bars back");
                            size->setText ("4/4", juce::sendNotificationSync);
                            pump (20);
                        }
                        // Real clicks on a bar: at = its place, mods = the keys and the mouse button.
                        using Keys = juce::ModifierKeys;
                        auto click = [&] (juce::Point<float> at, int mods)
                        {
                            const auto now = juce::Time::getCurrentTime();
                            strip->mouseDown (juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), at, juce::ModifierKeys (mods),
                                                                0.0f, 0.0f, 0.0f, 0.0f, 0.0f, strip, strip, now, at, now, 1, false));
                            pump (20);
                        };
                        const juce::Point<float> first { 20.0f, 52.0f }, last { (float) strip->getWidth() - 20.0f, 52.0f };
                        const int left = Keys::leftButtonModifier, right = Keys::rightButtonModifier, alt = Keys::altModifier, shift = Keys::shiftModifier;
                        // A click on a bar: a box on it for its size.
                        {
                            const auto before = proc.polyrhythm;
                            strip->addBar (0);
                            pump (20);
                            click (last, left);
                            juce::TextEditor* onBar = nullptr;
                            for (auto* c : strip->getChildren()) if (auto* t = dynamic_cast<juce::TextEditor*> (c); t != nullptr && t->isVisible() && t->getY() > 26) onBar = t;
                            check (onBar != nullptr && onBar->getText() == "5/16" && onBar->getWidth() >= 80 && onBar->getRight() <= strip->getWidth(), "a click on a bar opens a box with its size");
                            if (onBar != nullptr)
                            {
                                writePng (polyPanel->createComponentSnapshot (polyPanel->getLocalBounds()), "bar-typed.jpg");
                                const auto opened = proc.polyrhythm;
                                onBar->onReturnKey();
                                check (! onBar->isVisible() && proc.polyrhythm == opened, "Enter without typing changes nothing");
                                click (last, left);
                                onBar->setText ("9", juce::sendNotificationSync);
                                onBar->onReturnKey();
                                check (onBar->isVisible() && l.loops == 2 && ! l.ownBars, "a size that is not right changes nothing, the box stays");
                                onBar->setText ("7/8", juce::sendNotificationSync);
                                onBar->onReturnKey();
                                check (! onBar->isVisible() && l.loops == 2 && gl::polyBarBeats (proc.polyrhythm, 0, 1) == 3.5 && gl::polyStepsPerBar (l)[1] == 7 && gl::polyBarBeats (proc.polyrhythm, 0, 0) == 1.25,
                                       "typing 7/8 on bar 2: 7 steps of 1/8, bar 1 stays");
                                click (first, left);
                                onBar->onEscapeKey();
                                check (! onBar->isVisible(), "Esc closes the box");
                                rhythmPanel->undo();
                            }
                            rhythmPanel->undo();
                            check (proc.polyrhythm == before, "Undo takes the typed size and the bar back");
                            pump (20);
                        }
                        click (first, left | shift);
                        check (strip->isVisible() && l.loops == 2 && ! l.ownBars, "Shift + click on a bar: one more bar, a copy");
                        click (last, left | shift);
                        check (l.loops == 3, "Shift + click on bar 2: a third bar");
                        click (last, right | shift);
                        check (l.loops == 2, "Shift + right click on a bar: it goes away");
                        click (last, left | alt);
                        check (l.ownBars && l.barBeats[0] == 1.25 && l.barBeats[1] == 1.5 && gl::polyStepsPerBar (l) == std::vector<int> ({ 5, 6 }),
                               "Alt + click on bar 2: one step more, bar 1 stays");
                        click (first, right | alt);
                        check (l.barBeats[0] == 1.0 && l.barBeats[1] == 1.5 && gl::polyStepsPerBar (l) == std::vector<int> ({ 4, 6 }),
                               "Alt + right click on bar 1: one step fewer, bar 2 stays");
                        click (first, left | alt);
                        check (proc.polyrhythm.layers[1].patternText() == others && ! proc.polyrhythm.layers[1].ownBars && strip->effectText().startsWith ("Only layer 1"),
                               "the other layers do not change, and the strip says so");
                        strip->setBar (0, 3.5);
                        strip->setBar (1, 4.5);
                        pump (40);
                        check (gl::polyBarsText (l) == "7/8 9/8" && gl::polyStepsPerBar (l) == std::vector<int> ({ 14, 18 }), "the strip sets 7/8 and 9/8");
                        for (int k : { 7, 21 }) gl::polyToggleRest (l, k);
                        rhythmPanel->refresh();
                        {
                            juce::AudioBuffer<float> ba (2, 512);
                            juce::MidiBuffer bm;
                            proc.setPolyPlaying (true);
                            for (int k = 0; k < 120; ++k) { ba.clear(); bm.clear(); proc.processBlock (ba, bm); }
                            pump (40);
                            writePng (polyPanel->createComponentSnapshot (polyPanel->getLocalBounds()), "polymeter-bars.jpg");
                            proc.setPolyPlaying (false);
                        }
                        // The step editor adds and removes bars too.
                        if (auto* tree = findComp<RhythmTreeView> (polyPanel, [] (RhythmTreeView&) { return true; }))
                        {
                            tree->addBeside ({ 1 });
                            check (l.loops == 3 && l.barBeats[2] == 4.5, "step editor: one more bar, a copy");
                            tree->remove ({ 0 });
                            check (l.loops == 2 && l.barBeats[0] == 4.5 && l.barBeats[1] == 4.5, "step editor: a bar removed, with its length");
                        }
                        else check (false, "the step editor is there");
                        rhythmPanel->undo();
                        rhythmPanel->undo();
                        pump (20);
                        check (gl::polyBarsText (proc.polyrhythm.layers[0]) == "7/8 9/8", "Undo brings the bars back");
                        for (int k = 0; k < 6; ++k) strip->addBar (0);
                        pump (20);
                        pump (300);   // the switches come to rest
                        writePng (polyPanel->createComponentSnapshot (polyPanel->getLocalBounds()), "polymeter-many-bars.jpg");
                        while (l.loops > 2) strip->removeBar (l.loops - 1);
                        strip->setBar (0, 1.25);
                        strip->setBar (1, 1.25);
                        strip->keepOnly (0);
                        pump (20);
                        check (l.loops == 1 && ! l.ownBars && l.length == 1.25 && l.pulses == 5 && strip->isVisible(), "keep only this bar: back to 1 bar");
                        click (first, left | alt);
                        check (l.loops == 1 && l.length == 1.5 && l.pulses == 6, "Alt + click on the only bar: the layer gets one step longer");
                        click (first, right | shift);
                        check (l.loops == 1, "the only bar cannot be removed");
                        click (first, right | alt);
                        check (l.length == 1.25 && l.pulses == 5, "Alt + right click takes the step back");
                    }
                }
                proc.setPolyPlaying (false);
            }
            // Moving a layer: the 5-sixteenth layer from the top to the bottom, then Undo puts it back.
            {
                auto* panel = dynamic_cast<PolyrhythmPanel*> (polyPanel);
                panel->moveLayer (0, 2);
                pump (60);
                check (proc.polyrhythm.layers[2].length == 1.25 && proc.polyrhythm.layers[0].length == 1.75
                       && panel->selectedLayer == 2, "a layer moves to another place");
                panel->undo();
                check (proc.polyrhythm.layers[0].length == 1.25, "Undo puts the moved layer back");
                // The same by dragging its chip: the colour goes with the layer, the rows slide into place.
                const int colour = proc.polyrhythm.layers[0].colour;
                std::vector<LayerRow*> layerRows;
                for (auto* c : panel->getChildren()) if (auto* r = dynamic_cast<LayerRow*> (c)) layerRows.push_back (r);
                if (layerRows.size() == 3)
                {
                    panel->dragLayer (0, layerRows[0]->getScreenBounds().getCentreY());
                    panel->dragLayer (0, layerRows[2]->getScreenBounds().getCentreY());
                    check (panel->sliding(), "the other rows slide while a layer is dragged");
                    panel->dropLayer();
                    pump (400);
                    check (proc.polyrhythm.layers[2].length == 1.25 && proc.polyrhythm.layers[2].colour == colour,
                           "a dragged layer lands at the bottom with its colour");
                    check (! panel->sliding(), "the rows come to rest");
                    panel->undo();
                }
                else check (false, "three layer rows");
            }

            selectItem (comboWithItem (root, "2 to 8 (7 layers)"), "2 to 8 (7 layers)");
            check (proc.polyrhythm.numLayers == 7, "polyrhythm preset gives 7 layers");
            juce::AudioBuffer<float> audio (2, 512);
            juce::MidiBuffer midi;
            for (int i = 0; i < 20; ++i) { audio.clear(); midi.clear(); proc.processBlock (audio, midi); }   // earlier previews
            proc.allLiveNotesOff();
            for (int i = 0; i < 4; ++i) { audio.clear(); midi.clear(); proc.processBlock (audio, midi); }
            proc.setPolyPlaying (true);
            float loudest = 0.0f;
            int ons = 0, offs = 0, otherChannel = 0;
            auto run = [&] (int blocks)
            {
                for (int i = 0; i < blocks; ++i)
                {
                    audio.clear();
                    midi.clear();
                    proc.processBlock (audio, midi);
                    loudest = std::max (loudest, audio.getMagnitude (0, 0, 512));
                    for (const auto meta : midi)
                    {
                        const auto m = meta.getMessage();
                        if (! m.isNoteOnOrOff()) continue;   // setup messages are fine
                        (m.isNoteOn() ? ons : offs) += 1;
                        otherChannel += m.getChannel() != 10 ? 1 : 0;
                    }
                }
            };
            run (60);
            check (loudest > 0.05f, "polyrhythm hits are heard");
            check (ons > 10 && otherChannel == 0, "polyrhythm hits are MIDI notes on channel 10");
            check (offs >= ons - 7, "polyrhythm notes end");
            setParam (proc, ParamIDs::synthOn, 0);
            run (40);   // hits from before still fade out
            loudest = 0.0f;
            const int onsBefore = ons;
            run (40);
            check (loudest < 1.0e-4f && ons > onsBefore, "built-in sound off: MIDI only");
            setParam (proc, ParamIDs::synthOn, 1);
            // Follow DAW tempo: the cycles follow Guitar Lab's own Play (4-beat cycle = one bar).
            proc.polyrhythm.followTempo = true;
            proc.polyChanged();
            proc.setInternalPlaying (true, 6.0);
            run (10);
            check (std::abs (proc.polyPosition.load() - proc.playheadBeat.load()) < 1.0e-6, "follow tempo locks to Play");
            proc.setInternalPlaying (false);
            proc.polyrhythm.followTempo = false;
            proc.polyChanged();
            run (2);
            pump (40);
            writePng (polyPanel->createComponentSnapshot (polyPanel->getLocalBounds()), "polyrhythm-playing.jpg");
            ed->setSize (1600, 900);
            pump (40);
            writePng (polyPanel->createComponentSnapshot (polyPanel->getLocalBounds()), "polyrhythm-wide.jpg");
            ed->setSize (1100, 560);
            tabs->setCurrentTabIndex (4);
            check (! proc.isPolyPlaying(), "another tab stops the polyrhythm");
        }
        }
        if (part >= 5)   // part 3 plays the first series
        {
            tabs->setCurrentTabIndex (5);
            polySetPattern (proc.polyrhythm.layers[0], "((1 2 3) 4) (5 6 (7 8)) (9 (10 11 (12 13)) 14 15 16) 17 (18 19 20 21 22)");
            proc.polyChanged();
            auto* rhythmPanel = dynamic_cast<PolyrhythmPanel*> (tabs->getCurrentContentComponent());
            rhythmPanel->refresh();
            rhythmPanel->selectLayer (0);
            pump (40);
            auto* tree = findComp<RhythmTreeView> (rhythmPanel, [] (auto&) { return true; });
            check (tree != nullptr, "step editor found");
            if (tree != nullptr) randomClicks (*tree, part + 3);
        }
        if (runs (4))
        {
        tabs->setCurrentTabIndex (4);
        auto* quiz = comboWithItem (root, "Ear: interval");
        selectItem (quiz, "Ear: interval");
        picture ("interval");
        selectItem (quiz, "Ear: chord type");
        picture ("ear");

        // The question must sound, but neither instrument should light up before the answer.
        auto* neck = findComp<FretboardComponent> (root, [] (auto&) { return true; });
        auto* keys = findComp<PianoComponent> (root, [] (auto&) { return true; });
        auto neckBefore = snap (*neck);
        auto keysBefore = snap (*keys);
        proc.soundingFret[0] = 3;
        auto unchanged = [&] (juce::Component* c, const juce::Image& before)
        {
            auto during = snap (*c);
            for (int y = 0; y < before.getHeight(); ++y)
                for (int x = 0; x < before.getWidth(); ++x)
                    if (before.getPixelAt (x, y) != during.getPixelAt (x, y)) return false;
            return true;
        };
        check (unchanged (neck, neckBefore), "fretboard gives away ear question");
        check (unchanged (keys, keysBefore), "piano gives away ear question");
        const int asked = proc.trainer.totalAsked();
        click (button (root, "Reset stats"), "reset");
        check (proc.trainer.totalAsked() == asked && asked > 0, "one click must not erase practice history");
        click (button (root, "Confirm reset"), "confirm reset");
        check (proc.trainer.totalAsked() == 0, "confirmed reset clears history");

        // Back: the question before comes back ("1 back"); Next goes forward through it before asking a new one.
        {
            auto prompt = [&] { auto* l = findComp<juce::Label> (root, [] (juce::Label& x) { return x.getText().startsWith ("Listen"); });
                                return l != nullptr ? l->getText() : juce::String(); };
            click (button (root, "Next"), "Next");
            const auto first = proc.work.question->shown;
            click (button (root, "Next"), "Next");
            const auto second = proc.work.question->shown;
            click (button (root, "Back"), "Back");
            check (proc.work.question->shown == first && prompt().contains ("(1 back)"), "Back shows the question before");
            click (button (root, "Next"), "Next");
            check (proc.work.question->shown == second && ! prompt().contains ("back"), "Next goes forward to the newest question");
            // Play again follows the "Play as" boxes: only "All at once" ticked = the open question is played all at once.
            auto setTick = [&] (const char* name, bool on) { if (auto* t = toggle (root, name)) { t->setToggleState (on, juce::dontSendNotification); t->onClick(); } };
            setTick ("All at once", true);
            setTick ("Top to bottom", false);
            setTick ("Bottom to top", false);
            check (proc.work.question->strum == gl::ChordStrum::Together && prompt().contains ("all notes at once"),
                   "unticking the way it was played changes the open chord question");
            setTick ("Top to bottom", true);
            setTick ("All at once", false);
            // The strum is timed on the audio thread: 40 ms between strings, the same every time.
            click (button (root, "Play again"), "Play again");
            std::vector<long long> ons;
            juce::AudioBuffer<float> strumAudio (2, 512);
            juce::MidiBuffer strumMidi;
            for (long long at = 0; at < 512 * 100; at += 512)
            {
                strumAudio.clear();
                strumMidi.clear();
                proc.processBlock (strumAudio, strumMidi);
                for (const auto meta : strumMidi)
                    if (meta.getMessage().isNoteOn()) ons.push_back (at + meta.samplePosition);
            }
            // (the tool's sample rate is not known here: every gap must be the same, 40 ms at 44.1 to 96 kHz)
            bool even = ons.size() >= 3 && ons.size() == proc.work.question->shown.size() && ons[1] - ons[0] >= 1764 && ons[1] - ons[0] <= 3840;
            for (size_t i = 1; i < ons.size(); ++i)
                even = even && ons[i] - ons[i - 1] == ons[1] - ons[0];
            check (even, "the trainer's strum is 40 ms between strings, to the sample");
            // The built-in sound: the same note picked again (after a different wait) sounds exactly the same.
            {
                gl::PluckSynth pluck;
                pluck.prepare (48000.0);
                auto pick = [&pluck] (int waitSamples)
                {
                    juce::AudioBuffer<float> wait (2, waitSamples), out (2, 4096);
                    juce::MidiBuffer off, on;
                    off.addEvent (juce::MidiMessage::noteOff (2, 52), 0);
                    on.addEvent (juce::MidiMessage::noteOn (2, 52, (juce::uint8) 100), 0);
                    wait.clear();
                    pluck.render (wait, off);
                    out.clear();
                    pluck.render (out, on);
                    return out;
                };
                const auto first = pick (100);
                const auto second = pick (1234);
                bool same = true;
                for (int i = 0; i < 4096; ++i) same = same && std::abs (first.getSample (0, i) - second.getSample (0, i)) < 1.0e-6f;
                check (same, "the built-in sound: a note picked again sounds exactly the same");
            }
        }
        clearSounding (proc);
        tabs->setCurrentTabIndex (0);
        proc.liveNoteOn (0, 3);
        juce::AudioBuffer<float> audio (2, 512);
        juce::MidiBuffer midi;
        auto process = [&] { audio.clear(); midi.clear(); proc.processBlock (audio, midi); };
        process();
        check (proc.soundingFret[0] == 3, "preview note starts");
        ed.reset();
        process();
        check (proc.soundingFret[0] == -1, "closing the editor releases preview notes");

        // Notes played while the DAW has no editor must not turn up as step input on reopening.
        auto plucked = pluck (0.45, [] (double) { return 110.0; });
        feed (proc, plucked);
        feed (proc, silence (0.35));
        ed.reset (proc.createEditor());
        GuitarLabProcessor::TrackedEvent old;
        check (proc.popTrackedEvents (&old, 1) == 0, "stale note replayed on reopen");
        ed->setVisible (true);
        tabs = findComp<juce::TabbedComponent> (ed.get(), [] (auto&) { return true; });
        tabs->setCurrentTabIndex (1);

        // Ctrl + Z takes a change back, Ctrl + Y brings it back again.
        if (auto* write = findComp<PhrasePanel> (ed.get(), [] (auto&) { return true; }))
        {
            const auto lick = proc.phrase.notes.size();
            const juce::KeyPress ctrlZ ('z', juce::ModifierKeys::ctrlModifier, 0), ctrlY ('y', juce::ModifierKeys::ctrlModifier, 0);
            click (button (write, "Clear"), "clear phrase");
            write->keyPressed (ctrlZ);
            check (lick > 0 && proc.phrase.notes.size() == lick, "Ctrl + Z brings the cleared notes back");
            write->keyPressed (ctrlY);
            check (proc.phrase.notes.empty(), "Ctrl + Y clears them again");
            write->keyPressed (ctrlZ);
            check (proc.phrase.notes.size() == lick, "Ctrl + Z after Ctrl + Y");

            // 7/8 from bar 3 on: the bar lines and the ruler follow (a picture to check by eye).
            const auto saved = proc.phrase;
            proc.phrase.setMeterFrom (2, 7, 8, { 3, 2, 2 });
            proc.phrase.setTempoFrom (3, 140.0, 100.0);
            proc.phraseChanged();
            write->refresh();
            picture ("meters");
            if (auto* view = findComp<juce::Viewport> (write, [] (juce::Viewport& v) { return dynamic_cast<TabView*> (v.getViewedComponent()) != nullptr; }))
            {
                pump (80);
                writePng (view->createComponentSnapshot (view->getLocalBounds()), "meters-tab.jpg");
                // The mouse wheel over the tab view never moves it sideways.
                for (int i = 0; i < 4; ++i) click (button (write, "+"), "zoom in");   // the phrase is wider than the view
                pump (40);
                view->setViewPosition (0, 0);
                auto* tabView = view->getViewedComponent();
                const juce::MouseEvent wheelAt (juce::Desktop::getInstance().getMainMouseSource(), { 100.0f, 80.0f }, {}, 1.0f, 0.0f, 0.0f,
                                                0.0f, 0.0f, tabView, tabView, juce::Time::getCurrentTime(), { 100.0f, 80.0f },
                                                juce::Time::getCurrentTime(), 1, false);
                juce::MouseWheelDetails down {};
                down.deltaY = -0.5f;
                tabView->mouseWheelMove (wheelAt, down);
                check (tabView->getWidth() > view->getWidth() && view->getViewPositionX() == 0, "mouse wheel moves the tab view sideways");
                click (button (write, "Fit"), "zoom to fit");
            }
            proc.phrase = saved;
            proc.phraseChanged();
            write->refresh();

            // Tap rhythm: three notes written side by side get the tapped rhythm (snapped to 1/4); the note after them
            // moves along; Esc changes nothing.
            auto* tapTab = findComp<TabView> (write, [] (auto&) { return true; });
            auto* snap = findComp<juce::ComboBox> (write, [] (juce::ComboBox& b) { return b.getTooltip().startsWith ("Snap"); });
            if (tapTab != nullptr && snap != nullptr)
            {
                setParam (proc, ParamIDs::internalBpm, 120.0f);
                snap->setSelectedId (5);   // 1/4
                Phrase riff;
                riff.lengthBeats = 8.0;
                for (int i = 0; i < 3; ++i) { NoteEvent n; n.string = 1; n.fret = 3 + 2 * i; n.start = i * 0.25; n.length = 0.25; riff.notes.push_back (n); }
                NoteEvent after; after.string = 2; after.fret = 5; after.start = 1.0; after.length = 0.5; riff.notes.push_back (after);
                auto tapRun = [&] (bool escape)
                {
                    proc.phrase = riff;
                    proc.phraseChanged();
                    write->refresh();
                    tapTab->selection = { 0, 1, 2 };
                    tapTab->selected = 0;
                    click (button (write, "Tap rhythm"), "tap rhythm");
                    feed (proc, silence (2.05));   // the count-in bar (4/4 at 120 = 2 s), then Play
                    const juce::KeyPress j ('j', 0, 0);
                    if (escape) { write->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)); pump (40); return; }
                    write->keyPressed (j); pump (40);   // ~ beat 0
                    feed (proc, silence (0.5));
                    write->keyPressed (j); pump (40);   // ~ beat 1
                    feed (proc, silence (0.5));
                    write->keyPressed (j); pump (40);   // ~ beat 2: the last step, done
                };
                auto startOf = [&] (int string, int fret)
                {
                    for (const auto& n : proc.phrase.notes) if (n.string == string && n.fret == fret) return n.start;
                    return -1.0;
                };
                tapRun (false);
                check (std::abs (startOf (1, 3)) < 1e-9 && std::abs (startOf (1, 5) - 1.0) < 1e-9 && std::abs (startOf (1, 7) - 2.0) < 1e-9,
                       "tap rhythm: the taps set the starts (0, 1, 2)");
                check (std::abs (startOf (2, 5) - 2.5) < 1e-9, "tap rhythm: the note after the selection moves along");
                check (! proc.isInternalPlaying() && proc.playbackPhrase == nullptr, "tap rhythm: Play stops and the backing goes when done");
                tapRun (true);
                check (std::abs (startOf (1, 5) - 0.25) < 1e-9 && std::abs (startOf (2, 5) - 1.0) < 1e-9 && ! proc.isInternalPlaying(),
                       "tap rhythm: Esc puts everything back");
                proc.phrase = saved;
                proc.phraseChanged();
                write->refresh();
            }
            else check (false, "tap rhythm controls not found");
        }
        else check (false, "Play & Write panel not found");

        auto* count = toggle (ed.get(), "Count-in");
        auto* rec = button (ed.get(), "Record guitar");
        if (count && rec)
        {
            const auto size = proc.phrase.notes.size();
            count->setToggleState (false, juce::dontSendNotification);
            rec->setToggleState (true, juce::dontSendNotification);
            click (rec, "start recording");
            feed (proc, plucked);
            feed (proc, silence (0.35));
            ed.reset();
            check (! proc.recordingGuitar.load() && proc.phrase.notes.size() > size, "editor close preserves recorded notes");
        }
        else check (false, "record controls unavailable after reopen");

        // A host may send bigger blocks than prepareToPlay said: the notes must be the same as with normal blocks.
        auto notesWithBlocks = [&] (int block)
        {
            GuitarLabProcessor p;
            p.prepareToPlay (48000.0, 512);
            auto sound = pluck (0.6, [] (double) { return 196.0; });
            auto rest = silence (0.4);
            sound.insert (sound.end(), rest.begin(), rest.end());
            std::vector<std::array<int, 3>> notes; // sample, status, note
            juce::AudioBuffer<float> buf (2, block);
            for (size_t pos = 0; pos < sound.size(); pos += (size_t) block)
            {
                const int n = (int) std::min<size_t> ((size_t) block, sound.size() - pos);
                buf.setSize (2, n, false, false, true);
                buf.clear();
                buf.copyFrom (0, 0, sound.data() + pos, n);
                juce::MidiBuffer midi;
                p.processBlock (buf, midi);
                for (const auto meta : midi)
                    if (meta.getMessage().isNoteOnOrOff())
                        notes.push_back ({ (int) pos + meta.samplePosition, meta.data[0] & 0xF0, meta.getMessage().getNoteNumber() });
            }
            return notes;
        };
        const auto normal = notesWithBlocks (512), big = notesWithBlocks (1536);
        check (! normal.empty(), "pluck is tracked");
        check (normal == big, "bigger blocks than promised change the tracked notes");

        // Built-in sound: a soft note (a palm mute, velocity 85) after a damped note on the same string is a new pluck.
        {
            PluckSynth synth;
            synth.prepare (48000.0);
            juce::AudioBuffer<float> sound (2, 16000);
            sound.clear();
            juce::MidiBuffer notes;
            notes.addEvent (juce::MidiMessage::noteOn (2, 48, (juce::uint8) 100), 0);
            notes.addEvent (juce::MidiMessage::noteOff (2, 48), 3000);
            notes.addEvent (juce::MidiMessage::noteOn (2, 48, (juce::uint8) 85), 12000);
            synth.render (sound, notes);
            const float first = sound.getRMSLevel (0, 0, 2000), second = sound.getRMSLevel (0, 12000, 2000);
            check (second > 0.4f * first, "a soft note after a damped one is not picked again (palm mute silent)");
        }
        {
            // Every Polyrhythm sound fades out at its end: a sound cut off while still ringing clicks (crackles when dense).
            for (int s = 0; s < (int) gl::PolySound::NumSounds; ++s)
            {
                gl::PercussionVoices hits;
                hits.prepare (48000.0);
                std::vector<float> wave (48000 * 6, 0.0f);   // the crash rings for 5.4 s
                hits.trigger ((gl::PolySound) s, 36, 1.0f);
                hits.render (wave.data(), (int) wave.size());
                int last = (int) wave.size() - 1;
                while (last > 0 && wave[(size_t) last] == 0.0f) --last;
                float peak = 0.0f;
                for (float v : wave) peak = std::max (peak, std::abs (v));
                check (peak > 0.01f && std::abs (wave[(size_t) last]) < 0.002f * peak,
                       ("polyrhythm sound ends without a click: " + gl::polySoundName ((gl::PolySound) s)).c_str());

                // Fast hits sound like a lone one: the hit before does not ring on under them.
                std::vector<float> fast (48000 * 2, 0.0f);
                const int gap = 3637, part = 1680;   // 16ths at 198 BPM, and the first 35 ms of a hit
                for (int h = 0; h < 10; ++h)
                {
                    hits.trigger ((gl::PolySound) s, 36, 1.0f);
                    hits.render (fast.data() + h * gap, gap);
                }
                auto level = [part] (const float* x) { double e = 0.0; for (int i = 0; i < part; ++i) e += x[i] * x[i]; return e; };
                double most = 0.0;
                for (int h = 1; h < 10; ++h)
                    most = std::max (most, std::abs (10.0 * std::log10 (level (fast.data() + h * gap) / level (wave.data()))));
                check (most < 1.5, ("polyrhythm fast hits sound the same: " + gl::polySoundName ((gl::PolySound) s) + " " + std::to_string (most) + " dB").c_str());
            }
        }
        }
        if (runs (4))
        {
            // Loop part: beats 1 to 2.5 of a 4 beat rhythm, over and over, on the exact sample, in uneven blocks.
            auto owned = std::make_unique<GuitarLabProcessor>();   // big: not on the stack
            auto& p = *owned;
            p.setPlayConfigDetails (2, 2, 48000.0, 512);
            p.prepareToPlay (48000.0, 512);
            p.polyrhythm = gl::polyFromText ("POLY 1\nC 4 120 0 0.8 0 0 160 5 1\nM 0 10 0 1\nL 4 0 5 36 0.8 0 0 0 0 0 0 1 0\nP 1 2 3 4\n");
            p.setPolyLoop (1.0, 2.5);
            auto hits = [&] (double seconds)
            {
                std::vector<double> at;
                p.polyChanged();
                p.setPolyPlaying (true);
                const int sizes[] = { 512, 480, 333, 512, 64, 511 };
                long long done = 0;
                for (int k = 0; done < (long long) (48000 * seconds); ++k)
                {
                    juce::AudioBuffer<float> buf (2, sizes[k % 6]);
                    buf.clear();
                    juce::MidiBuffer midi;
                    p.processBlock (buf, midi);
                    for (auto m : midi) if (m.getMessage().isNoteOn() && m.getMessage().getChannel() == 10 && done + m.samplePosition < (long long) (48000 * seconds) - 2)   // the last block runs on past the end
                        at.push_back ((double) (done + m.samplePosition) / 48000.0);
                    done += buf.getNumSamples();
                }
                p.setPolyPlaying (false);
                return at;
            };
            const auto looped = hits (30.0);   // beats 0, 1, then again after 1.5 beats (0.75 s)
            bool right = looped.size() == 80;
            for (size_t i = 0; i < looped.size(); ++i)
                right = right && std::abs (looped[i] - ((double) (i / 2) * 0.75 + (i % 2) * 0.5)) < 0.0001;
            check (right, ("Loop part: every hit at its time (" + std::to_string (looped.size()) + " hits)").c_str());
            p.polyrhythm.rampOn = true;   // Speed up: 5 BPM faster each time round
            const auto faster = hits (3.0);
            check (faster.size() > 8 && std::abs ((faster[4] - faster[2]) - 1.5 * 60.0 / 125.0) < 0.02 && std::abs (p.polyBpmNow.load() - 140.0) < 5.1 && p.polyRound.load() >= 4,
                   ("Loop part: Speed up counts the times round, now " + std::to_string (p.polyBpmNow.load()) + " BPM, round " + std::to_string (p.polyRound.load())).c_str());
            p.polyrhythm.rampOn = false;
            p.setPolyLoop (0.0, 0.0);
            const auto whole = hits (4.0);
            check (whole.size() == 8 && ! p.polyLooping.load(), "Loop part off: the whole rhythm again");
            {
                // Stop: a crash or a china that still rings ends too.
                for (auto sound : { gl::PolySound::Crash, gl::PolySound::China })
                {
                    p.polyrhythm.layers[0].sound = sound;
                    float playing = 0.0f, stopped = 0.0f;
                    p.polyChanged();
                    p.setPolyPlaying (true);
                    for (int k = 0; k < 40; ++k)
                    {
                        if (k == 20) p.setPolyPlaying (false);
                        juce::AudioBuffer<float> buf (2, 512);
                        buf.clear();
                        juce::MidiBuffer midi;
                        p.processBlock (buf, midi);
                        if (k == 19) playing = buf.getMagnitude (0, 512);
                        if (k > 20) stopped = std::max (stopped, buf.getMagnitude (0, 512));   // block 20 = the 6 ms fade
                    }
                    check (playing > 0.01f && stopped == 0.0f, ("Stop ends the " + gl::polySoundName (sound) + ": " + std::to_string (playing) + " then " + std::to_string (stopped)).c_str());
                }
            }
        }
        if (runs (4))
        {
            // Slow kicks through the whole plugin, in uneven blocks: every one is the same wave.
            auto owned = std::make_unique<GuitarLabProcessor>();   // big: not on the stack
            auto& p = *owned;
            p.setPlayConfigDetails (2, 2, 48000.0, 512);
            p.prepareToPlay (48000.0, 512);
            p.polyrhythm = gl::polyFromText ("POLY 1\nC 17 198 0 0.27 0 0 68 5 4\nM 0 10 0 1\nL 5 0 5 76 0.8 0 0 0 0 2 0 1 0\nP 1 2 3 4 5\n");
            p.polyChanged();
            p.setPolyPlaying (true);
            std::vector<float> wave;
            const int sizes[] = { 512, 480, 333, 512, 64, 511 };
            for (int k = 0; wave.size() < 48000 * 6; ++k)
            {
                juce::AudioBuffer<float> buf (2, sizes[k % 6]);
                buf.clear();
                juce::MidiBuffer midi;
                p.processBlock (buf, midi);
                wave.insert (wave.end(), buf.getReadPointer (0), buf.getReadPointer (0) + buf.getNumSamples());
            }
            std::vector<size_t> starts;
            for (size_t i = 0; i < wave.size() && starts.size() < 6; ++i)
                if (std::abs (wave[i]) > 1.0e-6f && (starts.empty() || i > starts.back() + 40000)) starts.push_back (i);
            float worst = 0.0f, peak = 0.0f;
            for (size_t h = 1; h + 1 < starts.size(); ++h)
                for (size_t i = 0; i < 24000; ++i)
                {
                    peak  = std::max (peak, std::abs (wave[starts[0] + i]));
                    worst = std::max (worst, std::abs (wave[starts[h] + i] - wave[starts[0] + i]));
                }
            check (starts.size() >= 5 && peak > 0.01f && worst < 0.01f * peak,
                   ("slow kicks are the same: " + std::to_string (starts.size()) + " hits, peak " + std::to_string (peak) + ", difference " + std::to_string (worst)).c_str());
            std::cout << "slow kicks: " << starts.size() << " hits, peak " << peak << ", difference " << worst << std::endl;
        }
        if (runs (8))
        {
            // Song Chords: a made-up song file (C Am F G, two beats of silence first) from the file to the tab.
            tabs->setCurrentTabIndex (6);
            pump (50);
            auto* song = findComp<SongPanel> (root, [] (auto&) { return true; });
            auto* view = findComp<SongView> (root, [] (auto&) { return true; });
            check (song != nullptr && view != nullptr, "Song Chords panel not found");
            picture ("song-empty");
            const auto wav = outDir.getChildFile ("Made-up song.wav");
            writeSong (wav);
            auto wait = [&] { for (int i = 0; i < 400 && proc.songPlayer.job != nullptr; ++i) { pump (25); song->timerTick(); } pump (60); };
            song->openFile (outDir.getChildFile ("not there.wav"));
            check (proc.song.beats.empty() && proc.work.songProblem.isNotEmpty(), "song: a missing file is reported");
            song->openFile (wav);
            check (proc.songPlayer.job != nullptr, "song: the analysis runs on its own thread");
            wait();
            auto names = [&] { juce::StringArray n; for (auto& c : proc.song.chords) if (! c.name.empty()) n.add (juce::String (c.name)); return n.joinIntoString (" "); };
            check (names() == "C Am F G C Am F G C Am F G C Am F G", ("song: chords " + names()).toRawUTF8());
            check (std::abs (proc.song.bpm - 120.0) < 2.0 && proc.song.beatsPerBar == 4, "song: tempo");
            song->timerTick();
            wait();
            check (proc.songPlayer.isOpen() && ! proc.work.songPeaks.empty(), "song: ready to play, with its picture");
            picture ("song-chords");
            writePng (snap (*root), "song-small-window.png");
            {
                // The smallest window: every tab name in the header can be read in full.
                int tabNames = 0, cut = 0;
                std::function<void (juce::Component&)> look = [&] (juce::Component& c)
                {
                    if (auto* b = dynamic_cast<juce::TabBarButton*> (&c); b != nullptr && b->isVisible() && b->getHeight() > 0)
                    {
                        ++tabNames;
                        const auto font = b->getLookAndFeel().getTabButtonFont (*b, (float) b->getHeight());
                        if (juce::GlyphArrangement::getStringWidthInt (font, b->getButtonText()) > b->getTextArea().getWidth()) ++cut;
                    }
                    for (auto* child : c.getChildren()) look (*child);
                };
                look (*root);
                check (tabNames >= 7 && cut == 0, ("song: " + juce::String (cut) + " of " + juce::String (tabNames) + " tab names cut off").toRawUTF8());
            }

            // Playing: the sound comes out, the green line moves, the chord is shown.
            auto* play = button (song, "Play");
            click (play, "song play");
            pump (300);
            float loud = 0.0f;
            for (int n = 0; n < 300; ++n)
            {
                juce::AudioBuffer<float> buf (2, 512);
                buf.clear();
                juce::MidiBuffer midi;
                proc.processBlock (buf, midi);
                loud = std::max (loud, buf.getMagnitude (0, 512));
                if (n % 20 == 0) pump (5);
            }
            song->timerTick();
            check (loud > 0.02f && view->playhead > 1.0 && view->sounding >= 0, "song: plays and moves");
            check (! song->marks().empty(), "song: the shape is on the neck");
            check (play != nullptr && play->getButtonText() == "Stop", "song: the button shows Stop while it plays");
            picture ("song-playing");
            std::thread audioRuns ([&proc] { for (int n = 0; n < 60; ++n) { juce::AudioBuffer<float> buf (2, 512); buf.clear(); juce::MidiBuffer midi; proc.processBlock (buf, midi); juce::Thread::sleep (3); } });
            click (play, "song stop");
            audioRuns.join();
            song->timerTick();
            check (! proc.songPlayer.isPlaying(), "song: stops");

            // Changes by hand, each one Undo step.
            view->setView (0.0, 60.0);
            auto mouse = [&] (juce::Point<float> at, juce::Point<float> from, int clicks, bool right = false)
            {
                const auto now = juce::Time::getCurrentTime();
                return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), at,
                                         right ? juce::ModifierKeys::rightButtonModifier : juce::ModifierKeys::leftButtonModifier,
                                         1.0f, 0.0f, 0.0f, 0.0f, 0.0f, view, view, now, from, now, clicks, at != from);
            };
            const auto first = std::find_if (proc.song.chords.begin(), proc.song.chords.end(), [] (auto& c) { return c.name == "Am"; }) - proc.song.chords.begin();
            const auto card = view->cardArea ((int) first).getCentre();
            view->mouseDown (mouse (card, card, 1));
            view->mouseUp (mouse (card, card, 1));
            check (proc.work.songSelected == (int) first, "song: a click selects a card");
            picture ("song-selected");
            auto* own = findComp<juce::TextEditor> (song, [] (juce::TextEditor& t) { return t.getTooltip().startsWith ("Own name"); });
            if (own != nullptr)
            {
                own->setText ("nonsense");
                own->onReturnKey();
                check (proc.song.chords[(size_t) first].name == "Am", "song: a name that is no chord changes nothing");
                own->setText ("Am7");
                own->onReturnKey();
                check (proc.song.chords[(size_t) first].name == "Am7" && names().contains ("Am "), "song: only this card gets the new name");
                if (auto* every = toggle (song, "Change every one like it"))
                {
                    every->setToggleState (true, juce::dontSendNotification);
                    view->mouseDown (mouse (view->cardArea ((int) first + 1).getCentre(), view->cardArea ((int) first + 1).getCentre(), 1));
                    own->setText ("Fmaj7");
                    own->onReturnKey();
                    check (! names().contains ("F ") && names().contains ("Fmaj7"), "song: every card like it");
                    every->setToggleState (false, juce::dontSendNotification);
                }
            }
            else check (false, "song: own name box not found");
            const auto cards = proc.song.chords.size();
            view->mouseDoubleClick (mouse (card, card, 2));
            check (proc.song.chords.size() == cards + 1, "song: double-click cuts a card in two");
            ed->keyPressed (juce::KeyPress ('z', juce::ModifierKeys::commandModifier, 0));
            check (proc.song.chords.size() == cards, "song: Undo");
            const juce::Point<float> edge (view->xOf (proc.song.chords[(size_t) first].end), card.y);
            const double was = proc.song.chords[(size_t) first].end;
            view->mouseDown (mouse (edge, edge, 1));
            view->mouseDrag (mouse (edge.translated (-32.0f, 0.0f), edge, 1));
            view->mouseUp (mouse (edge.translated (-32.0f, 0.0f), edge, 1));
            check (std::abs (proc.song.chords[(size_t) first].end - (was - 0.5)) < 0.06, "song: dragging the line moves the change one beat");
            ed->keyPressed (juce::KeyPress ('z', juce::ModifierKeys::commandModifier, 0));
            check (std::abs (proc.song.chords[(size_t) first].end - was) < 0.001, "song: Undo puts the line back");
            click (button (song, "x 2"), "double tempo");
            check (std::abs (proc.song.bpm - 240.0) < 4.0, "song: x 2");
            click (button (song, "/ 2"), "half tempo");
            const int one = proc.song.firstDownbeat;
            for (int i = 0; i < 4; ++i) click (button (song, "Move the 1"), "move the 1");
            check (proc.song.firstDownbeat == one && std::abs (proc.song.bpm - 120.0) < 2.0, "song: / 2, and the 1 comes round");

            // Saved with a project; a snapshot has the chords but not the folder.
            juce::MemoryBlock state;
            proc.getStateInformation (state);
            const auto text = songToText (proc.song);
            check (! proc.snapshotText().contains ("songPath") && proc.snapshotText().contains ("songName"), "song: no folder in a snapshot");
            proc.song = {};
            proc.songPath.clear();
            proc.setStateInformation (state.getData(), (int) state.getSize());
            pump (100);
            wait();
            check (songToText (proc.song) == text && proc.songPath == wav.getFullPathName(), "song: comes back with the project");

            // Into the tab, at the real times: the first chord on beat 1, the song's tempo.
            const auto phraseBefore = phraseToText (proc.phrase);
            click (button (song, "Write to Play & Write"), "write song");
            pump (100);
            check (tabs->getCurrentTabIndex() == 1, "song: Play & Write opens");
            check (proc.phrase.barCount() >= 16 && std::abs (proc.params.getRawParameterValue (ParamIDs::internalBpm)->load() - 120.0f) <= 1.0f, "song: bars and tempo written");
            picture ("song-written");
            ed->keyPressed (juce::KeyPress ('z', juce::ModifierKeys::commandModifier, 0));
            check (phraseToText (proc.phrase) == phraseBefore, "song: Undo brings the phrase back");
            tabs->setCurrentTabIndex (6);
            click (button (song, "To Reharm Lab"), "song to reharm");
            check (tabs->getCurrentTabIndex() == 3 && proc.reharmInput.contains ("Am7"), "song: Reharm Lab gets the chords");
            tabs->setCurrentTabIndex (6);
            song->openFile (wav);
            click (button (song, "Cancel"), "cancel");
            wait();
            check (songToText (proc.song) == text, "song: Cancel keeps the song from before");
            ed->setSize (1320, 860);
            pump (60);
            picture ("song-wide");
            writePng (snap (*root), "song-window.png");
        }
        std::printf ("Editor checks: %d failures\n", failures);
        return failures == 0 ? 0 : 1;
    }
}


// --speed: how long one frame of the Polyrhythm tab takes to draw while it plays (ms, average and worst), part by part, with
// many layers and hits, slow and fast. Also the sound of one block, and handing an edit to the audio thread.
static int measureSpeed (GuitarLabProcessor& proc, juce::Component& root)
{
    auto* tabs = findComp<juce::TabbedComponent> (&root, [] (auto&) { return true; });
    tabs->setCurrentTabIndex (5);
    pump (100);
    auto* panel = findComp<PolyrhythmPanel> (&root, [] (auto&) { return true; });
    auto now = [] { return juce::Time::getMillisecondCounterHiRes(); };
    struct Case { const char* name; int layers, steps, split; double cycle, bpm; };
    for (const auto& c : { Case { "3 layers, plain, 90 BPM", 3, 4, 1, 4.0, 90.0 }, Case { "8 layers, 16ths, 60 BPM", 8, 16, 4, 16.0, 60.0 },
                           Case { "8 layers, 16ths, 240 BPM", 8, 16, 4, 16.0, 240.0 }, Case { "16 layers, 128 hits, 240 BPM", 16, 32, 4, 32.0, 240.0 },
                           Case { "16 layers, 1024 hits, 240 BPM", 16, 256, 4, 64.0, 240.0 } })
    {
        std::vector<int> pulses;
        for (int i = 0; i < c.layers; ++i) pulses.push_back (std::max (1, c.steps - (c.split > 1 ? i % 3 : -i)));
        gl::polySetPulses (proc.polyrhythm, pulses);
        proc.polyrhythm.cycleBeats = c.cycle;
        proc.polyrhythm.bpm = c.bpm;
        for (int i = 0; i < c.layers && c.split > 1; ++i)
        {
            std::vector<gl::PolyNode> steps ((size_t) pulses[(size_t) i]);
            for (auto& n : steps) n.parts.resize ((size_t) c.split);
            gl::polyStoreSteps (proc.polyrhythm.layers[(size_t) i], steps);
        }
        panel->selectLayer (0);
        panel->changed (true);
        pump (50);
        juce::AudioBuffer<float> audio (2, 480);
        juce::MidiBuffer midi;
        proc.setPolyPlaying (true);
        double sound = 0.0, worstSound = 0.0;
        auto play = [&] (int blocks)
        {
            for (int k = 0; k < blocks; ++k)
            {
                audio.clear(); midi.clear();
                const double t = now();
                proc.processBlock (audio, midi);
                sound += now() - t;
                worstSound = std::max (worstSound, now() - t);
            }
        };
        play (100);
        std::printf ("%s\n", c.name);
        const int frames = 40;
        double all = 0.0;
        for (auto* part : std::initializer_list<juce::Component*> { findComp<PolygonView> (panel, [] (auto&) { return true; }),
                                                                    findComp<LanesView> (panel, [] (auto&) { return true; }),
                                                                    findComp<RhythmTreeView> (panel, [] (auto&) { return true; }) })
        {
            juce::Image image (juce::Image::ARGB, part->getWidth(), part->getHeight(), true, juce::SoftwareImageType());
            double sum = 0.0, worst = 0.0;
            for (int f = 0; f < frames; ++f)
            {
                play (2);
                juce::Graphics g (image);
                const double t = now();
                part->paintEntireComponent (g, true);
                const double ms = now() - t;
                sum += ms;
                worst = std::max (worst, ms);
            }
            all += sum / frames;
            std::printf ("   %-34s %7.2f ms, worst %7.2f\n", typeid (*part).name(), sum / frames, worst);
        }
        std::printf ("   a frame: %.1f ms = %.0f frames a second at most\n", all, 1000.0 / all);
        std::printf ("   sound: %.3f ms a block of 10 ms, worst %.3f\n", sound / (100 + 6 * frames), worstSound);
        double t = now();
        for (int k = 0; k < 50; ++k) proc.polyChanged();
        std::printf ("   an edit handed over: %.3f ms\n", (now() - t) / 50.0);
        t = now();
        for (int k = 0; k < 5; ++k) panel->changed();
        std::printf ("   an edit on screen: %.1f ms\n", (now() - t) / 5.0);
        proc.setPolyPlaying (false);
    }
    return 0;
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    // Autosave copies of the checks: a folder of their own, never the player's.
    const auto recovery = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("GuitarLabCheck-" + juce::Uuid().toString());   // the parts run at the same time
    GuitarLabProcessor::recoveryFolder() = recovery;
    const juce::ScopeGuard removeRecovery { [recovery] { recovery.deleteRecursively(); } };
    std::setvbuf (stdout, nullptr, _IONBF, 0);
    outDir = juce::File (argc > 1 ? juce::String (argv[1]) : juce::File::getCurrentWorkingDirectory().getFullPathName());
    outDir.createDirectory();

    auto proc = std::make_unique<GuitarLabProcessor>();
    proc->prepareToPlay (48000.0, 512);
    buildLick (*proc);
    practiceStats (*proc);

    std::unique_ptr<juce::AudioProcessorEditor> ed (proc->createEditor());
    ed->setVisible (true);
    pump (300);

    auto* root = ed.get();
    if (argc > 2 && juce::String (argv[2]) == "--speed") return measureSpeed (*proc, *root);
    if (argc > 2 && juce::String (argv[2]) == "--check-ui") return checkEditor (*proc, ed, argc > 3 ? juce::String (argv[3]).getIntValue() : 0);
    writePng (snap (*root), "00-opens-on.png");
    auto* tabs = findComp<juce::TabbedComponent> (root, [] (auto&) { return true; });

    // Scale overlay: A minor pentatonic
    selectItem (comboWithItem (root, "Minor pentatonic"), "Minor pentatonic");
    selectItem (comboWithItem (root, "A# / Bb"), "A");

    // ---------------------------------------------------------------- 1. Play & Write
    tabs->setCurrentTabIndex (1);
    proc->soundingFret[2] = 7;  proc->soundingBend[2] = 1.6f;   // G string, 7th fret, bent up
    proc->soundingFret[1] = 5;
    if (auto* tv = findComp<TabView> (root, [] (auto&) { return true; }))
    {
        tv->selected = 7;
        if (tv->onSelect) tv->onSelect (7);
    }
    writePng (snap (*root), "01-play-and-write.png");
    writePng (snap (*root), "m-play-write.png", { 0, 284, 1320, 544 });
    {
        // Export the lick as PDF and text, and draw the PDF page.
        gl::TabExportInfo info;
        info.title = "Lick in A minor";
        const auto pdf = gl::phraseToPdf (proc->phrase, proc->instrument, info);
        juce::File (outDir.getChildFile ("15-tab-export.pdf")).replaceWithData (pdf.data(), pdf.size());
        writePng (renderPdfPage (pdf), "15-tab-export-pdf-page.png");
        writePng (renderPdfPage (pdf), "m-pdf.png", { 0, 0, 1190, 760 });
        outDir.getChildFile ("15-tab-export.txt").replaceWithText (gl::phraseToTextTab (proc->phrase, proc->instrument, info));

        // The same lick as sheet music (notation with the tab under it).
        const auto sheet = gl::phraseToSheetMusicPdf (proc->phrase, proc->instrument, info, true);
        juce::File (outDir.getChildFile ("18-sheet-music.pdf")).replaceWithData (sheet.data(), sheet.size());
        writePng (renderPdfPage (sheet), "18-sheet-music-pdf-page.png");
        writePng (renderPdfPage (sheet), "m-sheet.png", { 0, 0, 1190, 760 });
    }

    // ---------------------------------------------------------------- 2. Tooltip
    if (auto* bendButton = findComp<juce::TextButton> (root, [] (auto& b) { return b.getButtonText() == "Bend up"; }))
    {
        auto img = snap (*root);
        drawTooltip (img, *root, *bendButton);
        writePng (img, "02-tooltip-bend-control.png");
    }
    if (auto* tv = findComp<TabView> (root, [] (auto&) { return true; }))
    {
        auto img = snap (*root);
        // Tooltip of the selected note in the tab view (it describes what is under the mouse).
        drawTooltip (img, *root, *tv);
        writePng (img, "03-tooltip-tab-view.png");
    }

    // ---------------------------------------------------------------- 3. MIDI settings
    click (button (root, "MIDI / Sound..."), "MIDI / Sound...");
    pump (500);
    writePng (snap (*root), "04-midi-and-sound-settings.png");
    writePng (snap (*root), "m-midi-sound.png", { 776, 72, 530, 650 });
    if (auto* box = findComp<juce::CallOutBox> (root, [] (auto&) { return true; })) box->dismiss();
    pump (500);
    clearSounding (*proc);

    // ---------------------------------------------------------------- 4. Reharm Lab
    tabs->setCurrentTabIndex (3);
    pump (100);
    if (auto* amount = findComp<juce::Slider> (root, [] (juce::Slider& s) { return s.getMaximum() == 100.0 && s.getTextValueSuffix() == " %"; }))
        amount->setValue (85, juce::sendNotificationSync);
    click (button (root, "Reharmonize"), "Reharmonize");
    if (auto* strip = findComp<ChordStrip> (root, [] (ChordStrip& s) { return s.title.startsWith ("New chords"); }))
        if (strip->onClick) strip->onClick (1);
    writePng (snap (*root), "05-reharm-lab.png");
    writePng (snap (*root), "m-reharm.png", { 0, 284, 1320, 508 });

    // ---------------------------------------------------------------- 4b. Polyrhythm & Polymeter
    tabs->setCurrentTabIndex (5);
    pump (100);
    if (auto* poly = dynamic_cast<PolyrhythmPanel*> (tabs->getCurrentContentComponent()))
    {
        auto play = [&proc] (int blocks)
        {
            juce::AudioBuffer<float> audio (2, 512);
            juce::MidiBuffer midi;
            proc->setPolyPlaying (true);
            for (int i = 0; i < blocks; ++i) { audio.clear(); midi.clear(); proc->processBlock (audio, midi); }
        };
        // 4:3 with the 4's 2nd and 4th steps split (2 and 4 parts), playing.
        selectItem (comboWithItem (root, "4:3"), "4:3");
        gl::polySetPattern (proc->polyrhythm.layers[0], "1 (2 3) 4 (5 6 7 8)");
        poly->refresh();
        poly->selectLayer (0);
        play (90);
        pump (60);
        writePng (poly->createComponentSnapshot (poly->getLocalBounds()), "m-polyrhythm.png");
        // A polymeter: 5 against 7 on 16ths over the beat, in its 2nd cycle (the groups have moved).
        proc->setPolyPlaying (false);
        selectItem (comboWithItem (root, "5 vs 7 on 16ths (own lengths)"), "5 vs 7 on 16ths (own lengths)");
        poly->selectLayer (1);
        play (300);
        pump (60);
        writePng (poly->createComponentSnapshot (poly->getLocalBounds()), "m-polymeter.png");
        proc->setPolyPlaying (false);
    }

    // ---------------------------------------------------------------- Song Chords
    tabs->setCurrentTabIndex (6);
    if (auto* song = findComp<SongPanel> (root, [] (auto&) { return true; }))
    {
        const auto wav = juce::File::getSpecialLocation (juce::File::tempDirectory).getNonexistentChildFile ("GuitarLabSong", ".wav");
        writeSong (wav);
        song->openFile (wav);
        for (int i = 0; i < 400 && proc->songPlayer.job != nullptr; ++i) { pump (25); song->timerTick(); }
        proc->songName = "My song";
        song->refresh();
        if (auto* view = findComp<SongView> (root, [] (auto&) { return true; }))
            for (int i = 0; i < (int) proc->song.chords.size(); ++i)
                if (proc->song.chords[(size_t) i].name == "F") { view->onSelect (i); break; }
        pump (100);
        writePng (snap (*root), "19-song-chords.png");
        writePng (snap (*root), "m-song.png", { 0, 0, 1320, 860 });
        proc->songPlayer.close();
        proc->song = {};
        proc->songPath.clear();
        song->refresh();
        wav.deleteFile();
    }

    // ---------------------------------------------------------------- 5. Trainer
    tabs->setCurrentTabIndex (4);
    pump (100);
    if (auto* heat = toggle (root, "Show heat map")) heat->setToggleState (true, juce::sendNotificationSync);
    click (button (root, "Start"), "Start");
    writePng (snap (*root), "06-trainer-heat-map.png");
    writePng (snap (*root), "m-trainer.png", { 0, 0, 1320, 580 });
    selectItem (comboWithItem (root, "Ear: chord type"), "Ear: chord type");
    pump (300);
    writePng (snap (*root), "16-ear-training-chord-type.png");
    writePng (snap (*root), "m-ear.png", { 0, 284, 1320, 296 });
    selectItem (comboWithItem (root, "Name the note"), "Name the note");
    pump (100);

    // ---------------------------------------------------------------- 5b. Chord Shapes: Cmaj7
    tabs->setCurrentTabIndex (2);
    pump (100);
    if (auto* input = findComp<juce::TextEditor> (root, [] (juce::TextEditor& t) { return t.getText() == "C"; }))
        input->setText ("Cmaj7", true);
    pump (100);
    if (auto* grid = findComp<gl::ShapeGrid> (root, [] (auto&) { return true; }))
        if (grid->onClick) grid->onClick (2);
    pump (200);
    writePng (snap (*root), "14-chord-shapes-cmaj7.png");
    clearSounding (*proc);

    // ---------------------------------------------------------------- 6. Guitar -> MIDI (a tracked note with a bend)
    proc->calibration = Calibration {};
    proc->calibration.valid = true;
    proc->calibration.tuning = proc->instrument.tuning();
    proc->calibration.globalCents = -6.0;
    proc->calibration.noiseFloor = 0.001f; proc->calibration.softPeak = 0.05f; proc->calibration.hardPeak = 0.5f;
    setParam (*proc, ParamIDs::trackMode, 1.0f);
    setParam (*proc, ParamIDs::trackInput, 1.0f);
    pump (300);
    proc->rebuildTracker();
    tabs->setCurrentTabIndex (0);
    pump (100);

    // A2 picked, then bent up a little more than a half step.
    auto a2 = pluck (0.55, [] (double t) { return 110.0 * std::pow (2.0, std::clamp ((t - 0.2) / 0.25, 0.0, 1.0) * 1.2 / 12.0); });
    feed (*proc, a2);
    // Crop the same frame so the input meter cannot decay between pictures.
    const auto tracking = snap (*root);
    writePng (tracking, "07-guitar-to-midi-tracking.png");
    writePng (tracking, "m-topbar.png", { 0, 0, 1320, 64 });
    writePng (tracking, "m-tracking.png", { 0, 284, 1320, 480 });
    feed (*proc, silence (0.5));

    // ---------------------------------------------------------------- 6b. Poly mode: a strummed open C chord
    setParam (*proc, ParamIDs::trackMode, 3.0f);
    pump (300);
    proc->rebuildTracker();
    {
        std::vector<float> chord ((size_t) (0.45 * 48000.0), 0.0f);
        const int notesC[] = { 48, 52, 55, 60, 64 };
        for (int i = 0; i < 5; ++i)
        {
            const int n = notesC[i];
            auto s = pluck (0.45, [n] (double) { return midiToHz (n); }, 0.12);
            const size_t off = (size_t) (i * 0.012 * 48000.0);
            for (size_t k = 0; k < s.size() && k + off < chord.size(); ++k) chord[k + off] += s[k];
        }
        feed (*proc, chord);
    }
    writePng (snap (*root), "13-poly-chord-and-chord-name.png");

    // ---------------------------------------------------------------- 6c. Intonation report (made-up full calibration)
    {
        auto& c = proc->calibration;
        c.typicalLevel = 0.2f;
        for (int s = 0; s < proc->instrument.numStrings(); ++s)
            for (int f = 0; f <= 22; ++f)
            {
                c.positions[(size_t) s][(size_t) f].measured = true;
                // The low strings play more and more sharp up the neck (saddles too far forward); a little noise.
                const double drift = (s >= 4 ? 0.7 : (s == 0 ? -0.35 : 0.15)) * f;
                c.positions[(size_t) s][(size_t) f].cents = (float) (drift + std::sin (s * 7.0 + f * 1.7) * 2.0);
            }
        if (auto* b = button (root, "Intonation...")) b->onClick();
        pump (200);
        writePng (snap (*root), "17-intonation-report.png");
        if (auto* b = button (root, "Close")) b->onClick();
        c.typicalLevel = 0.0f;
        for (auto& row : c.positions) for (auto& pos : row) pos = {};
        pump (100);
    }
    feed (*proc, silence (0.6));
    setParam (*proc, ParamIDs::trackMode, 1.0f);
    pump (300);
    proc->rebuildTracker();

    // ---------------------------------------------------------------- 7. Calibration wizard: tuning first
    click (button (root, "Calibrate..."), "Calibrate...");
    writePng (snap (*root), "08-calibration-step-1-tuning.png");
    writePng (snap (*root), "m-cal-start.png", { 0, 318, 1320, 446 });

    // ---------------------------------------------------------------- 8. Full calibration: every note
    click (button (root, "Full calibration (15-20 min)"), "Full calibration");
    click (button (root, "Listen"), "Listen (silence)");          // every step starts with Listen
    feed (*proc, silence (3.4));                                   // silence step
    pump (200);                                                    // the button says "Listen" again
    click (button (root, "Listen"), "Listen (open low E)");
    feed (*proc, silence (0.05));
    feed (*proc, pluck (0.7, [] (double) { return 82.41 * std::pow (2.0, -8.0 / 1200.0); })); // open low E, 8 cents flat
    feed (*proc, silence (0.15));
    writePng (snap (*root), "09-full-calibration-every-note.png");
    click (button (root, "Cancel"), "Cancel");
    pump (200);

    // ---------------------------------------------------------------- 8b. Record guitar into the phrase
    tabs->setCurrentTabIndex (1);
    pump (100);
    click (button (root, "Clear"), "Clear");
    if (auto* count = toggle (root, "Count-in")) count->setToggleState (false, juce::dontSendNotification);
    if (auto* rec = button (root, "Record guitar"))
    {
        rec->setToggleState (true, juce::dontSendNotification);
        click (rec, "Record guitar (start)");

        feed (*proc, silence (0.2));
        // A2, hammer-on to B2
        feed (*proc, pluck (0.7, [] (double t) { return t < 0.3 ? 110.0 : 123.47; }));
        feed (*proc, silence (0.25));
        // E3, bent up a whole step, then vibrato on top
        feed (*proc, pluck (1.4, [] (double t)
        {
            const double bend = std::clamp ((t - 0.15) / 0.25, 0.0, 1.0) * 2.0;
            const double vib = t > 0.6 ? 0.35 * std::sin (2.0 * 3.14159265 * 5.5 * (t - 0.6)) : 0.0;
            return 164.81 * std::pow (2.0, (bend + vib) / 12.0);
        }));
        feed (*proc, silence (0.4));

        rec->setToggleState (false, juce::dontSendNotification);
        click (rec, "Record guitar (stop)");
    }
    if (proc->phrase.notes.empty()) { std::printf ("Recording example has no notes.\n"); return 1; }
    writePng (snap (*root), "12-record-guitar-into-tab.png");
    writePng (snap (*root), "m-record.png", { 0, 284, 1320, 544 });

    // ---------------------------------------------------------------- 9. 8-string, Drop E, Reharm Lab
    selectItem (comboWithItem (root, "8 strings"), "8 strings");
    pump (100);
    selectItem (comboWithItem (root, "Drop E (E B E A D G B E)"), "Drop E (E B E A D G B E)");
    tabs->setCurrentTabIndex (3);
    pump (100);
    if (auto* input = findComp<juce::TextEditor> (root, [] (auto&) { return true; }))
    {
        input->setText ("Imaj7 vi7 ii7 V7", false);
        if (input->onReturnKey) input->onReturnKey();
    }
    click (button (root, "Reharmonize"), "Reharmonize");
    if (auto* strip = findComp<ChordStrip> (root, [] (ChordStrip& s) { return s.title.startsWith ("New chords"); }))
        if (strip->onClick) strip->onClick (1);
    writePng (snap (*root), "10-8-string-drop-e-reharm.png");

    // ---------------------------------------------------------------- 10. 7-string, all note names, Dorian
    selectItem (comboWithItem (root, "7 strings"), "7 strings");
    pump (100);
    selectItem (comboWithItem (root, "Minor pentatonic"), "Dorian");
    selectItem (comboWithItem (root, "A# / Bb"), "D");
    if (auto* names = toggle (root, "All note names")) names->setToggleState (true, juce::sendNotificationSync);
    tabs->setCurrentTabIndex (1);
    writePng (snap (*root), "11-7-string-dorian-note-names.png");

    ed.reset();
    proc.reset();
    return 0;
}
