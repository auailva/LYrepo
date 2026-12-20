#pragma once
#include <array>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>

namespace cabbird::plugins::appearance::settings {
using Json = nlohmann::json;
// Only the four local appearance switches remain. Trial heroes and the
// level/rank/tuning overlays were removed in config version 5; old documents
// are still decoded and migrated by keeping the first four slots.
inline constexpr std::array<const char*, 4> kKeys{
    "unlockWardrobe", "unlockHeroSkins", "unlockPetSkins", "unlockDormSkins"};
inline constexpr std::array<const char*, 4> kLabelKeys{
    "wardrobe", "hero-skins", "pet-skins", "dorm"};
inline constexpr std::array<const char*, 4> kLabels{
    "Player wardrobe", "Character skins", "Kibo skins", "Dorm backgrounds"};
inline constexpr std::array<std::uint32_t, 4> kMinimum{0, 0, 0, 0};
inline constexpr std::array<std::uint32_t, 4> kMaximum{1, 1, 1, 1};
inline constexpr const char* kConfigId = "appearance-settings-v1";
inline constexpr std::uint32_t kConfigVersion = 5;

// Retired switch layout used by config versions 1-4 (and by v4 presets):
// 0-3 the four switches, 4 trial heroes, 5-7 trial level/rank/grade,
// 8-10 max level / max rank / max tuning. Only slots 0-3 survive migration.
inline constexpr std::size_t kLegacySlots = 11;
inline constexpr std::array<std::uint32_t, kLegacySlots> kLegacyMinimum{0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0};
inline constexpr std::array<std::uint32_t, kLegacySlots> kLegacyMaximum{1, 1, 1, 1, 1, 100, 12, 6, 1, 1, 1};
inline constexpr std::uint32_t kLegacyMaxLevel = 100;

// Appearance presets: named snapshots of the four feature switches, the local
// wardrobe/skin/dorm selections and the trial attributes. The limits keep the
// whole config document comfortably below the 1 MiB read cap in plugin.cpp.
inline constexpr std::size_t kMaxPresets = 12;
inline constexpr std::size_t kMaxPresetName = 120;
inline constexpr std::size_t kMaxPresetRecords = 262144;
inline constexpr std::size_t kMaxPresetBytes = 524288;

struct Preset {
    std::string name;
    std::array<std::uint32_t, kKeys.size()> values{};
    std::string records;
    bool operator==(const Preset&) const = default;
};

struct Settings {
    std::array<std::uint32_t, kKeys.size()> values{};
    std::string records;
    std::string file{"skins.cfg"};
    std::vector<Preset> presets;
    bool operator==(const Settings&) const = default;
};

inline std::size_t PresetBytes(const std::vector<Preset>& presets) {
    std::size_t total{};
    for (const auto& preset : presets) total += preset.records.size();
    return total;
}

inline Json Encode(const Settings& settings) {
    Json presets = Json::array();
    for (const auto& preset : settings.presets)
        presets.push_back({{"name", preset.name}, {"values", preset.values}, {"records", preset.records}});
    return {{"values", settings.values}, {"records", settings.records}, {"file", settings.file}, {"presets", std::move(presets)}};
}

// Decodes a preset and keeps its four switch slots. version <= 4 presets used
// the retired 11-slot layout; both layouts are validated in full first.
inline Preset DecodePreset(const Json& item, std::uint32_t version) {
    if (!item.is_object() || item.size() != 3 || !item.contains("name") || !item.contains("values") || !item.contains("records"))
        throw std::runtime_error("Invalid appearance preset entry");
    Preset preset;
    preset.name = item.at("name").get<std::string>();
    preset.records = item.at("records").get<std::string>();
    const auto& values = item.at("values");
    if (preset.name.empty() || preset.name.size() > kMaxPresetName || preset.name.find('\0') != std::string::npos)
        throw std::runtime_error("Invalid appearance preset name");
    if (preset.records.size() > kMaxPresetRecords)
        throw std::runtime_error("Invalid appearance preset records");
    const bool legacy = version < 5;
    if (!values.is_array() || values.size() != (legacy ? kLegacySlots : kKeys.size()))
        throw std::runtime_error("Invalid appearance preset values");
    for (std::size_t i = 0; i < values.size(); ++i) {
        const auto minimum = legacy ? kLegacyMinimum[i] : kMinimum[i];
        const auto maximum = legacy ? kLegacyMaximum[i] : kMaximum[i];
        if (!values[i].is_number_integer() || values[i] < minimum || values[i] > maximum)
            throw std::runtime_error("Invalid appearance preset setting");
        if (i < kKeys.size()) preset.values[i] = values[i].get<std::uint32_t>();
    }
    return preset;
}

inline Settings Decode(const Json& document, std::uint32_t version = kConfigVersion) {
    const auto& values = document.at("values");
    if (version < 1 || version > kConfigVersion || !values.is_array())
        throw std::runtime_error("Invalid appearance settings version or size");
    const bool legacy = version < 5;
    const std::size_t expected = legacy ? (version == 2 ? 10 : kLegacySlots) : kKeys.size();
    if (values.size() != expected)
        throw std::runtime_error("Invalid appearance settings version or size");
    Settings result;
    for (std::size_t i = 0; i < values.size(); ++i) {
        std::size_t target = i;
        std::uint32_t minimum = legacy ? kLegacyMinimum[i] : kMinimum[i];
        std::uint32_t maximum = legacy ? kLegacyMaximum[i] : kMaximum[i];
        if (version == 1) {
            // v1 had ten slots with a retired heroStar slot at index 7 that is
            // dropped; newer slots past it shift down by one.
            minimum = i == 5 ? 1u : 0u;
            maximum = i == 5 ? kLegacyMaxLevel : i >= 6 && i <= 8 ? 6u : 1u;
            if (i == 7) continue; // Remove only the retired heroStar slot.
            target = i > 7 ? i - 1 : i;
        }
        if (!values[i].is_number_integer() || values[i] < minimum || values[i] > maximum)
            throw std::runtime_error("Invalid appearance setting");
        // Slots past the four switches belonged to removed features; their
        // legacy values are validated above and then discarded.
        if (target < kKeys.size()) result.values[target] = values[i].get<std::uint32_t>();
    }
    result.records = document.at("records").get<std::string>();
    result.file = document.at("file").get<std::string>();
    if (result.file.empty() || result.file.size() >= 128 || result.file.find('\0') != std::string::npos || result.records.size() > 524288)
        throw std::runtime_error("Invalid appearance record settings");
    if (version >= 4) {
        const auto& presets = document.at("presets");
        if (!presets.is_array() || presets.size() > kMaxPresets)
            throw std::runtime_error("Invalid appearance preset list");
        std::size_t total{};
        for (const auto& item : presets) {
            auto preset = DecodePreset(item, version);
            for (const auto& existing : result.presets)
                if (existing.name == preset.name) throw std::runtime_error("Duplicate appearance preset name");
            total += preset.records.size();
            if (total > kMaxPresetBytes) throw std::runtime_error("Appearance presets exceed the size limit");
            result.presets.push_back(std::move(preset));
        }
    }
    return result;
}

inline Json Schema() {
    Json values = Json::array();
    for (std::size_t i = 0; i < kKeys.size(); ++i)
        values.push_back({{"type", "integer"}, {"minimum", kMinimum[i]}, {"maximum", kMaximum[i]}});
    Json preset_values = Json::array();
    for (std::size_t i = 0; i < kKeys.size(); ++i)
        preset_values.push_back({{"type", "integer"}, {"minimum", kMinimum[i]}, {"maximum", kMaximum[i]}});
    return {{"type", "object"}, {"properties", {
        {"values", {{"type", "array"}, {"items", values}, {"minItems", kKeys.size()}, {"maxItems", kKeys.size()}, {"additionalItems", false}}},
        {"records", {{"type", "string"}, {"maxLength", 524288}}},
        {"file", {{"type", "string"}, {"minLength", 1}, {"maxLength", 127}}},
        {"presets", {{"type", "array"}, {"maxItems", kMaxPresets}, {"items", {
            {"type", "object"},
            {"properties", {
                {"name", {{"type", "string"}, {"minLength", 1}, {"maxLength", kMaxPresetName}}},
                {"values", {{"type", "array"}, {"items", preset_values}, {"minItems", kKeys.size()}, {"maxItems", kKeys.size()}, {"additionalItems", false}}},
                {"records", {{"type", "string"}, {"maxLength", kMaxPresetRecords}}}}},
            {"required", {"name", "values", "records"}},
            {"additionalProperties", false}}}}}}},
        {"required", {"values", "records", "file", "presets"}}, {"additionalProperties", false}};
}
} // namespace cabbird::plugins::appearance::settings
