#pragma once

#include "pat/engine/events.hpp"
#include "pat/engine/key_binding.hpp"

#include <RmlUi/Core.h>

#include <map>
#include <string_view>

namespace pat::spike {

struct CampaignShortcutResult {
    bool consumed = false;
    bool toggle_pause = false;
};

/// Routes a complete physical press before RmlUi can activate a previously clicked HUD button.
class CampaignShortcuts {
public:
    [[nodiscard]] CampaignShortcutResult handle_event(const engine::Event& event,
                                                      Rml::Context* context,
                                                      std::string_view pause_binding,
                                                      bool blocked) {
        if (const auto* focus = std::get_if<engine::event::FocusChanged>(&event)) {
            focused_ = focus->gained;
            if (!focused_) {
                // The old release must not reach RmlUi even if SDL sends it after focus returns.
                std::erase_if(pressed_, [](const auto& entry) { return entry.second == KeyOwner::Ui; });
                for (auto& [scancode, owner] : pressed_) {
                    (void)scancode;
                    owner = KeyOwner::CancelledGame;
                }
            }
            return {};
        }
        const auto* key = std::get_if<engine::event::Key>(&event);
        if (!key)
            return {};
        const auto pressed = pressed_.find(key->scancode);
        if (pressed != pressed_.end()) {
            const bool fresh_after_focus =
                focused_ && key->down && !key->repeat && pressed->second == KeyOwner::CancelledGame;
            const bool owned = pressed->second != KeyOwner::Ui;
            if (!key->down || fresh_after_focus)
                pressed_.erase(pressed);
            if (!fresh_after_focus)
                return {owned, false};
        }
        if (!key->down)
            return {};

        const bool owned = focused_ && !blocked && key->mods == 0 && !pause_binding.empty() &&
                           engine::key_binding_id(key->scancode) == pause_binding && !ui_owns_keys(context);
        pressed_.emplace(key->scancode, owned ? KeyOwner::Game : KeyOwner::Ui);
        return {owned, owned && !key->repeat};
    }

private:
    static bool ui_owns_keys(Rml::Context* context) {
        if (!context)
            return false;
        for (int i = 0; i < context->GetNumDocuments(); ++i) {
            const auto* document = context->GetDocument(i);
            if (document->IsVisible() && document->IsModal())
                return true;
        }
        for (auto* element = context->GetFocusElement(); element; element = element->GetParentNode()) {
            const auto& tag = element->GetTagName();
            if (tag == "input" || tag == "textarea" || tag == "select" ||
                element->HasAttribute("contenteditable"))
                return true;
        }
        return false;
    }

    // Preserve the initial owner through repeats, focus changes in RmlUi and opening/closing sheets.
    enum class KeyOwner { Ui, Game, CancelledGame };
    std::map<int, KeyOwner> pressed_;
    bool focused_ = true;
};

}  // namespace pat::spike
