// The seeds the plugin holds while it runs, plus the stage clock.
// Header-only, C++17, no dependencies.
//
// Startup: every new plugin instance fills all slots with base values
// (makeBaseSeed). Saved seeds come back only via loadIntoSlot(uuid).
// [ANNAHME] Number of slots (8). [ANNAHME] When a DAW reopens a project,
// setState() restores what was there instead of the base values, as hosts expect.
#pragma once

#include "SeedStore.h"

#include <array>
#include <string>

namespace keimling {

constexpr int kNumSeedSlots = 8;

// Counts bars and moves a seed through the stages that are switched on.
struct StageClock {
    int barInStage = 0;

    // Call once per finished bar. Returns true if the stage changed.
    bool onBarEnd(Seed& seed) {
        if (!seed.autoAdvance) return false;
        if (++barInStage < seed.stage(seed.currentStage).lengthBars) return false;
        barInStage = 0;
        const Stage next = seed.nextStage(seed.currentStage);
        auto rank = [](Stage s) { return std::find(kStageOrder.begin(), kStageOrder.end(), int(s)); };
        if (!seed.loopStages && rank(next) <= rank(seed.currentStage)) return false;  // stay in the last one
        seed.currentStage = next;
        return true;
    }
    void reset(Seed& seed) { barInStage = 0; seed.currentStage = Stage::Keimen; }
};

class SeedBank {
public:
    explicit SeedBank(SeedStore store = SeedStore()) : store_(std::move(store)) { resetAllToBase(); }

    // Startup state: every slot is a fresh base seed in stage Keimen.
    void resetAllToBase() {
        for (int i = 0; i < kNumSeedSlots; ++i) resetSlotToBase(i);
        active_ = 0;
    }
    void resetSlotToBase(int slot) {
        if (!valid(slot)) return;
        slots_[size_t(slot)] = makeBaseSeed("Keimling " + std::to_string(slot + 1));
        clocks_[size_t(slot)] = {};
    }

    Seed& seed(int slot) { return slots_[size_t(clampSlot(slot))]; }
    const Seed& seed(int slot) const { return slots_[size_t(clampSlot(slot))]; }
    StageClock& clock(int slot) { return clocks_[size_t(clampSlot(slot))]; }

    int activeSlot() const { return active_; }
    void setActiveSlot(int slot) { active_ = clampSlot(slot); }
    Seed& active() { return seed(active_); }

    // Genome to feed the chord engine/arranger right now.
    Genome activeGenome() const { const Seed& s = seed(active_); return s.genomeFor(s.currentStage); }

    bool saveSlot(int slot, std::string* error = nullptr) {
        if (!valid(slot)) { if (error) *error = "invalid slot"; return false; }
        return store_.save(slots_[size_t(slot)], error);
    }
    // Loads a stored seed into a slot; it starts again at Keimen.
    bool loadIntoSlot(int slot, const std::string& uuid, std::string* error = nullptr) {
        if (!valid(slot)) { if (error) *error = "invalid slot"; return false; }
        auto s = store_.load(uuid, error);
        if (!s) return false;
        slots_[size_t(slot)] = std::move(*s);
        clocks_[size_t(slot)].reset(slots_[size_t(slot)]);
        return true;
    }
    // Copy of a slot with a new UUID (so saving does not overwrite the original).
    void duplicateAsNew(int slot) {
        if (!valid(slot)) return;
        Seed& s = slots_[size_t(slot)];
        s.uuid = generateUuid();
        s.name += " (Kopie)";
        s.createdAt = s.modifiedAt = seed_detail::nowSeconds();
    }

    SeedStore& store() { return store_; }

    // DAW project state (getStateInformation / setStateInformation in JUCE).
    std::string getState() const {
        auto o = json::Value::object();
        o["format"] = "keimling-bank";
        o["version"] = kSeedFormatVersion;
        o["activeSlot"] = active_;
        auto arr = json::Value::array();
        for (const auto& s : slots_) arr.push(toJson(s));
        o["slots"] = std::move(arr);
        return o.dump(0);
    }
    // On any error the bank falls back to base values and returns false.
    bool setState(const std::string& text) {
        resetAllToBase();
        auto v = json::parse(text);
        if (!v || !v->isObject()) return false;
        if (auto* f = v->find("format"); !f || f->asString() != "keimling-bank") return false;
        if (auto* arr = v->find("slots"); arr && arr->isArray()) {
            int i = 0;
            for (const auto& j : arr->items()) {
                if (i >= kNumSeedSlots) break;
                if (auto s = seedFromJson(j)) slots_[size_t(i)] = std::move(*s);
                ++i;
            }
        }
        if (auto* a = v->find("activeSlot")) active_ = clampSlot(int(a->asNumber()));
        return true;
    }

private:
    static bool valid(int slot) { return slot >= 0 && slot < kNumSeedSlots; }
    static int clampSlot(int slot) { return std::clamp(slot, 0, kNumSeedSlots - 1); }

    SeedStore store_;
    std::array<Seed, kNumSeedSlots> slots_{};
    std::array<StageClock, kNumSeedSlots> clocks_{};
    int active_ = 0;
};

}  // namespace keimling
