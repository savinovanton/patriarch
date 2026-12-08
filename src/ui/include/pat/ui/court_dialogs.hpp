#pragma once

#include "pat/core/result.hpp"
#include "pat/engine/ui.hpp"
#include "pat/loc/localizer.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <vector>

namespace Rml {
class ElementDocument;
}

namespace pat::ui {

/// One amount step of the gift to the sovereign. The numbers come ready from the bridge (the rules of E10 and
/// the favor table give them); the window only shows them.
struct GiftStepView {
    std::int64_t rubles = 0;                 ///< the gift: 100, 500, 1000, 1500
    std::int32_t favor_x100 = 0;             ///< the favor it brings, in hundredths (25 = "+0.25")
    std::int64_t treasury_after_rubles = 0;  ///< the treasury once the gift is paid
    bool affordable = true;                  ///< false: the treasury cannot pay it, the send button is off
};

/// What the "Gift to the sovereign" window shows (boards "Двор / Подарок государю · 100/500/1000/1500 ₽").
struct GiftSnapshot {
    std::vector<GiftStepView> steps;  ///< ascending; the minus and plus buttons walk along them
    std::size_t selected = 0;
};

/// What the petition ("Khlopoty", influence spent on a petition) window shows (boards "Челобитная / Хлопоты
/// · 0/2/4/30"): the amount of influence put behind the petition and the weight it adds.
struct PetitionSnapshot {
    std::int32_t influence = 0;                    ///< the house's influence now
    std::int32_t per_weight = 2;                   ///< influence per +1 to the weight of the petition
    std::int32_t max_spend = 30;                   ///< the largest amount that counts
    std::vector<std::int32_t> steps{0, 2, 4, 30};  ///< the buttons of the board
    std::size_t selected = 0;
};

/// The two small court windows of the mockup (UI-D16): the gift to the sovereign with its "sent" answer, and
/// the influence of a petition. Modal, one at a time, over the dimmed map; Esc and the cross close them.
///
/// A read-only view of snapshots: the window changes nothing in the world. The host turns the handlers into
/// commands (E10 has no gift or petition command yet, see the follow-up issue of UI-D16).
///
/// Input: minus/plus (or Left/Right) walk along the gift steps, Enter on the focused button presses it; in
/// the petition the buttons choose the amount (Left/Right move, a click or Enter chooses).
class CourtDialogs {
public:
    enum class Mode { None, Gift, GiftSent, Petition };

    /// Creates the data model and loads `document`; `loc` supplies every text and must outlive the window.
    /// The window starts hidden. Destroy before the UiContext.
    [[nodiscard]] static core::Result<std::unique_ptr<CourtDialogs>>
    create(engine::UiContext& ui, const std::filesystem::path& document, const loc::Localizer& loc);
    ~CourtDialogs();
    CourtDialogs(const CourtDialogs&) = delete;
    CourtDialogs& operator=(const CourtDialogs&) = delete;

    void show_gift(const GiftSnapshot& snapshot);
    /// The answer after the gift was sent ("Подарок отправлен"); the host calls it when the command
    /// succeeded.
    void show_gift_sent();
    void show_petition(const PetitionSnapshot& snapshot);
    void close();
    [[nodiscard]] Mode mode() const;
    [[nodiscard]] bool visible() const;

    /// "Send the gift": gets the amount in roubles. The window stays open until the host answers with
    /// show_gift_sent() or close().
    void set_gift_handler(std::function<void(std::int64_t rubles)> handler);
    /// The amount of influence the player chose in the petition (called on each choice).
    void set_petition_handler(std::function<void(std::int32_t influence)> handler);
    /// Called after the window was closed by the player (cross, Esc, "Ко двору").
    void set_closed_handler(std::function<void()> handler);

    /// Gift: moves the amount by `delta` steps (clamped).
    void step_gift(int delta);
    [[nodiscard]] std::size_t gift_selected() const;
    /// Gift: presses "send" as a click does; false when the window is not the gift one or the step is not
    /// affordable.
    bool send_gift();
    /// Petition: chooses the step `index`; false when out of range.
    bool choose_petition(std::size_t index);
    [[nodiscard]] std::size_t petition_selected() const;

    /// Re-reads the captions from the Localizer (after a language change).
    void relocalize();

    [[nodiscard]] Rml::ElementDocument* document() const;

private:
    struct Impl;
    explicit CourtDialogs(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

}  // namespace pat::ui
