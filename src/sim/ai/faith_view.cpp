#include "pat/sim/ai/faith_view.hpp"

#include "pat/sim/ai/budget.hpp"
#include "pat/sim/ai/reasons.hpp"
#include "pat/sim/ai/view.hpp"
#include "pat/sim/economy/money.hpp"
#include "pat/sim/economy/settlement.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/house_ai_mode.hpp"
#include "pat/sim/religion/church.hpp"
#include "pat/sim/traits.hpp"

#include <algorithm>
#include <cstdlib>
#include <utility>

namespace pat::sim::ai {
namespace {
bool enabled(const World& world, DynastyId house, const CommandContent* content) {
    return content && content->religion && world.religion_enabled() && world.exists(house) &&
           !world.dynasty_extinct(house) && world.religion_rules_hash() == content->religion->hash();
}
}  // namespace

std::uint64_t AiView::faith_work() const {
    return enabled(world_, viewer_, content_) && is_ai_managed(world_, viewer_) &&
                   !game::is_player(world_, viewer_)
               ? 200U
               : 0U;
}

std::optional<FaithPosition> AiView::faith_stance(std::int32_t faith_bias_pm) const {
    if (!enabled(world_, viewer_, content_))
        return std::nullopt;
    const auto own = house(viewer_);
    const auto head = own ? person(own->head) : std::nullopt;
    if (!head || !head->alive)
        return std::nullopt;
    const auto& rules = *content_->religion;
    religion::StanceInputs inputs;
    if (content_->traits) {
        for (const auto id : head->traits) {
            const auto* trait = content_->traits->find(id);
            if (!trait)
                continue;
            const auto hint = std::ranges::find(rules.trait_hints, trait->key, &religion::TraitHint::trait);
            if (hint != rules.trait_hints.end()) {
                inputs.zeal += hint->faith_schism;
            } else {
                const auto own_hint = std::ranges::find(trait->ai_hint,
                                                        std::string_view("faith_schism"),
                                                        &std::pair<std::string, std::int32_t>::first);
                if (own_hint != trait->ai_hint.end())
                    inputs.zeal += own_hint->second;
            }
        }
    }
    const auto position = world_.dynasty_faith(viewer_);
    inputs.court_favor_x100 = world_.court_favor_x100(viewer_);
    for (const auto member : world_.members_of(viewer_)) {
        const auto* disgrace = world_.court_disgrace(member);
        inputs.disgraced |= world_.is_alive(member) && disgrace && disgrace->until > today();
    }
    std::int64_t shares = 0;
    const auto estates = world_.provinces_of(viewer_);
    for (const auto province : estates) {
        const auto row = world_.province_faith(province);
        shares += religion::persecuted_share_pm(row, world_.religion_context().status);
    }
    inputs.estates_pm =
        estates.empty() ? 0 : static_cast<std::int32_t>(shares / static_cast<std::int64_t>(estates.size()));
    if (const auto empire = realm())
        inputs.emperor_authority_x100 = empire->authority_x100;
    inputs.policy = world_.religion().church.policy;
    FaithPosition result;
    result.evaluation = religion::evaluate_stance(rules, position, today(), inputs, faith_bias_pm);
    if (result.evaluation.target) {
        const cmd::SetFaithStance order{viewer_, static_cast<std::uint8_t>(*result.evaluation.target)};
        if (validate(world_, {viewer_, order}, *content_, CommandSource::Internal))
            result.order = order;
    }
    return result;
}

std::optional<cmd::DonateToChurch> AiView::faith_council_donation() const {
    if (!enabled(world_, viewer_, content_))
        return std::nullopt;
    const auto position = world_.dynasty_faith(viewer_);
    const auto& rules = *content_->religion;
    const auto own = house(viewer_);
    const auto head = own ? person(own->head) : std::nullopt;
    const auto amount = rules.council_ai_donation_rub * economy::kKopecksPerRouble;
    if (position.stance != religion::FaithStance::Support || !head || !head->alive || !head->piety ||
        *head->piety < core::Fixed32::from_int(rules.council_ai_piety_min) ||
        !economy::can_afford(
            world_, economy::AccountRef::of(viewer_), amount * rules.council_ai_reserve_mult))
        return std::nullopt;
    const cmd::DonateToChurch order{
        viewer_, amount, static_cast<std::uint8_t>(religion::DonationPurpose::Council)};
    if (!validate(world_, {viewer_, order}, *content_, CommandSource::Internal))
        return std::nullopt;
    return order;
}

std::vector<FaithChoice> AiView::faith_choices(std::array<LogEntry, 2>* notes) const {
    std::vector<FaithChoice> choices;
    if (notes)
        *notes = {};
    if (!enabled(world_, viewer_, content_) || !is_ai_managed(world_, viewer_) ||
        game::is_player(world_, viewer_))
        return choices;
    const auto own_agent = agent();
    if (!own_agent)
        return choices;
    const auto& archetype = rules_.archetypes[static_cast<std::size_t>(own_agent->archetype) - 1];
    const auto key = object_key(ObjKind::Dynasty, viewer_.value());
    if (notes) {
        for (auto& note : *notes) {
            note.dynasty = viewer_;
            note.date = today();
            note.object = key;
            note.outcome = Outcome::Held;
        }
        (*notes)[0].goal = static_cast<std::uint8_t>(GoalKind::ProtectSelf);
        (*notes)[0].reason = 400;
        (*notes)[1].goal = static_cast<std::uint8_t>(GoalKind::GainFavor);
        (*notes)[1].reason = 409;
    }
    const auto add = [&](CommandPayload order,
                         GoalKind goal,
                         std::int32_t utility,
                         std::uint16_t reason,
                         economy::Kopecks payment,
                         const economy::Breakdown* breakdown = nullptr) {
        const auto tag = type_of(Command{viewer_, order});
        LogEntry detail;
        detail.outcome = Outcome::Held;
        detail.reason = reason;
        detail.object = key;
        detail.utility = utility;
        if (breakdown)
            detail.top = top_terms(*breakdown);
        choices.push_back({goal,
                           std::move(order),
                           Candidate{key,
                                     static_cast<std::uint16_t>(tag),
                                     utility,
                                     false,
                                     false,
                                     {attention_cost(rules_.command_costs, tag), payment}},
                           detail,
                           payment,
                           world_.dynasty_faith(viewer_).favor_x100});
    };
    if (const auto stance = faith_stance(archetype.faith_bias_pm)) {
        const auto& evaluation = stance->evaluation;
        if (notes) {
            (*notes)[0].reason = evaluation.reason;
            (*notes)[0].utility = evaluation.utility;
            (*notes)[0].top = top_terms(evaluation.breakdown);
        }
        if (stance->order) {
            const auto goal = evaluation.target == religion::FaithStance::Schism ? GoalKind::ProtectSelf
                                                                                 : GoalKind::GainFavor;
            add(*stance->order,
                goal,
                std::abs(evaluation.utility) * 10,
                evaluation.reason,
                0,
                &evaluation.breakdown);
            choices.back().detail.utility = evaluation.utility;
        }
    }
    const auto own = house(viewer_);
    if (!own || !own->treasury) {
        if (notes)
            (*notes)[1].reason = 407;
        return choices;
    }
    const auto& faith_rules = *content_->religion;
    const auto cap = economy::mul_permille(*own->treasury, archetype.gift_share_pm);
    const auto position = world_.dynasty_faith(viewer_);
    const auto& church = world_.religion().church;
    const bool council = church.council_stage == religion::CouncilStage::Convened;
    if (council && church.council_form == religion::HeadForm::Patriarch &&
        own_agent->archetype == Archetype::Loyalist) {
        if (notes)
            (*notes)[1].reason = 405;
        return choices;
    }
    const auto desired = council ? faith_rules.council_ai_donation_rub * economy::kKopecksPerRouble : cap;
    const auto amount = std::min(cap, desired);
    if (notes && amount < faith_rules.donation_min_rub * economy::kKopecksPerRouble)
        (*notes)[1].reason = 407;
    if (position.stance != religion::FaithStance::Support ||
        (!council && position.favor_x100 >= faith_rules.favor_baseline_support * 100))
        return choices;
    const cmd::DonateToChurch donation{viewer_,
                                       amount,
                                       static_cast<std::uint8_t>(council
                                                                     ? religion::DonationPurpose::Council
                                                                     : religion::DonationPurpose::General)};
    if (validate(world_, {viewer_, donation}, *content_, CommandSource::Internal)) {
        const auto gain = static_cast<std::int32_t>(
            economy::mul_permille(rules_.goals.favor_gift, archetype.faith_bias_pm));
        add(donation, GoalKind::GainFavor, gain, council ? 406 : 404, amount);
        if (notes)
            (*notes)[1].reason = council ? 406 : 404;
    }
    return choices;
}
}  // namespace pat::sim::ai
