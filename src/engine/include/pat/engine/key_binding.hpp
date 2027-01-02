#pragma once

#include <RmlUi/Core/Input.h>

#include <string>

namespace pat::engine {

/// The id of a key for the key bindings; empty for a key that cannot be bound.
inline std::string key_binding_id(Rml::Input::KeyIdentifier key) {
    using K = Rml::Input::KeyIdentifier;
    const int k = static_cast<int>(key);
    if (k >= static_cast<int>(K::KI_A) && k <= static_cast<int>(K::KI_Z)) {
        return std::string(1, static_cast<char>('a' + (k - static_cast<int>(K::KI_A))));
    }
    if (k >= static_cast<int>(K::KI_0) && k <= static_cast<int>(K::KI_9)) {
        return std::string(1, static_cast<char>('0' + (k - static_cast<int>(K::KI_0))));
    }
    if (k >= static_cast<int>(K::KI_F1) && k <= static_cast<int>(K::KI_F12)) {
        return "f" + std::to_string(k - static_cast<int>(K::KI_F1) + 1);
    }
    switch (key) {
        case K::KI_SPACE:
            return "space";
        case K::KI_LEFT:
            return "left";
        case K::KI_RIGHT:
            return "right";
        case K::KI_UP:
            return "up";
        case K::KI_DOWN:
            return "down";
        case K::KI_HOME:
            return "home";
        case K::KI_END:
            return "end";
        case K::KI_PRIOR:
            return "pageup";
        case K::KI_NEXT:
            return "pagedown";
        case K::KI_INSERT:
            return "insert";
        case K::KI_DELETE:
            return "delete";
        case K::KI_BACK:
            return "backspace";
        default:
            return {};
    }
}

/// Uses the same physical-key translation as UiContext::handle_event().
[[nodiscard]] std::string key_binding_id(int scancode);

}  // namespace pat::engine
