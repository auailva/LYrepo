#pragma once

#include "combined_components.hpp"

// Native appearance components retain their independent descriptors and config domains.
// The composition root may call these only after their sources are linked into one DLL.
extern "C" CabbirdStatusV1 CABBIRD_CALL DormOutfitComponentEntry(CabbirdPluginDescriptorV1* descriptor);
extern "C" CabbirdStatusV1 CABBIRD_CALL ModelSwapComponentEntry(CabbirdPluginDescriptorV1* descriptor);
extern "C" CabbirdStatusV1 CABBIRD_CALL PartsHideComponentEntry(CabbirdPluginDescriptorV1* descriptor) noexcept;
CabbirdStatusV1 DormOutfitComponentLoad(const CabbirdHostApiV1*,void**,AppearanceNavigation&) noexcept;
CabbirdStatusV1 ModelSwapComponentLoad(const CabbirdHostApiV1*,void**,AppearanceNavigation&) noexcept;
CabbirdStatusV1 PartsHideComponentLoad(const CabbirdHostApiV1*,void**,AppearanceNavigation&) noexcept;
