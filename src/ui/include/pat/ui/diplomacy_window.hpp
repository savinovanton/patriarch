#pragma once

#include "pat/core/result.hpp"
#include "pat/engine/ui.hpp"
#include "pat/loc/localizer.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace Rml {
class ElementDocument;
}
namespace pat::ui {

enum class HouseRelation { Neutral, Friendly, Hostile };
enum class OfferKind { Alliance, Pledge, Counter, Marriage };
enum class DiplomacyAction { Alliance, Pledge, Claim, Gift, Accept, Refuse, Counter };

struct DiplomacyFactor {
    std::string label;
    std::string value;
};
struct DiplomacyBreakdown {
    std::string title;
    std::vector<DiplomacyFactor> factors;
    std::string note;
};

/// The bridge provides localized, public terms only. Never expose private AI scores.
struct TreatyPreview {
    std::string terms;
    std::string forecast;
    std::string disabled_reason;
    std::string summary;
    std::string visible_score;
    std::optional<DiplomacyBreakdown> explanation;
};
struct GiftDetails {
    std::string amount;
    std::string treasury;
    std::string effect;
    std::string cooldown;
};
struct DiplomacyHouse {
    std::string id;
    std::string name;
    std::string sort_key;  ///< Localized collation key.
    HouseRelation relation = HouseRelation::Neutral;
    int opinion = 0;
    int trust = 0;
    std::string status;
    DiplomacyBreakdown breakdown;
    std::string treaty_subtitle;
    TreatyPreview alliance;
    TreatyPreview pledge;
    TreatyPreview claim;
    std::string marriage_terms;
    GiftDetails gift;
    std::string gift_disabled_reason;
};
struct IncomingOffer {
    std::string id;
    std::string house;
    std::string name;
    OfferKind kind = OfferKind::Alliance;
    std::string summary;
    std::string title;
    std::string terms;
    std::string deadline;
    std::string counter_label;  ///< Empty if no counter is available.
    std::string disabled_reason;
    std::string accept_disabled_reason{};
    std::string refuse_disabled_reason{};
    std::string command_terms{};  ///< Opaque identifier of the exact simulation terms shown.
    bool operator==(const IncomingOffer&) const = default;
};
struct DiplomacySnapshot {
    std::uint64_t revision = 0;
    std::string subtitle;
    std::string inbox_subtitle;
    std::string proposal_note;
    std::vector<DiplomacyHouse> houses;
    std::vector<IncomingOffer> inbox;
};

/// Stable ids and revision identify the exact terms shown, including amounts and durations.
struct DiplomacyRequest {
    std::uint64_t serial = 0;
    std::uint64_t revision = 0;
    DiplomacyAction action = DiplomacyAction::Alliance;
    std::string house;
    std::string offer;
    bool operator==(const DiplomacyRequest&) const = default;
};
struct DiplomacyReceipt {
    std::string subtitle;
    std::string title;
    std::string detail;
    GiftDetails gift;  ///< Actual transaction, never inferred from the preview.
};

class DiplomacyWindow {
public:
    using Handler = std::function<void(DiplomacyRequest)>;
    /// Called only when the player dismisses a focused marriage offer or its receipt.
    using Closed = std::function<void(bool completed)>;
    [[nodiscard]] static core::Result<std::unique_ptr<DiplomacyWindow>>
    create(engine::UiContext& ui, const std::filesystem::path& document, const loc::Localizer& loc);
    ~DiplomacyWindow();
    void set_handler(Handler handler);
    void set_closed_handler(Closed closed);
    /// Show one marriage offer from the family's agenda. There is no directory to return to.
    [[nodiscard]] bool show_marriage_offer(const DiplomacySnapshot& snapshot,
                                           const std::string& message = {});
    /// Change revision on any change to visible data, eligibility or command terms.
    void show(const DiplomacySnapshot& snapshot);
    void close();
    bool accept(const DiplomacyRequest& request, const DiplomacyReceipt& receipt);
    bool reject(const DiplomacyRequest& request, const std::string& reason);
    [[nodiscard]] Rml::ElementDocument* document() const;

private:
    struct Impl;
    explicit DiplomacyWindow(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};
}  // namespace pat::ui
