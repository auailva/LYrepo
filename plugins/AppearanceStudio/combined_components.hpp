#pragma once
#include "cabbird/sdk/plugin.h"
#include "cabbird/sdk/services/il2cpp.h"
#include "cabbird/sdk/services/ui_resources.h"
#include "cabbird/sdk/localization.hpp"
#include <array>
#include <atomic>
#include <cstdint>
#include <optional>
#include <string>

// Private to the five native components. Each keeps its own registered window
// (including its saved geometry); only the combined entry supplies navigation.
enum class AppearancePage : std::size_t { Main, Special, Dorm, Model, Parts, Count };
struct AppearanceNavigation {
    static constexpr auto count = static_cast<std::size_t>(AppearancePage::Count);
    explicit AppearanceNavigation(const CabbirdHostApiV1* host) : text(host) {}
    cabbird::sdk::Localizer text;
    const CabbirdWindowServiceV1* windows{};
    std::array<CabbirdGenerationHandleV1, count> handles{};
    std::array<std::string, count> links{};
    std::size_t current{}, requested{}; // Render domain after startup
    bool revoked{}; // Lifecycle only: activation rollback already drained and revoked the scope

    CabbirdStatusV1 Restore();
    bool Header(const CabbirdUiServiceV1* ui);
    bool BeginDraw();
    void EndDraw();
};

struct AppearancePanel {
    explicit AppearancePanel(const CabbirdHostApiV1* host, AppearanceNavigation* shared = nullptr)
        : navigation(shared), text(shared ? shared->text : owned.emplace(host)) {}
    AppearanceNavigation* const navigation;
    std::optional<cabbird::sdk::Localizer> owned;
    cabbird::sdk::Localizer& text;
    const CabbirdWindowServiceV1* windows{};
    CabbirdGenerationHandleV1 window{};
    std::atomic_bool running{};

#ifdef CABBIRD_COMBINED_APPEARANCE
    CabbirdStatusV1 RegisterWindow(AppearancePage page, CabbirdWindowSpecV1 spec);
#else
    CabbirdStatusV1 RegisterWindow(AppearancePage, const CabbirdWindowSpecV1& spec) {
        return windows->register_window(windows->user, &spec, &window);
    }
#endif
    bool DrawNavigation([[maybe_unused]] const CabbirdUiServiceV1* ui) const {
#ifdef CABBIRD_COMBINED_APPEARANCE
        if (navigation) return navigation->Header(ui);
#endif
        return true;
    }
    bool BeginStop() {
        running.store(false, std::memory_order_release);
        // On rollback even the config registrations are gone. Only local
        // teardown remains; Unload destroys the component after all stops.
        return !navigation || !navigation->revoked;
    }
};

using AppearanceOwnershipQuery = std::optional<bool> (*)(void*, const CabbirdIl2CppApiV2&, std::uint32_t);
CabbirdStatusV1 CABBIRD_CALL AppearanceComponentEntry(CabbirdPluginDescriptorV1*);
CabbirdStatusV1 CABBIRD_CALL SpecialDormComponentEntry(CabbirdPluginDescriptorV1*) noexcept;
std::optional<bool> AppearanceAuthenticOwnership(void*, const CabbirdIl2CppApiV2&, std::uint32_t);
void SpecialDormBindOwnership(void*, void*, AppearanceOwnershipQuery);
CabbirdStatusV1 AppearanceComponentLoad(const CabbirdHostApiV1*,void**,AppearanceNavigation&) noexcept;
CabbirdStatusV1 SpecialDormComponentLoad(const CabbirdHostApiV1*,void**,AppearanceNavigation&) noexcept;
bool QueueAppearanceMigration(void* context);
bool QueueSpecialDormMigration(void* context);
