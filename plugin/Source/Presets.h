#pragma once
#include "Genes.h"
#include <vector>
#include <string>

namespace km
{
struct Preset
{
    std::string name, category;
    Genome genes;
};

// Werks-Presets. Index 0 ist "Init" (Grundwerte). Programmwechsel n wählt factoryPresets()[n].
const std::vector<Preset>& factoryPresets();
std::vector<std::string> presetCategories();
} // namespace km
