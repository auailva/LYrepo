#pragma once
#include "cabbird/sdk/cpp.hpp"
#include "cabbird/sdk/services/ui.h"
#include <cstddef>
#include <string>
#include <string_view>

namespace cabbird::plugins::appearance_ui {
inline void Wrapped(const CabbirdUiServiceV1* ui, CabbirdStringViewV1 value) {
    const bool supported = ui->struct_size >= offsetof(CabbirdUiServiceV1, text_wrapped)
        + sizeof(ui->text_wrapped) && ui->text_wrapped;
    (supported ? ui->text_wrapped : ui->text)(ui->user, value);
}

// Keep the translated caption outside the input. A hidden stable ID leaves
// the full line for the value even with long labels or a large UI font.
inline std::string Field(const CabbirdUiServiceV1* ui, std::string_view caption, const char* id) {
    if (ui->struct_size < offsetof(CabbirdUiServiceV1, set_next_item_width)
            + sizeof(ui->set_next_item_width) || !ui->set_next_item_width)
        return std::string(caption);
    Wrapped(ui, sdk::StringView(caption));
    ui->set_next_item_width(ui->user, -1.f);
    return id;
}
}
