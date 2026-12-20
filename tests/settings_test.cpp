// Host-side unit checks for the appearance settings document (no game needed).
// Build: see tools/run-tests.sh
#include "../plugins/AppearanceStudio/appearance_settings.hpp"
#include <cassert>
#include <iostream>

using namespace cabbird::plugins::appearance::settings;

static int failures{};
#define CHECK(condition) do { if (!(condition)) { ++failures; std::cerr << "FAIL " << __LINE__ << ": " #condition "\n"; } } while (0)

template <class F> static bool Throws(F&& f) { try { f(); } catch (...) { return true; } return false; }

static Preset MakePreset(const char* name, std::string records) {
    Preset preset;
    preset.name = name;
    preset.values = {1, 0, 1, 1};
    preset.records = std::move(records);
    return preset;
}

static Json LegacyPreset(const char* name, std::string records) {
    return {{"name", name}, {"values", Json::array({0, 1, 1, 0, 1, 80, 7, 6, 1, 1, 0})}, {"records", std::move(records)}};
}

int main() {
    static_assert(kKeys.size() == 4);
    static_assert(kConfigVersion == 5);

    // Round trip of the full v5 document.
    Settings settings;
    settings.values = {1, 0, 1, 1};
    settings.records = R"({"schemaVersion":2,"heroes":{},"heroConfigs":{},"pets":{},"dorm":"{}","wardrobe":"{}"})";
    settings.file = "looks.cfg";
    settings.presets.push_back(MakePreset("日常", R"({"a":1})"));
    settings.presets.push_back(MakePreset("典礼", R"({"b":2})"));
    const auto document = Encode(settings);
    CHECK(document.at("values").size() == 4);
    CHECK(document.at("presets")[0].at("values").size() == 4);
    const auto decoded = Decode(Json::parse(document.dump()), kConfigVersion);
    CHECK(decoded == settings);
    CHECK(document.at("presets").size() == 2);
    CHECK(document.at("presets")[0].at("name") == "日常");

    // Schema and encoder agree on required keys.
    const auto schema = Schema();
    CHECK(schema.at("required").size() == 4);
    CHECK(schema.at("properties").contains("presets"));
    CHECK(schema.at("properties").at("values").at("minItems") == 4);
    CHECK(schema.at("properties").at("values").at("maxItems") == 4);
    CHECK(schema.at("properties").at("presets").at("maxItems") == kMaxPresets);

    // v4 -> v5: retired trial/tuning slots are dropped, first four slots kept.
    {
        Json legacy = {{"values", Json::array({1, 0, 1, 0, 1, 80, 7, 6, 1, 1, 0})},
                       {"records", "r"}, {"file", "skins.cfg"},
                       {"presets", Json::array({LegacyPreset("旧方案", "{}")})}};
        const auto migrated = Decode(legacy, 4);
        CHECK(migrated.values == (std::array<std::uint32_t, 4>{1, 0, 1, 0}));
        CHECK(migrated.presets.size() == 1);
        CHECK(migrated.presets[0].name == "旧方案");
        CHECK(migrated.presets[0].values == (std::array<std::uint32_t, 4>{0, 1, 1, 0}));
        // Re-encoding emits the v5 four-slot layout.
        const auto reencoded = Encode(migrated);
        CHECK(reencoded.at("values").size() == 4);
        CHECK(reencoded.at("presets")[0].at("values").size() == 4);
    }
    // v3 -> v5: 11 slots, no presets key.
    {
        Json legacy = {{"values", Json::array({1, 0, 1, 0, 1, 80, 7, 6, 1, 1, 0})},
                       {"records", ""}, {"file", "skins.cfg"}};
        const auto migrated = Decode(legacy, 3);
        CHECK(migrated.values == (std::array<std::uint32_t, 4>{1, 0, 1, 0}));
        CHECK(migrated.presets.empty());
    }
    // v2 -> v5: 10 slots.
    {
        Json legacy = {{"values", Json::array({0, 1, 1, 1, 0, 80, 7, 6, 1, 1})},
                       {"records", ""}, {"file", "skins.cfg"}};
        const auto migrated = Decode(legacy, 2);
        CHECK(migrated.values == (std::array<std::uint32_t, 4>{0, 1, 1, 1}));
    }
    // v1 -> v5: 11 slots with the retired heroStar slot at index 7 dropped.
    {
        Json legacy = {{"values", Json::array({1, 0, 1, 0, 1, 80, 5, 0, 6, 1, 1})},
                       {"records", ""}, {"file", "skins.cfg"}};
        const auto migrated = Decode(legacy, 1);
        CHECK(migrated.values == (std::array<std::uint32_t, 4>{1, 0, 1, 0}));
    }
    // Legacy documents are still validated in full before the retired slots are dropped.
    {
        auto badLegacy = Json{{"values", Json::array({1, 0, 1, 0, 1, 101, 7, 6, 1, 1, 0})},
                              {"records", ""}, {"file", "skins.cfg"}};
        CHECK(Throws([&] { (void)Decode(badLegacy, 4); })); // level above 100
        badLegacy["values"] = Json::array({1, 0, 1, 0, 1, 80, 7, 7, 1, 1, 0});
        CHECK(Throws([&] { (void)Decode(badLegacy, 4); })); // grade above 6
        Json v4BadPreset = {{"values", Json::array({0, 0, 0, 0, 0, 80, 7, 6, 0, 0, 0})}, {"records", ""}, {"file", "skins.cfg"},
                            {"presets", Json::array({LegacyPreset("坏", "{}")})}};
        v4BadPreset["presets"][0]["values"][10] = 2;
        CHECK(Throws([&] { (void)Decode(v4BadPreset, 4); })); // retired slot out of range
        Json v4ShortPreset = v4BadPreset;
        v4ShortPreset["presets"][0]["values"] = Json::array({0, 1, 1, 0});
        CHECK(Throws([&] { (void)Decode(v4ShortPreset, 4); })); // v4 preset must have 11 slots
    }
    // Current layout rejects the retired extra slots.
    {
        auto extra = Encode(settings);
        extra["values"].push_back(1);
        CHECK(Throws([&] { (void)Decode(extra, kConfigVersion); }));
        auto legacyShape = Encode(settings);
        legacyShape["values"] = Json::array({1, 0, 1, 1, 1, 80, 7, 6, 1, 1, 0});
        CHECK(Throws([&] { (void)Decode(legacyShape, kConfigVersion); }));
    }
    // Preset validation.
    {
        auto bad = settings;
        bad.presets.push_back(MakePreset("日常", "{}"));
        const auto doc = Encode(bad);
        CHECK(Throws([&] { (void)Decode(doc, 5); })); // duplicate name

        auto tooMany = settings;
        for (int i = 0; i < static_cast<int>(kMaxPresets); ++i) tooMany.presets.push_back(MakePreset(("p" + std::to_string(i)).c_str(), "{}"));
        CHECK(Throws([&] { (void)Decode(Encode(tooMany), 5); }));

        auto outOfRange = Encode(settings);
        outOfRange["presets"][0]["values"][2] = 2;
        CHECK(Throws([&] { (void)Decode(outOfRange, 5); }));

        auto tooLong = Encode(settings);
        tooLong["presets"][0]["values"].push_back(1);
        CHECK(Throws([&] { (void)Decode(tooLong, 5); }));

        auto extraKey = Encode(settings);
        extraKey["presets"][0]["extra"] = 1;
        CHECK(Throws([&] { (void)Decode(extraKey, 5); }));

        auto emptyName = Encode(settings);
        emptyName["presets"][0]["name"] = "";
        CHECK(Throws([&] { (void)Decode(emptyName, 5); }));

        auto longRecords = Encode(settings);
        longRecords["presets"][0]["records"] = std::string(kMaxPresetRecords + 1, 'x');
        CHECK(Throws([&] { (void)Decode(longRecords, 5); }));
    }
    // Existing scalar limits still hold.
    {
        auto bad = Encode(settings);
        bad["values"][0] = 2;
        CHECK(Throws([&] { (void)Decode(bad, 5); }));
        auto emptyFile = Encode(settings);
        emptyFile["file"] = "";
        CHECK(Throws([&] { (void)Decode(emptyFile, 5); }));
        auto badVersion = Encode(settings);
        CHECK(Throws([&] { (void)Decode(badVersion, 6); }));
        CHECK(Throws([&] { (void)Decode(badVersion, 0); }));
    }

    if (failures == 0) std::cout << "settings_test: all checks passed\n";
    return failures == 0 ? 0 : 1;
}
