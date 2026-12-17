#include "teaser_scene.hpp"

#include "pat/core/log.hpp"
#include "pat/engine/events.hpp"

#include <RmlUi/Core.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>

namespace pat::spike {

namespace {

using content::UiPointerState;
using content::UiTargetState;

bool parse_pair(std::string_view text, float& x, float& y) {
    const std::size_t comma = text.find(',');
    if (comma == std::string_view::npos) {
        return false;
    }
    const auto number = [](std::string_view part, float& out) {
        double v = 0.0;
        const auto [ptr, ec] = std::from_chars(part.data(), part.data() + part.size(), v);
        out = static_cast<float>(v);
        return ec == std::errc{} && ptr == part.data() + part.size();
    };
    return number(text.substr(0, comma), x) && number(text.substr(comma + 1), y);
}

std::string number_text(float v) {
    return std::format("{:.4f}", static_cast<double>(v));
}

Rml::Element* part_of(Rml::ElementDocument* doc, std::string_view part) {
    if (doc == nullptr) {
        return nullptr;
    }
    if (part.empty()) {
        return doc;
    }
    return doc->QuerySelector(std::string(part));
}

}  // namespace

namespace {

std::u32string decode_utf8(std::string_view text) {
    std::u32string out;
    for (std::size_t i = 0; i < text.size();) {
        const auto b = static_cast<unsigned char>(text[i]);
        const std::size_t len = b < 0x80 ? 1 : b < 0xE0 ? 2 : b < 0xF0 ? 3 : 4;
        char32_t cp = len == 1 ? b : b & (0xFFu >> (len + 1));
        for (std::size_t k = 1; k < len && i + k < text.size(); ++k) {
            cp = (cp << 6) | (static_cast<unsigned char>(text[i + k]) & 0x3Fu);
        }
        out.push_back(cp);
        i += len;
    }
    return out;
}

}  // namespace

std::string teaser_latin(std::string_view russian) {
    static constexpr const char* kLetters[] = {
        "a", "b", "v", "g", "d", "e", "zh", "z", "i", "y", "k", "l", "m", "n", "o", "p",
        "r", "s", "t", "u", "f", "kh", "ts", "ch", "sh", "shch", "", "y", "", "e", "yu", "ya"};
    const std::u32string text = decode_utf8(russian);
    const auto is_vowel = [](char32_t c) {
        return c == U'а' || c == U'е' || c == U'ё' || c == U'и' || c == U'о' || c == U'у' || c == U'ы' ||
               c == U'э' || c == U'ю' || c == U'я' || c == U'ъ' || c == U'ь' || c == U'й';
    };
    std::string out;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char32_t raw = text[i];
        const bool upper = raw >= U'А' && raw <= U'Я';
        const char32_t c = upper ? raw + 32 : raw;
        std::string piece;
        if (c == U'ё') {
            piece = "yo";
        } else if (c >= U'а' && c <= U'я') {
            piece = kLetters[c - U'а'];
            if (c == U'е' && (i == 0 || is_vowel(text[i - 1]) || text[i - 1] == U' ' || text[i - 1] == U'-')) {
                piece = "ye";
            }
            // "-ий", "-ый" at the end of a word read "-y" ("Залесский" -> "Zalessky").
            if ((c == U'и' || c == U'ы') && i + 1 < text.size() && text[i + 1] == U'й' &&
                (i + 2 == text.size() || text[i + 2] == U' ' || text[i + 2] == U'-')) {
                ++i;
                piece = "y";
            }
        } else if (raw < 0x80) {
            piece.assign(1, static_cast<char>(raw));
        } else {
            piece = "?";
        }
        if (upper && !piece.empty()) {
            piece[0] = static_cast<char>(piece[0] - 32);
        }
        out += piece;
    }
    return out;
}

std::string teaser_latin_house(std::string_view russian) {
    // A trailing number of a repeated name ("Стрешневы 2") stays as it is.
    std::string head(russian);
    std::string tail;
    const std::size_t space = head.rfind(' ');
    if (space != std::string::npos) {
        tail = head.substr(space);
        head.resize(space);
    }
    const auto ends_with = [&](std::string_view suffix) {
        return head.size() >= suffix.size() && head.compare(head.size() - suffix.size(), suffix.size(), suffix) == 0;
    };
    if (ends_with("ие") || ends_with("их")) {
        head.replace(head.size() - 4, 4, "ой");
        return teaser_latin(head) + tail;
    }
    if (ends_with("ых")) {
        head.resize(head.size() - 4);
    } else if (ends_with("ы")) {
        head.resize(head.size() - 2);
    }
    return teaser_latin(head) + tail;
}

ui::CharacterSnapshot make_teaser_character(const loc::Localizer& loc) {
    ui::CharacterSnapshot c = ui::make_test_character(loc, 7);
    c.given_name = loc.format("teaser.char.given");
    c.patronymic = loc.format("teaser.char.patronymic");
    c.surname = loc.format("teaser.char.surname");
    c.role = "ui.character.role.stolnik";
    c.health = "ui.health.strong";
    c.age = 22;
    c.traits = {loc.format("teaser.char.trait.cautious"), loc.format("teaser.char.trait.learned")};
    // The family cards and the dynasty line exist since the boards 10-13 of the window (UI-D13c, #888): a generic
    // lambda leaves them out when the snapshot still has the older lines.
    [&](auto& snapshot) {
        if constexpr (requires { snapshot.dynasty_name; }) {
            snapshot.dynasty_name = loc.format("teaser.char.dynasty");
        }
        if constexpr (requires { snapshot.family.front().kinship; }) {
            static constexpr const char* kKin[] = {"father", "mother", "brother", "sister"};
            const std::size_t cards = std::min<std::size_t>(snapshot.family.size(), std::size(kKin));
            snapshot.family.resize(cards);
            for (std::size_t i = 0; i < cards; ++i) {
                auto& card = snapshot.family[i];
                card.name = loc.format(std::format("teaser.char.kin.{}.name", kKin[i]));
                card.kinship = loc.format(std::format("teaser.char.kin.{}.kin", kKin[i]));
                card.opinion = 62 - static_cast<int>(i) * 11;
                card.opinion_key = i < 2 ? "ui.character.opinion.favourable" : "ui.character.opinion.good";
            }
        }
    }(c);
    return c;
}

namespace {

// Fictional public offers and standings, confined to the capture host.
ui::DiplomacySnapshot power_treaties(const loc::Localizer& loc) {
    ui::DiplomacySnapshot s;
    s.revision = 1;
    s.subtitle = loc.format("teaser.power.house");
    s.inbox_subtitle = s.subtitle;
    const auto add = [&](std::string id, ui::HouseRelation relation, int opinion, int trust) {
        ui::DiplomacyHouse h;
        h.id = id;
        h.name = loc.format("teaser.power." + id);
        h.status = loc.format("teaser.power." + id + ".status");
        h.relation = relation;
        h.opinion = opinion;
        h.trust = trust;
        s.houses.push_back(std::move(h));
    };
    add("repnin", ui::HouseRelation::Friendly, 46, 68);
    add("dolgorukov", ui::HouseRelation::Neutral, 12, 41);
    add("sheremetev", ui::HouseRelation::Hostile, -54, 15);
    ui::IncomingOffer offer;
    offer.id = "power_alliance";
    offer.house = s.houses.front().id;
    offer.name = s.houses.front().name;
    offer.summary = loc.format("teaser.power.summary");
    offer.title = loc.format("teaser.power.title");
    offer.terms = loc.format("teaser.power.terms");
    offer.deadline = loc.format("teaser.power.deadline");
    s.inbox.push_back(std::move(offer));
    return s;
}

}  // namespace

void TeaserDirector::add_politics(const content::UiScript& script,
                                  const std::filesystem::path& dir,
                                  const loc::Localizer& loc) {
    for (const auto& name : script.windows()) {
        if (name == "diplomacy" && !diplomacy_) {
            auto result = ui::DiplomacyWindow::create(ui_, dir / "diplomacy_window.rml", loc);
            if (!result) {
                PAT_LOG_WARN("teaser", "diplomacy: {}", result.error().message);
                continue;
            }
            diplomacy_ = std::move(result).value();
            diplomacy_->set_handler([this, &loc](const ui::DiplomacyRequest& request) {
                ui::DiplomacyReceipt receipt;
                receipt.subtitle = loc.format("teaser.power.house");
                receipt.title = loc.format("teaser.power.title");
                receipt.detail = loc.format("teaser.power.reply");
                diplomacy_->accept(request, receipt);
            });
            add_window(name,
                       {[this] { return diplomacy_->document(); },
                        [this, &loc](bool open, const std::string&) {
                            if (open) {
                                diplomacy_->show(power_treaties(loc));
                            } else {
                                diplomacy_->close();
                            }
                        }});
        } else if (name == "feud" && !feud_) {
            auto result = ui::FeudWindow::create(ui_, dir / "feud_window.rml", loc);
            if (!result) {
                PAT_LOG_WARN("teaser", "feud: {}", result.error().message);
                continue;
            }
            feud_ = std::move(result).value();
            feud_->set_choice_handler(
                [this](const std::string& id, ui::FeudChoice choice) { feud_->resolve(id, choice, true); });
            add_window(name,
                       {[this] { return feud_->document(); },
                        [this, &loc](bool open, const std::string&) {
                            if (!open) {
                                feud_->close();
                                return;
                            }
                            ui::FeudEventView event;
                            event.id = "power_brothers";
                            event.level = ui::RelationLevel::Feud;
                            event.house = loc.format("teaser.power.house");
                            event.narrative = loc.format("teaser.power.narrative");
                            event.reasons = loc.format("teaser.power.reasons");
                            feud_->show_event(event);
                        }});
        }
    }
}

TeaserDirector::TeaserDirector(engine::UiContext& ui, const std::filesystem::path& cursor_document) : ui_(ui) {
    cursor_ = ui_.load_document(cursor_document);
    if (cursor_ == nullptr) {
        PAT_LOG_WARN("teaser", "cursor document '{}' did not load: the cursor is not drawn", cursor_document.string());
    } else {
        cursor_->SetProperty("opacity", "0");
    }
}

void TeaserDirector::add_window(std::string name, WindowHooks hooks) {
    windows_[std::move(name)] = std::move(hooks);
}

std::vector<std::string> TeaserDirector::begin(const content::UiScript& script) {
    script_ = script;
    opened_.clear();
    cursor_pos_.reset();
    button_down_ = false;
    last_counts_.clear();
    last_date_.reset();
    last_selection_.reset();
    // Every window the game has starts closed: the script opens what the scene shows.
    for (auto& [name, hooks] : windows_) {
        if (hooks.set_open) {
            hooks.set_open(false, {});
        }
        if (Rml::ElementDocument* doc = hooks.document ? hooks.document() : nullptr) {
            doc->RemoveProperty("opacity");
            doc->RemoveProperty("transform");
        }
    }
    std::vector<std::string> missing;
    for (const std::string& name : script_.windows()) {
        if (!windows_.contains(name)) {
            missing.push_back(name);
        }
    }
    return missing;
}

std::optional<std::pair<float, float>> TeaserDirector::resolve(std::string_view target) const {
    float x = 0.0f;
    float y = 0.0f;
    if (parse_pair(target, x, y)) {
        return std::make_pair(x, y);
    }
    const std::size_t colon = target.find(':');
    if (colon == std::string_view::npos) {
        return std::nullopt;
    }
    const auto window = windows_.find(std::string(target.substr(0, colon)));
    if (window == windows_.end() || !window->second.document) {
        return std::nullopt;
    }
    Rml::Element* element = part_of(window->second.document(), target.substr(colon + 1));
    if (element == nullptr) {
        return std::nullopt;
    }
    // The middle of the element; a little right of centre looks like a hand that aims at a button's text.
    return std::make_pair(element->GetAbsoluteLeft() + element->GetOffsetWidth() * 0.5f,
                          element->GetAbsoluteTop() + element->GetOffsetHeight() * 0.5f);
}

void TeaserDirector::apply_target(const std::string& key, const UiTargetState& state) {
    const auto window = windows_.find(std::string(content::ui_target_window(key)));
    if (window == windows_.end() || !window->second.document) {
        return;
    }
    Rml::Element* element = part_of(window->second.document(), content::ui_target_part(key));
    if (element == nullptr) {
        return;
    }
    const float opacity = state.visible ? state.opacity : 0.0f;
    if (opacity >= 0.9995f) {
        element->RemoveProperty("opacity");
    } else {
        element->SetProperty("opacity", number_text(opacity));
    }
    if (state.dx == 0.0f && state.dy == 0.0f) {
        element->RemoveProperty("transform");
    } else {
        element->SetProperty("transform", std::format("translate({}dp, {}dp)", number_text(state.dx), number_text(state.dy)));
    }
}

void TeaserDirector::apply_pointer(const UiPointerState& pointer) {
    if (cursor_ == nullptr) {
        return;
    }
    if (!pointer.shown) {
        cursor_->SetProperty("opacity", "0");
        return;
    }
    const auto from = resolve(pointer.from);
    const auto to = resolve(pointer.to);
    std::optional<std::pair<float, float>> position;
    if (from && to) {
        position = content::ui_pointer_arc(*from, *to, pointer.u);
    } else if (to) {
        position = to;
    } else {
        position = cursor_pos_;
    }
    if (position) {
        if (!cursor_pos_ || *cursor_pos_ != *position) {
            const float dx = cursor_pos_ ? position->first - cursor_pos_->first : 0.0f;
            const float dy = cursor_pos_ ? position->second - cursor_pos_->second : 0.0f;
            // The same event a player's mouse gives: the real windows show their hover.
            if (pointer.opacity > 0.0f) {
                ui_.handle_event(engine::event::MouseMove{position->first, position->second, dx, dy});
            }
            cursor_pos_ = position;
        }
        Rml::Element* cursor = cursor_->GetElementById("cursor");
        if (cursor != nullptr) {
            cursor->SetProperty("left", std::format("{}px", number_text(position->first)));
            cursor->SetProperty("top", std::format("{}px", number_text(position->second)));
            cursor->SetClass("down", pointer.down);
        }
    }
    if (pointer.down != button_down_ && cursor_pos_) {
        ui_.handle_event(engine::event::MouseButton{1, pointer.down, 1, cursor_pos_->first, cursor_pos_->second});
        button_down_ = pointer.down;
    }
    cursor_->SetProperty("opacity", number_text(pointer.opacity));
}

void TeaserDirector::apply(double seconds) {
    const content::UiSceneState state = script_.sample(seconds);

    // The windows open and close as wholes; their targets (the window or its parts) animate.
    std::map<std::string, Open> wanted;
    for (const auto& [key, target] : state.targets) {
        Open& want = wanted[std::string(content::ui_target_window(key))];
        if (target.visible) {
            want.open = true;
            if (content::ui_target_part(key).empty() || want.variant.empty()) {
                want.variant = target.variant;
            }
        }
    }
    for (const auto& [name, want] : wanted) {
        Open& have = opened_[name];
        // A window that is fading out keeps what it shows: only a variant that a cue names changes the content.
        const bool variant_changed = want.open && !want.variant.empty() && want.variant != have.variant;
        if (want.open != have.open || variant_changed) {
            const auto window = windows_.find(name);
            if (window != windows_.end() && window->second.set_open) {
                window->second.set_open(want.open, want.variant);
            }
            have.open = want.open;
            if (want.open && !want.variant.empty()) {
                have.variant = want.variant;
            } else if (!want.open) {
                have.variant.clear();
            }
        }
    }
    for (const auto& [key, target] : state.targets) {
        apply_target(key, target);
    }

    if (scene_hooks_.count) {
        for (const auto& [resource, value] : state.counts) {
            const auto it = last_counts_.find(resource);
            if (it == last_counts_.end() || it->second != value) {
                last_counts_[resource] = value;
                scene_hooks_.count(resource, value);
            }
        }
    }
    if (scene_hooks_.date && state.date && state.date != last_date_) {
        last_date_ = state.date;
        scene_hooks_.date(state.date->first, state.date->second);
    }
    if (scene_hooks_.select && state.selection) {
        const std::pair<std::int32_t, std::string> now{*state.selection, state.selection_key};
        if (now != last_selection_) {
            last_selection_ = now;
            scene_hooks_.select(now.first, now.second);
        }
    }

    apply_pointer(state.pointer);
    if (cursor_ != nullptr) {
        cursor_->PullToFront();
    }
}

void TeaserDirector::finish() {
    for (auto& [name, have] : opened_) {
        if (have.open) {
            const auto window = windows_.find(name);
            if (window != windows_.end() && window->second.set_open) {
                window->second.set_open(false, {});
            }
            have.open = false;
        }
    }
    if (cursor_ != nullptr) {
        cursor_->SetProperty("opacity", "0");
    }
}

}  // namespace pat::spike
