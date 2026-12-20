#pragma once
#include <array>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>

namespace cabbird::plugins::appearance::settings {
using Json = nlohmann::json;
inline constexpr std::uint32_t kMaxLevel = 100, kMaxRank = 12, kMaxGrade = 6;
inline constexpr std::uint32_t kDefaultLevel = 80, kDefaultRank = 7, kDefaultGrade = 6;
inline constexpr std::array<const char*, 11> kKeys{
    "unlockWardrobe", "unlockHeroSkins", "unlockPetSkins", "unlockDormSkins", "unlockAllHeroes",
    "heroLevel", "heroRank", "heroGrade", "heroMaxLevel", "heroMaxRank", "heroMaxTuning"};
inline constexpr std::array<const char*, 11> kLabelKeys{
    "wardrobe", "hero-skins", "pet-skins", "dorm", "trial-heroes", "level", "rank", "grade", "max-level", "max-rank", "max-tuning"};
inline constexpr std::array<const char*, 11> kLabels{
    "Player wardrobe", "Character skins", "Kibo skins", "Dorm backgrounds", "Trial all characters",
    "Level", "Talent rank", "Tuning", "Max character level (affects attributes; safety not guaranteed)",
    "Max character talent rank", "Max character tuning (visual only, no effects)"};
inline constexpr std::array<std::uint32_t, 11> kMinimum{0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0};
inline constexpr std::array<std::uint32_t, 11> kMaximum{1, 1, 1, 1, 1, kMaxLevel, kMaxRank, kMaxGrade, 1, 1, 1};
inline constexpr const char* kConfigId = "appearance-settings-v1";
inline constexpr std::uint32_t kConfigVersion = 4;
inline constexpr bool IsTrialSetting(std::size_t index) { return index >= 5 && index <= 7; }

// Appearance presets: named snapshots of the feature switches, the local
// wardrobe/skin/dorm selections and the trial attributes. The limits keep the
// whole config document comfortably below the 1 MiB read cap in plugin.cpp.
inline constexpr std::size_t kMaxPresets = 12;
inline constexpr std::size_t kMaxPresetName = 120;
inline constexpr std::size_t kMaxPresetRecords = 262144;
inline constexpr std::size_t kMaxPresetBytes = 524288;

struct Preset {
    std::string name;
    std::array<std::uint32_t, kKeys.size()> values{0, 0, 0, 0, 0, kDefaultLevel, kDefaultRank, kDefaultGrade, 0, 0, 0};
    std::string records;
    bool operator==(const Preset&) const = default;
};

struct Settings {
    std::array<std::uint32_t, kKeys.size()> values{0, 0, 0, 0, 0, kDefaultLevel, kDefaultRank, kDefaultGrade, 0, 0, 0};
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

inline Preset DecodePreset(const Json& item) {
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
    if (!values.is_array() || values.size() != kKeys.size())
        throw std::runtime_error("Invalid appearance preset values");
    for (std::size_t i = 0; i < values.size(); ++i) {
        if (!values[i].is_number_integer() || values[i] < kMinimum[i] || values[i] > kMaximum[i])
            throw std::runtime_error("Invalid appearance preset setting");
        preset.values[i] = values[i].get<std::uint32_t>();
    }
    return preset;
}

inline Settings Decode(const Json& document, std::uint32_t version = kConfigVersion) {
    const auto& values = document.at("values");
    const bool legacy = version == 1;
    if (version < 1 || version > kConfigVersion || !values.is_array() || values.size() != (version == 2 ? 10 : kKeys.size()))
        throw std::runtime_error("Invalid appearance settings version or size");
    Settings result;
    for (std::size_t i = 0; i < values.size(); ++i) {
        const auto minimum = legacy ? (i == 5 ? 1u : 0u) : kMinimum[i];
        const auto maximum = legacy ? (i == 5 ? kMaxLevel : i >= 6 && i <= 8 ? 6u : 1u) : kMaximum[i];
        if (!values[i].is_number_integer() || values[i] < minimum || values[i] > maximum)
            throw std::runtime_error("Invalid appearance setting");
        if (legacy && i == 7) continue; // Remove only the retired heroStar slot.
        auto target = legacy && i > 7 ? i - 1 : i;
        // v3 added the "max talent rank" toggle at index 9, shifting max tuning to 10.
        if (version < 3 && target == 9) ++target;
        result.values[target] = values[i].get<std::uint32_t>();
    }
    // Native talent rows start at one; older releases allowed an unset zero.
    if (legacy && result.values[6] == 0) result.values[6] = 1;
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
            auto preset = DecodePreset(item);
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
