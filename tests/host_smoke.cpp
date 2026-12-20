// Host-side load smoke test (no game required).
//
// Loads the built plugin.dll through its C entry point and drives
// on_load / on_start / on_update / on_draw / on_stop / on_unload against a mock
// cabbird host. The mock service tables are laid out from the vendored SDK
// headers (pinned to Cabbird v1.6.0), so every `struct_size < sizeof(...)` gate
// in the plugin is exercised against the released host ABI.
//
// Build: see tools/run-tests.sh
#include <windows.h>
#include <nlohmann/json.hpp>

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "cabbird/sdk/plugin.h"
#include "cabbird/sdk/services/core.h"
#include "cabbird/sdk/services/game_lifecycle.h"
#include "cabbird/sdk/services/il2cpp.h"
#include "cabbird/sdk/services/ipc.h"
#include "cabbird/sdk/services/json.h"
#include "cabbird/sdk/services/localization.h"
#include "cabbird/sdk/services/platform.h"
#include "cabbird/sdk/services/profile.h"
#include "cabbird/sdk/services/ui.h"
#include "cabbird/sdk/services/ui_resources.h"
#include "cabbird/sdk/services/unity_method_hook.h"

using json = nlohmann::json;

// These are the exact layouts of the released Cabbird v1.6.0 host that the
// plugin is built against. They catch accidental drift when the vendored SDK
// headers are refreshed: a larger service struct makes the plugin's
// `struct_size < sizeof(...)` gate fail and the host reports
// "plugin is not runnable after enable operation" (waiting for service).
static_assert(sizeof(CabbirdHostApiV1) == 64);
static_assert(sizeof(CabbirdPluginDescriptorV1) == 120);
static_assert(sizeof(CabbirdCoreServiceV1) == 72);
static_assert(sizeof(CabbirdUiServiceV1) == 464, "CabbirdUiServiceV1 must match the v1.6.0 host layout");
static_assert(sizeof(CabbirdIl2CppServiceV2) == 40);
static_assert(sizeof(CabbirdUnityMethodHookServiceV1) == 64);
static_assert(sizeof(CabbirdGameLifecycleServiceV1) == 32);
static_assert(sizeof(CabbirdConfigServiceV1) == 56);
static_assert(sizeof(CabbirdSchedulerServiceV1) == 32);
static_assert(sizeof(CabbirdStorageServiceV1) == 40);
static_assert(sizeof(CabbirdIpcServiceV1) == 80);
static_assert(sizeof(CabbirdIpcEndpointDescriptorV1) == 160);
static_assert(sizeof(CabbirdJsonServiceV1) == 112);
static_assert(sizeof(CabbirdProfileServiceV1) == 24);
static_assert(sizeof(CabbirdLocalizationServiceV1) == 32);
static_assert(sizeof(CabbirdInputServiceV1) == 56);
static_assert(sizeof(CabbirdWindowServiceV1) == 72);
static_assert(sizeof(CabbirdWindowSpecV1) == 72);
static_assert(sizeof(CabbirdWindowStateV1) == 32);
static_assert(sizeof(CabbirdHotkeySpecV1) == 32);
static_assert(sizeof(CabbirdInputSnapshotV1) == 80);

static int g_failures{};
#define CHECK(condition) do { if (!(condition)) { ++g_failures; std::printf("FAIL %d: %s\n", __LINE__, #condition); } } while (0)

static CabbirdStatusV1 Ok() { return {CABBIRD_STATUS_V1_OK, 0, {nullptr, 0}}; }
static CabbirdStatusV1 Status(std::uint32_t code) { return {code, 0, {nullptr, 0}}; }
static CabbirdStringViewV1 View(const std::string& text) { return {text.data(), text.size()}; }
static std::string Str(CabbirdStringViewV1 value) { return value.data ? std::string(value.data, value.size) : std::string(); }
static CabbirdGenerationHandleV1 Handle(std::uint64_t id) { return {id, 1}; }
static std::uint64_t NextHandle() { static std::uint64_t next = 10; return next++; }

// ---------------------------------------------------------------- core / logs
static std::vector<std::string> g_logs;
static void CABBIRD_CALL CoreLog(void*, std::uint32_t level, CabbirdStringViewV1 message) {
    auto text = Str(message);
    g_logs.push_back(text);
    std::printf("  [plugin log %u] %s\n", level, text.c_str());
}

// ------------------------------------------------------------------ JSON nodes
static CabbirdStatusV1 CopyOut(const std::string& value, char* destination, std::size_t* inout_size) {
    if (!inout_size) return Status(CABBIRD_STATUS_V1_INVALID_ARGUMENT);
    const std::size_t need = value.size() + 1;
    if (!destination) { *inout_size = need; return Ok(); }
    if (*inout_size < need) { *inout_size = need; return Status(CABBIRD_STATUS_V1_BUFFER_TOO_SMALL); }
    std::memcpy(destination, value.data(), value.size());
    destination[value.size()] = '\0';
    *inout_size = need;
    return Ok();
}

struct JsonNodes {
    std::vector<std::unique_ptr<json>> roots;
    std::map<std::uint64_t, json*> nodes;
    std::uint64_t next{1};
    std::uint64_t Add(json* node) { const auto id = next++; nodes[id] = node; return id; }
    json* Find(CabbirdGenerationHandleV1 handle) const {
        const auto found = nodes.find(handle.id);
        return found == nodes.end() ? nullptr : found->second;
    }
} g_json;

static CabbirdStatusV1 CABBIRD_CALL JsonParse(void*, CabbirdStringViewV1 document, CabbirdGenerationHandleV1* handle) {
    if (!handle || !document.data) return Status(CABBIRD_STATUS_V1_INVALID_ARGUMENT);
    try {
        auto parsed = std::make_unique<json>(json::parse(document.data, document.data + document.size));
        json* root = parsed.get();
        g_json.roots.push_back(std::move(parsed));
        handle->id = g_json.Add(root); handle->generation = 1;
        return Ok();
    } catch (...) { return Status(CABBIRD_STATUS_V1_FAILED); }
}
static CabbirdStatusV1 CABBIRD_CALL JsonRelease(void*, CabbirdGenerationHandleV1 handle) {
    g_json.nodes.erase(handle.id); return Ok();
}
static CabbirdStatusV1 CABBIRD_CALL JsonKind(void*, CabbirdGenerationHandleV1 handle, std::uint32_t* kind) {
    json* node = g_json.Find(handle);
    if (!node || !kind) return Status(CABBIRD_STATUS_V1_INVALID_ARGUMENT);
    *kind = node->is_null() ? CABBIRD_JSON_V1_NULL : node->is_boolean() ? CABBIRD_JSON_V1_BOOLEAN
        : node->is_number() ? CABBIRD_JSON_V1_NUMBER : node->is_string() ? CABBIRD_JSON_V1_STRING
        : node->is_array() ? CABBIRD_JSON_V1_ARRAY : CABBIRD_JSON_V1_OBJECT;
    return Ok();
}
static CabbirdStatusV1 CABBIRD_CALL JsonBoolean(void*, CabbirdGenerationHandleV1 handle, std::int32_t* value) {
    json* node = g_json.Find(handle);
    if (!node || !node->is_boolean() || !value) return Status(CABBIRD_STATUS_V1_FAILED);
    *value = node->get<bool>() ? 1 : 0; return Ok();
}
static CabbirdStatusV1 CABBIRD_CALL JsonNumber(void*, CabbirdGenerationHandleV1 handle, double* value) {
    json* node = g_json.Find(handle);
    if (!node || !node->is_number() || !value) return Status(CABBIRD_STATUS_V1_FAILED);
    *value = node->get<double>(); return Ok();
}
static CabbirdStatusV1 CABBIRD_CALL JsonString(void*, CabbirdGenerationHandleV1 handle, char* destination, std::size_t* inout_size) {
    json* node = g_json.Find(handle);
    if (!node || !node->is_string()) return Status(CABBIRD_STATUS_V1_FAILED);
    return CopyOut(node->get<std::string>(), destination, inout_size);
}
static CabbirdStatusV1 CABBIRD_CALL JsonArraySize(void*, CabbirdGenerationHandleV1 handle, std::size_t* size) {
    json* node = g_json.Find(handle);
    if (!node || !node->is_array() || !size) return Status(CABBIRD_STATUS_V1_FAILED);
    *size = node->size(); return Ok();
}
static CabbirdStatusV1 CABBIRD_CALL JsonArrayItem(void*, CabbirdGenerationHandleV1 handle, std::size_t index, CabbirdGenerationHandleV1* child) {
    json* node = g_json.Find(handle);
    if (!node || !node->is_array() || !child || index >= node->size()) return Status(CABBIRD_STATUS_V1_NOT_FOUND);
    child->id = g_json.Add(&(*node)[index]); child->generation = 1; return Ok();
}
static CabbirdStatusV1 CABBIRD_CALL JsonObjectSize(void*, CabbirdGenerationHandleV1 handle, std::size_t* size) {
    json* node = g_json.Find(handle);
    if (!node || !node->is_object() || !size) return Status(CABBIRD_STATUS_V1_FAILED);
    *size = node->size(); return Ok();
}
static CabbirdStatusV1 CABBIRD_CALL JsonObjectKeyAt(void*, CabbirdGenerationHandleV1 handle, std::size_t index, char* destination, std::size_t* inout_size) {
    json* node = g_json.Find(handle);
    if (!node || !node->is_object() || index >= node->size()) return Status(CABBIRD_STATUS_V1_FAILED);
    std::size_t at{};
    for (auto item = node->begin(); item != node->end(); ++item, ++at)
        if (at == index) return CopyOut(item.key(), destination, inout_size);
    return Status(CABBIRD_STATUS_V1_FAILED);
}
static CabbirdStatusV1 CABBIRD_CALL JsonObjectFind(void*, CabbirdGenerationHandleV1 handle, CabbirdStringViewV1 key, CabbirdGenerationHandleV1* child) {
    json* node = g_json.Find(handle);
    if (!node || !node->is_object() || !child) return Status(CABBIRD_STATUS_V1_FAILED);
    const auto found = node->find(Str(key));
    if (found == node->end()) return Status(CABBIRD_STATUS_V1_NOT_FOUND);
    child->id = g_json.Add(&(*found)); child->generation = 1; return Ok();
}
static CabbirdStatusV1 CABBIRD_CALL JsonSerialize(void*, CabbirdGenerationHandleV1 handle, char* destination, std::size_t* inout_size) {
    json* node = g_json.Find(handle);
    if (!node) return Status(CABBIRD_STATUS_V1_FAILED);
    return CopyOut(node->dump(), destination, inout_size);
}

// ------------------------------------------------------------- profile service
static std::filesystem::path g_profile_path;
static CabbirdStatusV1 CABBIRD_CALL ProfileLoad(void*, CabbirdStringViewV1 path, CabbirdGenerationHandleV1* document) {
    if (!document || Str(path) != "compatibility.profile.json") return Status(CABBIRD_STATUS_V1_NOT_FOUND);
    std::ifstream in(g_profile_path, std::ios::binary);
    if (!in) { std::printf("  profile not found: %s\n", g_profile_path.string().c_str()); return Status(CABBIRD_STATUS_V1_FAILED); }
    std::stringstream buffer; buffer << in.rdbuf();
    CabbirdStringViewV1 text{nullptr, 0};
    const std::string source = buffer.str();
    text = {source.data(), source.size()};
    return JsonParse(nullptr, text, document);
}

// ------------------------------------------------------------- config service
struct ConfigDoc { std::uint32_t version{}; std::string text; };
static std::map<std::string, ConfigDoc> g_config_docs;
static std::map<std::string, std::uint32_t> g_config_schemas;
static std::uint32_t g_config_writes{};

static CabbirdStatusV1 CABBIRD_CALL ConfigRegisterSchema(void*, CabbirdStringViewV1 id, std::uint32_t version, CabbirdByteSpanV1 schema, CabbirdGenerationHandleV1* handle) {
    if (!handle || !schema.data || schema.size == 0) return Status(CABBIRD_STATUS_V1_INVALID_ARGUMENT);
    try {
        const auto parsed = json::parse(schema.data, schema.data + schema.size);
        if (!parsed.is_object()) return Status(CABBIRD_STATUS_V1_INVALID_ARGUMENT);
    } catch (...) { return Status(CABBIRD_STATUS_V1_INVALID_ARGUMENT); }
    g_config_schemas[Str(id)] = version;
    *handle = Handle(NextHandle());
    return Ok();
}
static CabbirdStatusV1 CABBIRD_CALL ConfigUnregisterSchema(void*, CabbirdGenerationHandleV1) { return Ok(); }
static CabbirdStatusV1 CABBIRD_CALL ConfigRead(void*, CabbirdStringViewV1 id, std::uint32_t* version, CabbirdMutableByteSpanV1 destination, std::size_t* inout_size) {
    if (!version || !inout_size) return Status(CABBIRD_STATUS_V1_INVALID_ARGUMENT);
    const auto found = g_config_docs.find(Str(id));
    if (found == g_config_docs.end()) return Status(CABBIRD_STATUS_V1_NOT_FOUND);
    const auto& doc = found->second;
    if (!destination.data) { *version = doc.version; *inout_size = doc.text.size(); return Ok(); }
    if (destination.size < doc.text.size()) { *inout_size = doc.text.size(); return Status(CABBIRD_STATUS_V1_BUFFER_TOO_SMALL); }
    std::memcpy(destination.data, doc.text.data(), doc.text.size());
    *version = doc.version; *inout_size = doc.text.size();
    return Ok();
}
static CabbirdStatusV1 CABBIRD_CALL ConfigWrite(void*, CabbirdStringViewV1 id, std::uint32_t version, CabbirdByteSpanV1 document) {
    g_config_docs[Str(id)] = {version, std::string(reinterpret_cast<const char*>(document.data), document.size)};
    ++g_config_writes;
    return Ok();
}

// ------------------------------------------------------------- storage service
static std::map<std::string, std::string> g_storage;
static CabbirdStatusV1 CABBIRD_CALL StorageRead(void*, CabbirdStringViewV1 path, CabbirdMutableByteSpanV1 destination, std::size_t* inout_size) {
    if (!inout_size) return Status(CABBIRD_STATUS_V1_INVALID_ARGUMENT);
    const auto found = g_storage.find(Str(path));
    if (found == g_storage.end()) return Status(CABBIRD_STATUS_V1_NOT_FOUND);
    if (!destination.data) { *inout_size = found->second.size(); return Ok(); }
    if (destination.size < found->second.size()) { *inout_size = found->second.size(); return Status(CABBIRD_STATUS_V1_BUFFER_TOO_SMALL); }
    std::memcpy(destination.data, found->second.data(), found->second.size());
    *inout_size = found->second.size();
    return Ok();
}
static CabbirdStatusV1 CABBIRD_CALL StorageWrite(void*, CabbirdStringViewV1 path, CabbirdByteSpanV1 source) {
    g_storage[Str(path)] = std::string(reinterpret_cast<const char*>(source.data), source.size); return Ok();
}
static CabbirdStatusV1 CABBIRD_CALL StorageRemove(void*, CabbirdStringViewV1 path) { g_storage.erase(Str(path)); return Ok(); }

// ----------------------------------------------------------- scheduler service
static CabbirdStatusV1 CABBIRD_CALL SchedulerSchedule(void*, std::uint32_t, CabbirdTaskCallbackV1, void*, CabbirdGenerationHandleV1* handle) {
    if (handle) *handle = Handle(NextHandle());
    return Ok();
}
static CabbirdStatusV1 CABBIRD_CALL SchedulerCancel(void*, CabbirdGenerationHandleV1) { return Ok(); }

// --------------------------------------------------------- localization service
static CabbirdStatusV1 CABBIRD_CALL Locale(void*, char* destination, std::size_t* inout_size) { return CopyOut("en-US", destination, inout_size); }
static CabbirdStatusV1 CABBIRD_CALL Translate(void*, CabbirdStringViewV1 key, CabbirdStringViewV1 fallback,
    const CabbirdStringViewV1*, std::size_t, char* destination, std::size_t* inout_size) {
    return CopyOut(fallback.data ? Str(fallback) : Str(key), destination, inout_size);
}

// -------------------------------------------------------------- window service
static bool g_window_registered{};
static std::string g_window_title;
static CabbirdStatusV1 CABBIRD_CALL WindowRegister(void*, const CabbirdWindowSpecV1* spec, CabbirdGenerationHandleV1* handle) {
    if (!spec || spec->struct_size < sizeof(CabbirdWindowSpecV1) || !handle || !spec->id.data || !spec->title.data)
        return Status(CABBIRD_STATUS_V1_INVALID_ARGUMENT);
    g_window_registered = true; g_window_title = Str(spec->title);
    *handle = Handle(100);
    return Ok();
}
static CabbirdStatusV1 CABBIRD_CALL WindowRelease(void*, CabbirdGenerationHandleV1 handle) {
    if (handle.id == 100) g_window_registered = false;
    return Ok();
}
static CabbirdStatusV1 CABBIRD_CALL WindowState(void*, CabbirdGenerationHandleV1 handle, CabbirdWindowStateV1* state) {
    if (!state || state->struct_size < sizeof(CabbirdWindowStateV1)) return Status(CABBIRD_STATUS_V1_INVALID_ARGUMENT);
    if (handle.id != 100) return Status(CABBIRD_STATUS_V1_NOT_FOUND);
    state->open = 1; state->width = 460; state->height = 700;
    return Ok();
}
static CabbirdStatusV1 CABBIRD_CALL WindowBegin(void*, CabbirdGenerationHandleV1 handle, std::uint32_t, std::int32_t* visible) {
    if (handle.id != 100) return Status(CABBIRD_STATUS_V1_NOT_FOUND);
    if (visible) *visible = 1;
    return Ok();
}
static CabbirdStatusV1 CABBIRD_CALL WindowEnd(void*, CabbirdGenerationHandleV1) { return Ok(); }

// ---------------------------------------------------------------- input service
static CabbirdStatusV1 CABBIRD_CALL InputSnapshot(void*, CabbirdInputSnapshotV1* snapshot) {
    if (!snapshot || snapshot->struct_size < sizeof(CabbirdInputSnapshotV1)) return Status(CABBIRD_STATUS_V1_INVALID_ARGUMENT);
    snapshot->modifiers = 0; snapshot->sequence = 0; snapshot->capture_flags = 0;
    return Ok();
}
static CabbirdStatusV1 CABBIRD_CALL InputWasPressed(void*, std::uint32_t, std::int32_t* pressed) { if (pressed) *pressed = 0; return Ok(); }
static CabbirdStatusV1 CABBIRD_CALL InputRegisterHotkey(void*, const CabbirdHotkeySpecV1* spec, CabbirdHotkeyCallbackV1, void*, CabbirdGenerationHandleV1* handle) {
    if (!spec || spec->struct_size < sizeof(CabbirdHotkeySpecV1) || !handle) return Status(CABBIRD_STATUS_V1_INVALID_ARGUMENT);
    *handle = Handle(NextHandle());
    return Ok();
}
static CabbirdStatusV1 CABBIRD_CALL InputReleaseHotkey(void*, CabbirdGenerationHandleV1) { return Ok(); }

// --------------------------------------------------------- ui service (stubs)
static void CABBIRD_CALL UiText(void*, CabbirdStringViewV1) {}
static int CABBIRD_CALL UiButton(void*, CabbirdStringViewV1, float, float) { return 0; }
static int CABBIRD_CALL UiCheckbox(void*, CabbirdStringViewV1, int*) { return 0; }
static void CABBIRD_CALL UiSeparator(void*) {}
static int CABBIRD_CALL UiInputU32(void*, CabbirdStringViewV1, std::uint32_t*, std::uint32_t, std::uint32_t) { return 0; }
static int CABBIRD_CALL UiInputText(void*, CabbirdStringViewV1, char*, std::size_t, std::uint32_t) { return 0; }
static int CABBIRD_CALL UiButtonEnabled(void*, CabbirdStringViewV1, float, float, int) { return 0; }
static void CABBIRD_CALL UiSameLine(void*, float, float) {}
static int CABBIRD_CALL UiButtonSelected(void*, CabbirdStringViewV1, float, float, int, int) { return 0; }
static int CABBIRD_CALL UiBeginTabBar(void*, CabbirdStringViewV1, std::uint32_t) { return 1; }
static int CABBIRD_CALL UiBeginTabItem(void*, CabbirdStringViewV1, int*, std::uint32_t, int) { return 1; }
static void CABBIRD_CALL UiEndTabItem(void*) {}
static void CABBIRD_CALL UiEndTabBar(void*) {}
static void CABBIRD_CALL UiOpenPopup(void*, CabbirdStringViewV1) {}
static int CABBIRD_CALL UiBeginPopupModal(void*, CabbirdStringViewV1, int*, std::uint32_t) { return 0; }
static void CABBIRD_CALL UiEndPopup(void*) {}
static void CABBIRD_CALL UiClosePopup(void*) {}
static void CABBIRD_CALL UiSetNextItemWidth(void*, float) {}
static void CABBIRD_CALL UiTextWrapped(void*, CabbirdStringViewV1) {}

// --------------------------------------------------- il2cpp / hooks / lifecycle
static CabbirdStatusV1 CABBIRD_CALL Il2CppWithRuntime(void*, CabbirdIl2CppCallbackV1, void*) { return Status(CABBIRD_STATUS_V1_UNAVAILABLE); }
static CabbirdStatusV1 CABBIRD_CALL Il2CppReleaseHandles(void*, const CabbirdIl2CppGCHandleV1*, std::size_t) { return Ok(); }
static CabbirdStatusV1 CABBIRD_CALL Il2CppWithRuntimeV2(void*, CabbirdIl2CppCallbackV2, void*) { return Status(CABBIRD_STATUS_V1_UNAVAILABLE); }

static CabbirdStatusV1 CABBIRD_CALL HookCreate(void*, const CabbirdUnityMethodHookRequestV1*, CabbirdUnityMethodHookInfoV1*) { return Status(CABBIRD_STATUS_V1_UNAVAILABLE); }
static CabbirdStatusV1 CABBIRD_CALL HookRefresh(void*, CabbirdGenerationHandleV1) { return Status(CABBIRD_STATUS_V1_UNAVAILABLE); }
static CabbirdStatusV1 CABBIRD_CALL HookRelease(void*, CabbirdGenerationHandleV1) { return Ok(); }
static CabbirdStatusV1 CABBIRD_CALL HookBeginCallback(void*, CabbirdGenerationHandleV1, CabbirdGenerationHandleV1* lease) {
    if (lease) *lease = Handle(NextHandle());
    return Ok();
}
static CabbirdStatusV1 CABBIRD_CALL HookEndCallback(void*, CabbirdGenerationHandleV1) { return Ok(); }
static CabbirdStatusV1 CABBIRD_CALL HookWithRuntime(void*, CabbirdGenerationHandleV1, CabbirdIl2CppCallbackV2, void*) { return Status(CABBIRD_STATUS_V1_UNAVAILABLE); }

static bool g_cleanup_registered{};
static CabbirdStatusV1 CABBIRD_CALL LifecycleRegister(void*, CabbirdGameStopCleanupV1 callback, void*, CabbirdGenerationHandleV1* handle) {
    if (!callback || !handle) return Status(CABBIRD_STATUS_V1_INVALID_ARGUMENT);
    g_cleanup_registered = true; *handle = Handle(NextHandle());
    return Ok();
}
static CabbirdStatusV1 CABBIRD_CALL LifecycleUnregister(void*, CabbirdGenerationHandleV1) { g_cleanup_registered = false; return Ok(); }

static bool g_ipc_registered{};
static CabbirdStatusV1 CABBIRD_CALL IpcRegister(void*, const CabbirdIpcEndpointDescriptorV1* descriptor, CabbirdIpcRequestHandlerV1 handler, void*, CabbirdGenerationHandleV1* endpoint) {
    if (!descriptor || !handler || !endpoint) return Status(CABBIRD_STATUS_V1_INVALID_ARGUMENT);
    g_ipc_registered = true; *endpoint = Handle(NextHandle());
    return Ok();
}
static CabbirdStatusV1 CABBIRD_CALL IpcUnregister(void*, CabbirdGenerationHandleV1) { g_ipc_registered = false; return Ok(); }

// ---------------------------------------------------------------- service tables
static CabbirdCoreServiceV1 g_core{};
static CabbirdUiServiceV1 g_ui{};
static CabbirdConfigServiceV1 g_config{};
static CabbirdStorageServiceV1 g_storage_service{};
static CabbirdSchedulerServiceV1 g_scheduler{};
static CabbirdProfileServiceV1 g_profile{};
static CabbirdJsonServiceV1 g_json_service{};
static CabbirdLocalizationServiceV1 g_localization{};
static CabbirdWindowServiceV1 g_window{};
static CabbirdInputServiceV1 g_input{};
static CabbirdIl2CppServiceV2 g_il2cpp{};
static CabbirdUnityMethodHookServiceV1 g_hooks{};
static CabbirdGameLifecycleServiceV1 g_lifecycle{};
static CabbirdIpcServiceV1 g_ipc{};

struct ServiceTable {
    const char* id;
    const void* table;
    std::uint32_t version;
};

static CabbirdStatusV1 CABBIRD_CALL QueryService(void*, CabbirdStringViewV1 service_id, std::uint32_t minimum_version, const void** service) {
    if (!service) return Status(CABBIRD_STATUS_V1_INVALID_ARGUMENT);
    *service = nullptr;
    const ServiceTable tables[] = {
        {CABBIRD_CORE_SERVICE_V1_ID, &g_core, CABBIRD_CORE_SERVICE_V1_VERSION},
        {CABBIRD_UI_SERVICE_V1_ID, &g_ui, CABBIRD_UI_SERVICE_V1_VERSION},
        {CABBIRD_CONFIG_SERVICE_V1_ID, &g_config, CABBIRD_CONFIG_SERVICE_V1_VERSION},
        {CABBIRD_STORAGE_SERVICE_V1_ID, &g_storage_service, CABBIRD_STORAGE_SERVICE_V1_VERSION},
        {CABBIRD_SCHEDULER_SERVICE_V1_ID, &g_scheduler, CABBIRD_SCHEDULER_SERVICE_V1_VERSION},
        {CABBIRD_PROFILE_SERVICE_V1_ID, &g_profile, CABBIRD_PROFILE_SERVICE_V1_VERSION},
        {CABBIRD_JSON_SERVICE_V1_ID, &g_json_service, CABBIRD_JSON_SERVICE_V1_VERSION},
        {CABBIRD_LOCALIZATION_SERVICE_V1_ID, &g_localization, CABBIRD_LOCALIZATION_SERVICE_V1_VERSION},
        {CABBIRD_WINDOW_SERVICE_V1_ID, &g_window, CABBIRD_WINDOW_SERVICE_V1_VERSION},
        {CABBIRD_INPUT_SERVICE_V1_ID, &g_input, CABBIRD_INPUT_SERVICE_V1_VERSION},
        {CABBIRD_IL2CPP_SERVICE_V2_ID, &g_il2cpp, CABBIRD_IL2CPP_SERVICE_V2_VERSION},
        {CABBIRD_UNITY_METHOD_HOOK_SERVICE_V1_ID, &g_hooks, CABBIRD_UNITY_METHOD_HOOK_SERVICE_V1_VERSION},
        {CABBIRD_GAME_LIFECYCLE_SERVICE_V1_ID, &g_lifecycle, CABBIRD_GAME_LIFECYCLE_SERVICE_V1_VERSION},
        {CABBIRD_IPC_SERVICE_V1_ID, &g_ipc, CABBIRD_IPC_SERVICE_V1_VERSION},
    };
    const auto name = Str(service_id);
    for (const auto& table : tables) {
        if (name != table.id) continue;
        if (minimum_version > table.version) return Status(CABBIRD_STATUS_V1_UNAVAILABLE);
        *service = table.table;
        return Ok();
    }
    return Status(CABBIRD_STATUS_V1_UNAVAILABLE);
}

static void InitServices() {
    g_core.struct_size = sizeof(g_core); g_core.service_version = 1; g_core.user = nullptr;
    g_core.log = CoreLog;

    g_ui.struct_size = sizeof(g_ui); g_ui.service_version = 1; g_ui.user = nullptr;
    g_ui.text = UiText; g_ui.button = UiButton; g_ui.checkbox = UiCheckbox; g_ui.separator = UiSeparator;
    g_ui.input_uint32 = UiInputU32; g_ui.input_text = UiInputText; g_ui.button_enabled = UiButtonEnabled;
    g_ui.same_line = UiSameLine; g_ui.button_selected = UiButtonSelected;
    g_ui.begin_tab_bar = UiBeginTabBar; g_ui.begin_tab_item = UiBeginTabItem;
    g_ui.end_tab_item = UiEndTabItem; g_ui.end_tab_bar = UiEndTabBar;
    g_ui.open_popup = UiOpenPopup; g_ui.begin_popup_modal = UiBeginPopupModal;
    g_ui.end_popup = UiEndPopup; g_ui.close_current_popup = UiClosePopup;
    g_ui.set_next_item_width = UiSetNextItemWidth; g_ui.text_wrapped = UiTextWrapped;

    g_config.struct_size = sizeof(g_config); g_config.service_version = 1; g_config.user = nullptr;
    g_config.register_schema = ConfigRegisterSchema; g_config.unregister_schema = ConfigUnregisterSchema;
    g_config.read = ConfigRead; g_config.write_atomic = ConfigWrite;

    g_storage_service.struct_size = sizeof(g_storage_service); g_storage_service.service_version = 1;
    g_storage_service.read = StorageRead; g_storage_service.write_atomic = StorageWrite; g_storage_service.remove = StorageRemove;

    g_scheduler.struct_size = sizeof(g_scheduler); g_scheduler.service_version = 1;
    g_scheduler.schedule = SchedulerSchedule; g_scheduler.cancel = SchedulerCancel;

    g_profile.struct_size = sizeof(g_profile); g_profile.service_version = 1; g_profile.load = ProfileLoad;

    g_json_service.struct_size = sizeof(g_json_service); g_json_service.service_version = 1;
    g_json_service.parse = JsonParse; g_json_service.release = JsonRelease; g_json_service.kind = JsonKind;
    g_json_service.boolean_value = JsonBoolean; g_json_service.number_value = JsonNumber;
    g_json_service.string_value = JsonString; g_json_service.array_size = JsonArraySize;
    g_json_service.array_item = JsonArrayItem; g_json_service.object_size = JsonObjectSize;
    g_json_service.object_key_at = JsonObjectKeyAt; g_json_service.object_find = JsonObjectFind;
    g_json_service.serialize = JsonSerialize;

    g_localization.struct_size = sizeof(g_localization); g_localization.service_version = 1;
    g_localization.locale = Locale; g_localization.translate = Translate;

    g_window.struct_size = sizeof(g_window); g_window.service_version = 1;
    g_window.register_window = WindowRegister; g_window.release_window = WindowRelease;
    g_window.state = WindowState; g_window.begin = WindowBegin; g_window.end = WindowEnd;

    g_input.struct_size = sizeof(g_input); g_input.service_version = 1;
    g_input.snapshot = InputSnapshot; g_input.was_pressed = InputWasPressed;
    g_input.register_hotkey = InputRegisterHotkey; g_input.release_hotkey = InputReleaseHotkey;

    g_il2cpp.struct_size = sizeof(g_il2cpp); g_il2cpp.service_version = CABBIRD_IL2CPP_SERVICE_V2_VERSION;
    g_il2cpp.with_runtime = Il2CppWithRuntime;
    g_il2cpp.release_handles = Il2CppReleaseHandles;
    g_il2cpp.with_runtime_v2 = Il2CppWithRuntimeV2;

    g_hooks.struct_size = sizeof(g_hooks); g_hooks.service_version = CABBIRD_UNITY_METHOD_HOOK_SERVICE_V1_VERSION;
    g_hooks.create = HookCreate; g_hooks.refresh = HookRefresh; g_hooks.release = HookRelease;
    g_hooks.begin_callback = HookBeginCallback; g_hooks.end_callback = HookEndCallback;
    g_hooks.with_runtime = HookWithRuntime;

    g_lifecycle.struct_size = sizeof(g_lifecycle); g_lifecycle.service_version = 1;
    g_lifecycle.register_stop_cleanup = LifecycleRegister;
    g_lifecycle.unregister_stop_cleanup = LifecycleUnregister;

    g_ipc.struct_size = sizeof(g_ipc); g_ipc.service_version = 1;
    g_ipc.register_endpoint = IpcRegister; g_ipc.unregister_endpoint = IpcUnregister;
}

int main(int argc, char** argv) {
    const std::filesystem::path package = argc > 1 ? std::filesystem::path(argv[1]) : std::filesystem::path("dist/AppearanceStudio");
    const auto dll_path = std::filesystem::absolute(package / "plugin.dll");
    g_profile_path = std::filesystem::absolute(package / "profile" / "compatibility.profile.json");

    HMODULE dll = LoadLibraryA(dll_path.string().c_str());
    if (!dll) { std::printf("FAIL: LoadLibrary(%s) error=%lu\n", dll_path.string().c_str(), GetLastError()); return 1; }
    const auto entry = reinterpret_cast<CabbirdPluginEntryV1Fn>(GetProcAddress(dll, CABBIRD_PLUGIN_V1_ENTRY_NAME));
    if (!entry) { std::printf("FAIL: missing export %s\n", CABBIRD_PLUGIN_V1_ENTRY_NAME); return 1; }

    InitServices();
    // A stored v4 document (11 slots, retired trial/tuning features included)
    // must load cleanly and be migrated to the four-slot v5 layout on stop.
    g_config_docs["appearance-settings-v1"] = {4,
        R"({"values":[1,0,1,0,1,80,7,6,1,1,0],"records":"","file":"skins.cfg","presets":[]})"};
    CabbirdHostApiV1 host{};
    host.struct_size = sizeof(host);
    host.api_major = CABBIRD_PLUGIN_API_V1_MAJOR;
    host.api_minor = CABBIRD_PLUGIN_API_V1_MINOR;
    host.host_context = nullptr;
    host.allocator = {sizeof(CabbirdAllocatorV1), 0, nullptr, nullptr, nullptr, nullptr};
    host.query_service = QueryService;

    CabbirdPluginDescriptorV1 descriptor{};
    descriptor.struct_size = sizeof(descriptor);
    descriptor.api_major = CABBIRD_PLUGIN_API_V1_MAJOR;
    descriptor.api_minor = CABBIRD_PLUGIN_API_V1_MINOR;
    CabbirdStatusV1 status = entry(&descriptor);
    std::printf("entry -> %u id=%s version=%s\n", status.code, Str(descriptor.id).c_str(), Str(descriptor.version).c_str());
    CHECK(status.code == CABBIRD_STATUS_V1_OK);
    CHECK(Str(descriptor.id) == "ap.appearance-studio");
    CHECK(descriptor.on_load && descriptor.on_start && descriptor.on_stop && descriptor.on_unload && descriptor.on_update && descriptor.on_draw);

    void* instance = nullptr;
    if (descriptor.on_load) {
        status = descriptor.on_load(&host, &instance);
        std::printf("on_load -> %u\n", status.code);
        CHECK(status.code == CABBIRD_STATUS_V1_OK);
        CHECK(instance != nullptr);
    }
    if (!instance || g_failures) {
        std::printf("host smoke test FAILED at load (%d failures)\n", g_failures);
        return 1;
    }
    CHECK(g_config_schemas.find("appearance-settings-v1") != g_config_schemas.end());
    CHECK(g_config_schemas.find("feature-hotkeys") != g_config_schemas.end());
    CHECK(g_config_schemas["appearance-settings-v1"] == 5);

    status = descriptor.on_start(instance);
    std::printf("on_start -> %u (window=%s title=%s cleanup=%d ipc=%d)\n", status.code,
        g_window_registered ? "yes" : "no", g_window_title.c_str(), g_cleanup_registered ? 1 : 0, g_ipc_registered ? 1 : 0);
    CHECK(status.code == CABBIRD_STATUS_V1_OK);
    CHECK(g_window_registered);
    CHECK(g_window_title == "Appearance Studio");
    CHECK(g_cleanup_registered);
    CHECK(g_ipc_registered);

    descriptor.on_update(instance, 0.016);
    descriptor.on_draw(instance, &g_ui);
    descriptor.on_draw(instance, &g_ui);

    g_config_writes = 0;
    status = descriptor.on_stop(instance, 5000);
    std::printf("on_stop -> %u\n", status.code);
    CHECK(status.code == CABBIRD_STATUS_V1_OK);
    CHECK(!g_window_registered);
    CHECK(!g_cleanup_registered);
    CHECK(!g_ipc_registered);
    {
        const auto migrated = g_config_docs["appearance-settings-v1"];
        CHECK(migrated.version == 5);
        try {
            const auto doc = json::parse(migrated.text);
            CHECK(doc.at("values").size() == 4);
            CHECK(doc.at("values") == json::array({1, 0, 1, 0}));
        } catch (...) { ++g_failures; std::printf("FAIL: migrated config is not valid JSON\n"); }
    }
    descriptor.on_unload(instance);

    for (const auto& line : g_logs) {
        if (line.find("load:") != std::string::npos) { ++g_failures; std::printf("FAIL: load logged an error: %s\n", line.c_str()); }
    }
    FreeLibrary(dll);
    if (g_failures) { std::printf("host smoke test FAILED (%d failures)\n", g_failures); return 1; }
    std::printf("host smoke test passed (load/start/update/draw/stop/unload against v1.6.0-sized services)\n");
    return 0;
}
