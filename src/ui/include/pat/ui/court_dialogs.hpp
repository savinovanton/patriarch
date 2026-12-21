#pragma once

#include "pat/core/result.hpp"
#include "pat/engine/ui.hpp"
#include "pat/loc/localizer.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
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

struct PetitionStepView {
    std::int32_t influence_x100 = 0;
    std::int32_t weight_bonus = 0;        ///< Utility points supplied by the petition preview.
    std::int32_t balance_after_x100 = 0;  ///< Balance after this option is filed, when available.
    std::int32_t shortfall_x100 = 0;
    bool available = true;
    std::string denial;  ///< Optional localized refusal supplied by the host.
};

/// Authoritative payment options for one immutable petition preview. Influence is always in hundredths.
struct PetitionReview {
    std::int32_t per_weight_x100 = 0;
    std::int32_t max_spend_x100 = 0;
    std::vector<PetitionStepView> steps;
    std::size_t selected = 0;  ///< The draft's current option index.
};

/// The two small court windows of the mockup (UI-D16): the gift to the sovereign with its "sent" answer, and
/// the influence of a petition. Modal, one at a time, over the dimmed map; Esc and the cross close them.
///
/// A read-only view. Choosing petition backing updates a draft through the host.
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
    /// Also refreshes a visible petition without choosing an option or notifying the host.
    void show_petition(const PetitionReview& review);
    void close();
    [[nodiscard]] Mode mode() const;
    [[nodiscard]] bool visible() const;

    /// "Send the gift": gets the amount in roubles. The window stays open until the host answers with
    /// show_gift_sent() or close().
    void set_gift_handler(std::function<void(std::int64_t rubles)> handler);
    /// A valid draft choice in hundredths of influence. The host revalidates it when filing the petition.
    void set_petition_handler(std::function<void(std::int32_t influence_x100)> handler);
    /// Called after the window was closed by the player (cross, Esc, "Ко двору").
    void set_closed_handler(std::function<void()> handler);

    /// Gift: moves the amount by `delta` steps (clamped).
    void step_gift(int delta);
    [[nodiscard]] std::size_t gift_selected() const;
    /// Gift: presses "send" as a click does; false when the window is not the gift one or the step is not
    /// affordable.
    bool send_gift();
    /// Petition: chooses the step `index`. An unavailable step shows its refusal and keeps the draft choice.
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
