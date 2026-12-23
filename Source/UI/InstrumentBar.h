#pragma once

#include "PluginProcessor.h"
#include "UI/Theme.h"
#include "UI/UiMemory.h"

#include <map>

namespace gl
{
    // Top bar: strings, tuning, scale overlay, MIDI + sound settings.
    class InstrumentBar : public juce::Component
    {
    public:
        explicit InstrumentBar (GuitarLabProcessor& p);
        ~InstrumentBar() override;

        // Called after the instrument or the scale overlay changes.
        std::function<void()> onChange;

        // Re-reads everything from the processor (after a project is loaded).
        void refresh();
        void restoreUi();  // after a project was loaded: scale and name choices come back

        // Switches to this tuning (and string count), as if the player chose it here. Used by calibration presets.
        void applyTuning (const std::vector<MidiNote>& openNotes);

        // Pitch classes of the chosen scale (empty map when the overlay is off).
        std::map<PitchClass, juce::Colour> scaleLayer() const;
        bool showAllNames() const { return namesToggle.getToggleState(); }
        bool preferFlats() const  { return flatsToggle.getToggleState(); }

        void resized() override;
        void paint (juce::Graphics&) override;

        // The bar is two strips: the header (logo, then the editor's tabs and chord name, then version, Manual and
        // MIDI / Sound at the right) and the instrument row under it (strings, tuning, scale, note names).
        static constexpr int kHeaderHeight = 52;
        int heightFor (int width) const;                  // header + the instrument row (one row, or two when narrow)
        int logoRight() const;                            // where the editor's tabs may start
        int headerRightStart() const { return versionLabel.getX(); }   // where the chord name must end

    private:
        static juce::Font wordmarkFont();                    // the font of "GuitarLAB" at the top left
        int  instrumentRows (int width) const;
        void stringsChanged();
        void presetChanged();
        void tuningComboChanged (int string);
        void transpose (int semitones);
        void instrumentEdited();
        void showMidiSettings();
        void fillPresetBox();

        GuitarLabProcessor& proc;

        juce::Label     stringsLabel { {}, "Strings" };
        juce::ComboBox  stringsBox;
        juce::Label     tuningLabel { {}, "Tuning" };
        juce::ComboBox  presetBox;
        juce::TextButton downButton { "-1" }, upButton { "+1" };
        juce::OwnedArray<juce::ComboBox> stringTuning; // shown low string -> high string

        juce::Label     scaleLabel { {}, "Show scale" };
        juce::ComboBox  scaleRootBox, scaleTypeBox;
        juce::ToggleButton namesToggle { "All note names" }, flatsToggle { "Flats" };

        juce::TextButton midiButton { "MIDI / Sound..." }, manualButton { "Manual" }, snapshotButton { "Snapshot" };
        std::unique_ptr<juce::FileChooser> chooser;   // saving or opening a snapshot
        void showSnapshotMenu();
        void saveSnapshot();
        void openSnapshot();
        juce::Label versionLabel;

        bool updating = false;
        UiMemory memory { proc.uiState, "TopBar" }; // last member: see UiMemory

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (InstrumentBar)
    };
}
