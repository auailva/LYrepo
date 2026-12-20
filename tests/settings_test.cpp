// Host-side unit checks for the appearance settings document (no game needed).
// Build: see tools/run-tests.sh
#include "../plugins/AppearanceStudio/appearance_settings.hpp"
#include <cassert>
#include <iostream>

using namespace cabbird::plugins::appearance::settings;

static int failures{};
#define CHECK(condition) do { if (!(condition)) { ++failures; std::cerr << "FAIL " << __LINE__ << ": " #condition "\n"; } } while (0)

template <class F> static bool Throws(F&& f) { try { f(); } catch (...) { return true; } return false; }

static Preset MakePreset(const char* name, std::uint32_t level, std::string records) {
    Preset preset;
    preset.name = name;
    preset.values[0] = 1;
    preset.values[5] = level;
    preset.records = std::move(records);
    return preset;
}

int main() {
    // Round trip of the full v4 document.
    Settings settings;
    settings.values = {1, 0, 1, 1, 0, 90, 9, 5, 1, 0, 1};
    settings.records = R"({"schemaVersion":2,"heroes":{},"heroConfigs":{},"pets":{},"dorm":"{}","wardrobe":"{}"})";
    settings.file = "looks.cfg";
    settings.presets.push_back(MakePreset("日常", 80, R"({"a":1})"));
    settings.presets.push_back(MakePreset("典礼", 100, R"({"b":2})"));
    const auto document = Encode(settings);
    const auto decoded = Decode(Json::parse(document.dump()), kConfigVersion);
    CHECK(decoded == settings);
    CHECK(document.at("presets").size() == 2);
    CHECK(document.at("presets")[0].at("name") == "日常");

    // Schema and encoder agree on required keys.
    const auto schema = Schema();
    CHECK(schema.at("required").size() == 4);
    CHECK(schema.at("properties").contains("presets"));
    CHECK(schema.at("properties").at("presets").at("maxItems") == kMaxPresets);

    // v3 -> v4: no presets key, values already use the current 11-slot layout.
    {
        Json legacy = {{"values", Json::array({1, 0, 1, 0, 1, 80, 7, 6, 1, 1, 0})},
                       {"records", ""}, {"file", "skins.cfg"}};
        const auto migrated = Decode(legacy, 3);
        CHECK(migrated.values == (std::array<std::uint32_t, 11>{1, 0, 1, 0, 1, 80, 7, 6, 1, 1, 0}));
        CHECK(migrated.presets.empty());
    }
    // v2 -> v4: 10 slots, the last slot (max tuning) moves from 9 to 10.
    {
        Json legacy = {{"values", Json::array({1, 0, 1, 0, 1, 80, 7, 6, 1, 1})},
                       {"records", ""}, {"file", "skins.cfg"}};
        const auto migrated = Decode(legacy, 2);
        CHECK(migrated.values == (std::array<std::uint32_t, 11>{1, 0, 1, 0, 1, 80, 7, 6, 1, 0, 1}));
    }
    // v1 -> v4: retired heroStar slot is dropped, newer slots default off.
    {
        Json legacy = {{"values", Json::array({1, 0, 1, 0, 1, 80, 5, 0, 6, 1, 1})},
                       {"records", ""}, {"file", "skins.cfg"}};
        const auto migrated = Decode(legacy, 1);
        CHECK(migrated.values == (std::array<std::uint32_t, 11>{1, 0, 1, 0, 1, 80, 5, 6, 1, 0, 1}));
    }
    // Preset validation.
    {
        auto bad = settings;
        bad.presets.push_back(MakePreset("日常", 80, "{}"));
        const auto doc = Encode(bad);
        CHECK(Throws([&] { (void)Decode(doc, 4); })); // duplicate name

        auto tooMany = settings;
        for (int i = 0; i < static_cast<int>(kMaxPresets); ++i) tooMany.presets.push_back(MakePreset(("p" + std::to_string(i)).c_str(), 80, "{}"));
        CHECK(Throws([&] { (void)Decode(Encode(tooMany), 4); }));

        auto outOfRange = Encode(settings);
        outOfRange["presets"][0]["values"][5] = 101;
        CHECK(Throws([&] { (void)Decode(outOfRange, 4); }));

        auto extraKey = Encode(settings);
        extraKey["presets"][0]["extra"] = 1;
        CHECK(Throws([&] { (void)Decode(extraKey, 4); }));

        auto emptyName = Encode(settings);
        emptyName["presets"][0]["name"] = "";
        CHECK(Throws([&] { (void)Decode(emptyName, 4); }));

        auto longRecords = Encode(settings);
        longRecords["presets"][0]["records"] = std::string(kMaxPresetRecords + 1, 'x');
        CHECK(Throws([&] { (void)Decode(longRecords, 4); }));
    }
    // Existing scalar limits still hold.
    {
        auto bad = Encode(settings);
        bad["values"][0] = 2;
        CHECK(Throws([&] { (void)Decode(bad, 4); }));
        auto emptyFile = Encode(settings);
        emptyFile["file"] = "";
        CHECK(Throws([&] { (void)Decode(emptyFile, 4); }));
    }

    if (failures == 0) std::cout << "settings_test: all checks passed\n";
    return failures == 0 ? 0 : 1;
}
