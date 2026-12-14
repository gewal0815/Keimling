#include "PluginEditor.h"

using namespace keimling;

namespace {
const juce::Colour kBg{0xff16201a};
const juce::Colour kPanel{0xff1f2d24};
const juce::Colour kAccent{0xff7cc47f};
const juce::Colour kBloom{0xffe8a6c8};
const juce::Colour kText{0xffe6efe7};

const char* kStageLabels[kNumStages] = {"Keimen", "Wachsen", "Blühen"};

// Short label + full name for the 24 genes (see gene:: in Arranger.h).
struct GeneName {
    const char* shortName;
    const char* longName;
};
const GeneName kGeneNames[kNumGenes] = {
    {"Ton", "Tonart (C..H)"},           {"Skl", "Skala / Modus"},
    {"Kmp", "Komplexität (Dreiklang bis None)"}, {"Spn", "Spannung"},
    {"Lag", "Lage (Tonhöhe der Akkorde)"},    {"HRh", "Harmonie-Rhythmus (1 oder 2 Akkorde pro Takt)"},
    {"Wdh", "Wiederholung von Phrasen"},       {"Bas", "Bass-Aktivität"},
    {"Pad", "Pad-Anteil"},                     {"Arp", "Arpeggio-Anteil"},
    {"ARt", "Arpeggio-Tempo"},                 {"ARi", "Arpeggio-Richtung"},
    {"Dyn", "Dynamik"},                        {"Hum", "Humanize (Anschlag-Schwankung)"},
    {"Ene", "Energiebogen über den Loop"},    {"Spw", "Spannweite der Hand"},
    {"17", "Gen 17 (noch unbenutzt)"},         {"18", "Gen 18 (noch unbenutzt)"},
    {"19", "Gen 19 (noch unbenutzt)"},         {"20", "Gen 20 (noch unbenutzt)"},
    {"21", "Gen 21 (noch unbenutzt)"},         {"22", "Gen 22 (noch unbenutzt)"},
    {"23", "Gen 23 (noch unbenutzt)"},         {"24", "Gen 24 (noch unbenutzt)"},
};

// Source files are UTF-8 (MSVC: /utf-8); this keeps umlauts intact on every platform.
juce::String u8(const char* s) { return juce::String::fromUTF8(s); }

void styleLabel(juce::Label& l, const juce::String& text, float size = 14.0f) {
    l.setText(text, juce::dontSendNotification);
    l.setFont(juce::FontOptions(size));
    l.setColour(juce::Label::textColourId, kText);
}
}  // namespace

// ---------------------------------------------------------------------------
void LoopView::paint(juce::Graphics& g) {
    auto r = getLocalBounds().toFloat();
    g.setColour(kPanel);
    g.fillRoundedRectangle(r, 6.0f);
    auto snap = proc_.currentSnapshot();
    if (!snap || snap->loopLengthBeats <= 0.0) return;
    const auto& a = snap->arrangement;
    const double len = snap->loopLengthBeats;
    auto inner = r.reduced(4.0f);
    auto xOf = [&](double beat) { return inner.getX() + float(beat / len) * inner.getWidth(); };

    // Chords (names only where there is room).
    g.setFont(juce::FontOptions(12.0f));
    int i = 0;
    for (const auto& slot : a.chords) {
        const float x0 = xOf(slot.startBeat), x1 = xOf(slot.startBeat + slot.lengthBeats);
        juce::Rectangle<float> box(x0, inner.getY(), std::max(1.0f, x1 - x0 - 1.0f), inner.getHeight() * 0.55f);
        g.setColour(kAccent.withAlpha((i++ % 2) ? 0.35f : 0.5f));
        g.fillRect(box);
        if (box.getWidth() > 34.0f) {
            g.setColour(kText);
            g.drawText(slot.chord.name(), box.reduced(2.0f), juce::Justification::centredLeft, true);
        }
    }
    // Notes as dots per layer.
    const float lane = inner.getHeight() * 0.45f / 3.0f;
    const float laneTop = inner.getY() + inner.getHeight() * 0.55f;
    const juce::Colour partColour[3] = {juce::Colour(0xff9fd3ff), kAccent, kBloom};
    for (const auto& n : snap->notes) {
        const int p = int(n.part);
        g.setColour(partColour[p].withAlpha(0.8f));
        const float x = xOf(n.startBeat);
        g.fillRect(x, laneTop + lane * float(2 - p) + 1.0f, std::max(1.5f, xOf(n.startBeat + n.lengthBeats) - x),
                   lane - 2.0f);
    }
    // Bar lines and playhead.
    g.setColour(kText.withAlpha(0.15f));
    for (int b = 1; b < a.bars; ++b) {
        const float x = xOf(b * a.beatsPerBar);
        g.drawVerticalLine(int(x), inner.getY(), inner.getBottom());
    }
    if (proc_.isRunning()) {
        g.setColour(juce::Colours::white);
        const float x = xOf(proc_.loopBeat());
        g.drawLine(x, inner.getY(), x, inner.getBottom(), 2.0f);
    }
}

// ---------------------------------------------------------------------------
KeimlingEditor::KeimlingEditor(KeimlingProcessor& p) : AudioProcessorEditor(&p), proc_(p), loopView_(p) {
    auto& lf = getLookAndFeel();
    lf.setColour(juce::ResizableWindow::backgroundColourId, kBg);
    lf.setColour(juce::TextButton::buttonColourId, kPanel);
    lf.setColour(juce::TextButton::buttonOnColourId, kAccent.darker(0.3f));
    lf.setColour(juce::Slider::thumbColourId, kAccent);
    lf.setColour(juce::Slider::trackColourId, kAccent.darker(0.5f));
    lf.setColour(juce::Slider::rotarySliderFillColourId, kAccent);
    lf.setColour(juce::ComboBox::backgroundColourId, kPanel);
    lf.setColour(juce::TextEditor::backgroundColourId, kPanel);

    styleLabel(title_, "Keimling", 26.0f);
    title_.setColour(juce::Label::textColourId, kAccent);
    addAndMakeVisible(title_);

    for (int i = 0; i < kNumSeedSlots; ++i) {
        auto& b = slotButtons_[size_t(i)];
        b.setButtonText(juce::String(i + 1));
        b.setClickingTogglesState(false);
        b.setTooltip("Slot " + juce::String(i + 1));
        b.onClick = [this, i] { proc_.setActiveSlot(i); };
        addAndMakeVisible(b);
    }

    addAndMakeVisible(playButton_);
    playButton_.setTooltip(u8("Spielt ohne DAW-Transport (im Standalone nötig)"));
    addAndMakeVisible(synthButton_);
    synthButton_.setTooltip("Aus: nur MIDI-Ausgabe (Kanal 1 Bass, 2 Pad, 3 Arp)");
    playAtt_ = std::make_unique<ButtonAttachment>(proc_.params, "play", playButton_);
    synthAtt_ = std::make_unique<ButtonAttachment>(proc_.params, "synth", synthButton_);
    styleLabel(tempoLabel_, "Tempo");
    styleLabel(gainLabel_, u8("Lautstärke"));
    addAndMakeVisible(tempoLabel_);
    addAndMakeVisible(gainLabel_);
    addAndMakeVisible(tempo_);
    addAndMakeVisible(gain_);
    tempo_.setTooltip("Nur wenn die DAW kein Tempo liefert");
    tempoAtt_ = std::make_unique<SliderAttachment>(proc_.params, "tempo", tempo_);
    gainAtt_ = std::make_unique<SliderAttachment>(proc_.params, "gain", gain_);

    // Seed name / strain / UUID
    styleLabel(nameLabel_, "Name");
    styleLabel(strainLabel_, "Sorte");
    styleLabel(uuid_, "", 12.0f);
    uuid_.setColour(juce::Label::textColourId, kText.withAlpha(0.6f));
    for (auto* c : std::initializer_list<juce::Component*>{&nameLabel_, &strainLabel_, &uuid_, &name_, &strain_})
        addAndMakeVisible(c);
    auto commitName = [this] { proc_.editActiveSeed([t = name_.getText().toStdString()](Seed& s) { s.name = t; }); };
    auto commitStrain = [this] { proc_.editActiveSeed([t = strain_.getText().toStdString()](Seed& s) { s.strain = t; }); };
    name_.onReturnKey = commitName;
    name_.onFocusLost = commitName;
    strain_.onReturnKey = commitStrain;
    strain_.onFocusLost = commitStrain;

    // Stages
    for (int i = 0; i < kNumStages; ++i) {
        auto& b = stageButtons_[size_t(i)];
        b.setButtonText(u8(kStageLabels[i]));
        b.setTooltip("Diese Phase jetzt spielen");
        b.onClick = [this, i] { proc_.editActiveSeed([i](Seed& s) { s.currentStage = Stage(i); }, true); };
        addAndMakeVisible(b);
    }
    addAndMakeVisible(autoAdvance_);
    addAndMakeVisible(loopStages_);
    autoAdvance_.onClick = [this] { proc_.editActiveSeed([v = autoAdvance_.getToggleState()](Seed& s) { s.autoAdvance = v; }); };
    loopStages_.onClick = [this] { proc_.editActiveSeed([v = loopStages_.getToggleState()](Seed& s) { s.loopStages = v; }); };
    styleLabel(stageInfo_, "");
    addAndMakeVisible(stageInfo_);

    // Arrangement
    styleLabel(barsLabel_, "Takte (Loop)");
    addAndMakeVisible(barsLabel_);
    bars_.setRange(kMinBars, kMaxBars, 1);
    bars_.setSkewFactorFromMidPoint(16.0);
    bars_.onValueChange = [this] { proc_.editActiveSeed([v = int(bars_.getValue())](Seed& s) { s.loopBars = v; }); };
    addAndMakeVisible(bars_);
    randomise_.setTooltip("Neue Zufallsvariation mit denselben Genen");
    randomise_.onClick = [this] {
        const auto r = (uint64_t(uint32_t(rng_.nextInt())) << 32) | uint64_t(uint32_t(rng_.nextInt()));
        proc_.editActiveSeed([r](Seed& s) { s.randomSeed = r; });
    };
    randomGenes_.setTooltip(u8("Alle 24 Gene zufällig setzen"));
    randomGenes_.onClick = [this] {
        std::array<float, kNumGenes> g{};
        for (auto& v : g) v = rng_.nextFloat();
        proc_.editActiveSeed([g](Seed& s) { s.genome = g; });
    };
    resetBase_.setTooltip(u8("Diesen Slot auf Basiswerte zurücksetzen (neue UUID)"));
    resetBase_.onClick = [this] { proc_.resetSlotToBase(proc_.activeSlot()); };
    for (auto* c : std::initializer_list<juce::Component*>{&randomise_, &randomGenes_, &resetBase_}) addAndMakeVisible(c);

    // Store
    save_.setTooltip("Als <UUID>.json im Seed-Ordner speichern");
    save_.onClick = [this] {
        juce::String msg;
        proc_.saveSlot(proc_.activeSlot(), msg);
        setStatus(msg);
        refreshStoreList();
    };
    duplicate_.setTooltip(u8("Neue UUID vergeben, damit Speichern das Original nicht überschreibt"));
    duplicate_.onClick = [this] {
        proc_.duplicateSlot(proc_.activeSlot());
        setStatus("Kopie mit neuer UUID - noch nicht gespeichert");
    };
    stored_.setTextWhenNothingSelected("Gespeicherte Keimlinge");
    stored_.setTextWhenNoChoicesAvailable("Noch nichts gespeichert");
    load_.setTooltip(u8("Ausgewählten Keimling in diesen Slot laden"));
    load_.onClick = [this] {
        const int idx = stored_.getSelectedItemIndex();
        if (idx < 0 || idx >= int(storedList_.size())) { setStatus(u8("Erst einen Keimling auswählen")); return; }
        juce::String msg;
        proc_.loadIntoSlot(proc_.activeSlot(), storedList_[size_t(idx)].uuid, msg);
        setStatus(msg);
    };
    refresh_.onClick = [this] { refreshStoreList(); };
    openFolder_.setTooltip("Seed-Ordner im Explorer/Finder zeigen");
    openFolder_.onClick = [this] {
        juce::File dir(proc_.seedFolder());
        dir.createDirectory();
        dir.revealToUser();
    };
    styleLabel(status_, "", 12.0f);
    for (auto* c : std::initializer_list<juce::Component*>{&save_, &duplicate_, &stored_, &load_, &refresh_, &openFolder_, &status_})
        addAndMakeVisible(c);

    // Stage settings
    styleLabel(stageSettingsTitle_, "Einstellungen der laufenden Phase", 15.0f);
    addAndMakeVisible(stageSettingsTitle_);
    setupKnob(lengthBars_, u8("Länge (Takte)"), kMinBars, kMaxBars, 1);
    setupKnob(density_, "Dichte", 0, 1, 0.01);
    setupKnob(velocity_, "Anschlag", 0, 1, 0.01);
    setupKnob(octave_, "Oktave", -2, 2, 1);
    setupKnob(swing_, "Swing", 0, 0.5, 0.01);
    setupKnob(mutation_, "Mutation", 0, 1, 0.01);
    setupKnob(attack_, "Attack ms", 0, 2000, 1);
    setupKnob(release_, "Release ms", 0, 5000, 1);
    setupKnob(brightness_, "Helligkeit", 0, 1, 0.01);
    setupKnob(complexity_, u8("Komplexität"), 0, 1, 0.01);
    attack_.slider.setSkewFactorFromMidPoint(200.0);
    release_.slider.setSkewFactorFromMidPoint(500.0);
    auto bindStage = [this](Knob& k, auto setter) {
        k.slider.onValueChange = [this, &k, setter] {
            const double v = k.slider.getValue();
            proc_.editActiveSeed([v, setter](Seed& s) { setter(s.stage(s.currentStage), v); });
        };
    };
    bindStage(lengthBars_, [](StageSettings& st, double v) { st.lengthBars = int(v); });
    bindStage(density_, [](StageSettings& st, double v) { st.density = float(v); });
    bindStage(velocity_, [](StageSettings& st, double v) { st.velocity = float(v); });
    bindStage(octave_, [](StageSettings& st, double v) { st.octaveShift = int(v); });
    bindStage(swing_, [](StageSettings& st, double v) { st.swing = float(v); });
    bindStage(mutation_, [](StageSettings& st, double v) { st.mutationRate = float(v); });
    bindStage(attack_, [](StageSettings& st, double v) { st.attackMs = float(v); });
    bindStage(release_, [](StageSettings& st, double v) { st.releaseMs = float(v); });
    bindStage(brightness_, [](StageSettings& st, double v) { st.brightness = float(v); });
    bindStage(complexity_, [](StageSettings& st, double v) { st.chordComplexity = float(v); });

    // Genes
    styleLabel(genesTitle_, "Gene (DNA-Strang, 24 Werte 0..1)", 15.0f);
    addAndMakeVisible(genesTitle_);
    for (int i = 0; i < kNumGenes; ++i) {
        auto& s = genes_[size_t(i)];
        s.setSliderStyle(juce::Slider::LinearBarVertical);
        s.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
        s.setRange(0.0, 1.0, 0.001);
        s.setTooltip(u8(kGeneNames[i].longName));
        s.setColour(juce::Slider::trackColourId, i < 16 ? kAccent.withAlpha(0.8f) : kText.withAlpha(0.25f));
        s.onValueChange = [this, i] {
            proc_.editActiveSeed([i, v = float(genes_[size_t(i)].getValue())](Seed& sd) { sd.genome[size_t(i)] = v; });
        };
        addAndMakeVisible(s);
        auto& l = geneLabels_[size_t(i)];
        styleLabel(l, kGeneNames[i].shortName, 11.0f);
        l.setJustificationType(juce::Justification::centred);
        l.setTooltip(u8(kGeneNames[i].longName));
        addAndMakeVisible(l);
    }

    addAndMakeVisible(loopView_);

    setSize(1000, 690);
    refreshStoreList();
    refreshFromSeed();
    startTimerHz(20);
}

KeimlingEditor::~KeimlingEditor() { stopTimer(); }

void KeimlingEditor::setupKnob(Knob& k, const juce::String& name, double lo, double hi, double step) {
    k.slider.setRange(lo, hi, step);
    k.slider.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 70, 18);
    styleLabel(k.label, name, 12.0f);
    k.label.setJustificationType(juce::Justification::centred);
    addAndMakeVisible(k.slider);
    addAndMakeVisible(k.label);
}

void KeimlingEditor::refreshStoreList() {
    storedList_ = proc_.listStoredSeeds();
    stored_.clear(juce::dontSendNotification);
    int id = 1;
    for (const auto& s : storedList_) {
        const auto when = juce::Time(s.modifiedAt * 1000).formatted("%d.%m.%Y %H:%M");
        stored_.addItem(u8(s.name.c_str()) + "  (" + u8(s.strain.c_str()) + ", " + when + ")  " +
                            juce::String(s.uuid).substring(0, 8),
                        id++);
    }
}

void KeimlingEditor::refreshFromSeed() {
    const int slot = proc_.activeSlot();
    const Seed s = proc_.seedCopy(slot);
    const auto nn = juce::dontSendNotification;

    for (int i = 0; i < kNumSeedSlots; ++i) slotButtons_[size_t(i)].setToggleState(i == slot, nn);
    if (!name_.hasKeyboardFocus(true)) name_.setText(u8(s.name.c_str()), false);
    if (!strain_.hasKeyboardFocus(true)) strain_.setText(u8(s.strain.c_str()), false);
    uuid_.setText("UUID " + juce::String(s.uuid), nn);
    for (int i = 0; i < kNumStages; ++i) stageButtons_[size_t(i)].setToggleState(int(s.currentStage) == i, nn);
    autoAdvance_.setToggleState(s.autoAdvance, nn);
    loopStages_.setToggleState(s.loopStages, nn);
    stageInfo_.setText(u8(kStageLabels[int(s.currentStage)]) + ": Takt " +
                           juce::String(proc_.barInStage(slot) + 1) + " / " +
                           juce::String(s.stage(s.currentStage).lengthBars),
                       nn);
    bars_.setValue(s.loopBars, nn);

    const auto& st = s.stage(s.currentStage);
    stageSettingsTitle_.setText("Einstellungen der laufenden Phase: " + u8(kStageLabels[int(s.currentStage)]), nn);
    lengthBars_.slider.setValue(st.lengthBars, nn);
    density_.slider.setValue(st.density, nn);
    velocity_.slider.setValue(st.velocity, nn);
    octave_.slider.setValue(st.octaveShift, nn);
    swing_.slider.setValue(st.swing, nn);
    mutation_.slider.setValue(st.mutationRate, nn);
    attack_.slider.setValue(st.attackMs, nn);
    release_.slider.setValue(st.releaseMs, nn);
    brightness_.slider.setValue(st.brightness, nn);
    complexity_.slider.setValue(st.chordComplexity, nn);
    for (int i = 0; i < kNumGenes; ++i)
        if (!genes_[size_t(i)].isMouseButtonDown()) genes_[size_t(i)].setValue(s.genome[size_t(i)], nn);
}

void KeimlingEditor::timerCallback() {
    const int v = proc_.bankVersion();
    const int slot = proc_.activeSlot();
    if (v != lastVersion_ || slot != lastSlot_) {
        lastVersion_ = v;
        lastSlot_ = slot;
        refreshFromSeed();
    }
    loopView_.repaint();
}

void KeimlingEditor::paint(juce::Graphics& g) {
    g.fillAll(kBg);
    g.setColour(kPanel);
    g.fillRoundedRectangle(stageSettingsTitle_.getBounds().getUnion(complexity_.label.getBounds()).toFloat().expanded(6.0f), 6.0f);
    g.fillRoundedRectangle(genesTitle_.getBounds().getUnion(geneLabels_.back().getBounds()).toFloat().expanded(6.0f), 6.0f);
}

void KeimlingEditor::resized() {
    auto r = getLocalBounds().reduced(12);

    // Row 1: title, slots, toggles
    auto row = r.removeFromTop(36);
    title_.setBounds(row.removeFromLeft(140));
    for (auto& b : slotButtons_) b.setBounds(row.removeFromLeft(40).reduced(2));
    row.removeFromLeft(16);
    playButton_.setBounds(row.removeFromLeft(130));
    synthButton_.setBounds(row.removeFromLeft(140));
    r.removeFromTop(6);

    // Row 2: tempo, gain
    row = r.removeFromTop(28);
    tempoLabel_.setBounds(row.removeFromLeft(60));
    tempo_.setBounds(row.removeFromLeft(300));
    row.removeFromLeft(20);
    gainLabel_.setBounds(row.removeFromLeft(90));
    gain_.setBounds(row.removeFromLeft(300));
    r.removeFromTop(8);

    // Row 3: name, strain, uuid
    row = r.removeFromTop(28);
    nameLabel_.setBounds(row.removeFromLeft(50));
    name_.setBounds(row.removeFromLeft(240).reduced(0, 2));
    row.removeFromLeft(12);
    strainLabel_.setBounds(row.removeFromLeft(50));
    strain_.setBounds(row.removeFromLeft(160).reduced(0, 2));
    row.removeFromLeft(12);
    uuid_.setBounds(row);
    r.removeFromTop(8);

    // Row 4: stages
    row = r.removeFromTop(30);
    for (auto& b : stageButtons_) b.setBounds(row.removeFromLeft(110).reduced(2));
    row.removeFromLeft(12);
    autoAdvance_.setBounds(row.removeFromLeft(170));
    loopStages_.setBounds(row.removeFromLeft(170));
    stageInfo_.setBounds(row);
    r.removeFromTop(8);

    // Row 5: bars + randomise
    row = r.removeFromTop(30);
    barsLabel_.setBounds(row.removeFromLeft(100));
    bars_.setBounds(row.removeFromLeft(360));
    row.removeFromLeft(12);
    randomise_.setBounds(row.removeFromLeft(140).reduced(2));
    randomGenes_.setBounds(row.removeFromLeft(130).reduced(2));
    resetBase_.setBounds(row.removeFromLeft(110).reduced(2));
    r.removeFromTop(8);

    // Row 6: store
    row = r.removeFromTop(30);
    save_.setBounds(row.removeFromLeft(100).reduced(2));
    duplicate_.setBounds(row.removeFromLeft(100).reduced(2));
    row.removeFromLeft(12);
    stored_.setBounds(row.removeFromLeft(380).reduced(2));
    load_.setBounds(row.removeFromLeft(80).reduced(2));
    refresh_.setBounds(row.removeFromLeft(70).reduced(2));
    openFolder_.setBounds(row.removeFromLeft(80).reduced(2));
    status_.setBounds(r.removeFromTop(20));
    r.removeFromTop(6);

    // Loop view
    loopView_.setBounds(r.removeFromTop(80));
    r.removeFromTop(14);

    // Stage settings knobs
    stageSettingsTitle_.setBounds(r.removeFromTop(22));
    row = r.removeFromTop(96);
    Knob* knobs[] = {&lengthBars_, &density_, &velocity_, &octave_, &swing_, &mutation_, &attack_, &release_, &brightness_, &complexity_};
    const int kw = row.getWidth() / 10;
    for (auto* k : knobs) {
        auto cell = row.removeFromLeft(kw);
        k->label.setBounds(cell.removeFromBottom(18));
        k->slider.setBounds(cell);
    }
    r.removeFromTop(18);

    // Genes
    genesTitle_.setBounds(r.removeFromTop(22));
    auto genesArea = r;
    auto labels = genesArea.removeFromBottom(18);
    const int gw = genesArea.getWidth() / kNumGenes;
    for (int i = 0; i < kNumGenes; ++i) {
        genes_[size_t(i)].setBounds(genesArea.removeFromLeft(gw).reduced(3, 0));
        geneLabels_[size_t(i)].setBounds(labels.removeFromLeft(gw));
    }
}
