#include "pat/core/assert.hpp"
#include "pat/sim/court/commands.hpp"
#include "pat/sim/court/favor.hpp"
#include "pat/sim/court_rules.hpp"
#include "pat/sim/crisis/consequences.hpp"
#include "pat/sim/crisis/phase.hpp"
#include "pat/sim/crisis/stability.hpp"
#include "pat/sim/crisis/suspicion.hpp"
#include "pat/sim/crisis/throne.hpp"
#include "pat/sim/economy/money.hpp"
#include "pat/sim/succession.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <numeric>
#include <utility>
#include <variant>

#include "permille_bucket.hpp"

namespace pat::sim::crisis {

std::vector<DynastyId> participating_houses(const Plot& plot, std::span<const PlotMember> members) {
    std::vector<DynastyId> houses;
    houses.reserve(members.size() + 1);
    houses.push_back(plot.organizer);
    for (const auto& member : members) {
        if (std::ranges::find(houses, member.dynasty) == houses.end())
            houses.push_back(member.dynasty);
    }
    return houses;
}

std::optional<Settlement>
capture_settlement(const World& world, const Command& order, const Disclosure& report) {
    if (const auto* agenda = std::get_if<cmd::SetEmperorAgenda>(&order.payload)) {
        if (!agenda->purge_target.valid())
            return std::nullopt;
        for (const auto& slot : agenda->slots) {
            if (slot.project == ProjectKind::Purges && slot.level >= 2) {
                Settlement result;
                result.purge_target = agenda->purge_target;
                result.purge_level = slot.level;
                return result;
            }
        }
        return std::nullopt;
    }
    PlotId id = 0;
    const auto* coup = std::get_if<cmd::ResolveCoup>(&order.payload);
    if (coup)
        id = coup->plot;
    else if (const auto* advance = std::get_if<cmd::AdvancePlot>(&order.payload);
             advance && advance->step == cmd::AdvancePlot::kDiscovered)
        id = advance->plot;
    else
        return std::nullopt;

    Settlement result;
    result.plot = *world.find_crisis_plot(id);
    const auto members = world.crisis_plot_members(id);
    result.members.assign(members.begin(), members.end());
    if (coup) {
        result.outcome = coup->outcome;
        result.severity = coup->severity;
    } else if (id == report.plot) {
        result.informer = report.informer;
    }
    return result;
}

namespace {

constexpr StandingReason kPlotParticipation = 403;
constexpr StandingReason kCoupVictory = 404;
constexpr StandingReason kThroneLost = 405;
constexpr StandingReason kPurge = 406;
constexpr OpinionReason kPlotExposure = 403;
constexpr std::int32_t kOne = economy::kPermilleOne;

std::int32_t scaled(std::int32_t amount, std::int32_t factor) {
    return static_cast<std::int32_t>(std::int64_t{amount} * factor / kOne);
}

std::int32_t contribution(const PlotMember& row) {
    return std::accumulate(row.contrib.begin(), row.contrib.end(), std::int32_t{0});
}

struct Consequences {
    World& world;
    const Settlement& result;
    const CommandContent& content;
    const CrisisBalance& rules;
    AuthorityBatch& batch;
    const EffectSink& submit;

    [[nodiscard]] DynastyId house_of(CharacterId person) const {
        return world.exists(person) ? world.characters().dynasty[person.index()] : DynastyId{};
    }

    [[nodiscard]] bool is_head(CharacterId person) const {
        const auto house = house_of(person);
        return world.exists(house) && world.dynasties().head[house.index()] == person;
    }

    bool issue(const Command& order) const {
        if (!validate(world, order, content, CommandSource::Internal))
            return false;
        submit(order);
        return true;
    }

    void honor(DynastyId house, std::int32_t value, StandingReason reason) const {
        if (value != 0 && world.exists(house))
            issue({{}, cmd::AdjustHonorWithReason{house, value, reason}});
    }

    void suspicion(DynastyId house, std::int32_t points, SuspicionReason reason) const {
        if (points != 0)
            issue(change_suspicion(house, points * 100, reason));
    }

    // One disgrace per person, even when several seats are vacated. Each dismissal uses E10's
    // normal checks and records its own vacancy. No invalid optional effect enters the journal.
    bool dismiss(const court::Office& seat, std::int32_t days, cmd::OfficeDismissReason reason) const {
        if (!content.court || !world.find_court_office(seat.id))
            return false;
        const auto limit = content.court->balance.disgrace_max_days;
        const auto duration = static_cast<std::uint16_t>(std::clamp(days, 0, limit));
        if (duration && issue({{}, cmd::DismissOffice{seat.id, reason, duration}}))
            return true;
        return issue({{}, cmd::DismissOffice{seat.id, reason, 0}});
    }

    void remove_posts(CharacterId person,
                      std::int32_t days,
                      cmd::OfficeDismissReason reason,
                      bool sanction_unappointed = false) const {
        if (!content.court || !world.is_alive(person))
            return;
        // The office index and its span are rebuilt on every removal.
        const auto rows = world.court_offices_of(person);
        if (rows.empty() && sanction_unappointed) {
            const auto term = std::clamp(days, 0, content.court->balance.disgrace_max_days);
            for (const auto& effect :
                 disgrace_without_office(world, person, static_cast<std::uint16_t>(term), reason, content))
                issue(effect);
            return;
        }
        const std::vector<court::OfficeId> ids(rows.begin(), rows.end());
        for (const auto id : ids) {
            if (const auto* office = world.find_court_office(id)) {
                const auto seat = *office;
                (void)dismiss(seat, days, reason);
            }
        }
    }

    void tonsure(CharacterId person) const {
        if (!is_head(person) && world.is_alive(person) && !world.is_tonsured(person))
            issue({house_of(person), cmd::Tonsure{person}});
    }

    void disown(CharacterId person) const {
        if (!is_head(person) && world.is_alive(person))
            issue({house_of(person), cmd::Disown{person}});
    }

    void pressure(std::int32_t authority, std::int32_t legacy) const {
        auto realm = world.crisis().realm;
        realm.target_x100[kLegacySlot] =
            std::clamp(realm.target_x100[kLegacySlot] + legacy, -kMaxPointsX100, 0);
        PAT_VERIFY(world.set_crisis_realm(realm));
        if (realm.phase < 2)
            PAT_VERIFY(issue(
                {{}, cmd::SetCrisisPhase{2, realm.phase, static_cast<std::uint16_t>(PhaseReason::Plot)}}));
        batch.legacy_changed = true;
        if (authority) {
            const cmd::SetRealmInput change{4, 2, authority * 100};
            if (issue({{}, change}))
                batch.record(change);
        }
    }

    void purge() const {
        const auto house = result.purge_target;
        if (!world.exists(house) || world.dynasty_extinct(house) ||
            house == world.crisis().realm.throne_house)
            return;
        const auto offices = world.court().offices;
        for (const auto& seat : offices) {
            if (house_of(seat.holder) == house)
                (void)dismiss(seat, rules.consequences_purge_disgrace_days, cmd::OfficeDismissReason::Purge);
        }
        honor(house, rules.consequences_purge_honor, kPurge);
        suspicion(house, rules.consequences_purge_after_susp, SuspicionReason::Purge);
        if (result.purge_level == 3)
            (void)court::confiscate_to_crown(world, house, rules.consequences_purge_confiscate_pm);
    }

    void reward_offices(const std::vector<court::Office>& seats) const {
        if (seats.empty() || !content.court || rules.consequences_ok_reward_offices == 0)
            return;
        auto ranking = result.members;
        std::ranges::sort(ranking, [](const PlotMember& a, const PlotMember& b) {
            const auto left = contribution(a);
            const auto right = contribution(b);
            if (left != right)
                return left > right;
            if (a.role != b.role)
                return a.role == PlotRole::Organizer;
            return a.character < b.character;
        });
        auto remaining = rules.consequences_ok_reward_offices;
        for (const auto& member : ranking) {
            if (member.character == world.crisis().realm.emperor || !world.is_alive(member.character))
                continue;
            for (const auto& seat : seats) {
                if (world.court_office_at(seat.type, seat.locus))
                    continue;
                if (issue({{}, cmd::AssignOffice{seat.type, seat.locus, member.character, 0, {}}})) {
                    if (--remaining == 0)
                        return;
                    break;
                }
            }
        }
    }

    void victory() const {
        const auto& plot = result.plot;
        const auto previous = house_of(plot.target);
        const auto successor = house_of(plot.candidate);
        // The receipt just written by ResolveCoup is the authority for this exact accession.
        PAT_VERIFY(issue({{}, cmd::TransferThrone{plot.candidate, kCoupTransfer}}));
        batch = AuthorityBatch{world.crisis().realm.authority_x100, 0, true};
        if (plot.target.valid()) {
            honor(previous, rules.consequences_ok_emperor_honor, kThroneLost);
            remove_posts(plot.target,
                         rules.consequences_ok_disgrace_days,
                         cmd::OfficeDismissReason::Purge,
                         is_head(plot.target));
            tonsure(plot.target);
        }
        honor(successor, rules.consequences_ok_candidate_honor, kCoupVictory);
        const auto suspicion_now = world.crisis_suspicion_x100(successor);
        if (suspicion_now)
            issue(change_suspicion(successor, -suspicion_now, SuspicionReason::Event));

        const auto houses = participating_houses(plot, result.members);
        for (const auto house : houses)
            honor(house,
                  house == plot.organizer ? rules.consequences_ok_organizer_honor
                                          : rules.consequences_ok_member_honor,
                  kCoupVictory);
        for (const auto& stance : world.crisis().stances) {
            if (stance.stance == Stance::Loyalist && stance.dynasty != successor &&
                std::ranges::find(houses, stance.dynasty) == houses.end() &&
                !world.dynasty_extinct(stance.dynasty))
                suspicion(stance.dynasty, rules.consequences_ok_loyalist_susp, SuspicionReason::Event);
        }
        if (!content.court)
            return;
        std::vector<court::Office> freed;
        const auto seats = world.court().offices;
        for (const auto& seat : seats) {
            const auto* def = content.court->find_office(seat.type);
            if (!def || (def->group != OfficeGroup::Favourite && !def->guard_commander))
                continue;
            if (dismiss(seat, rules.consequences_ok_disgrace_days, cmd::OfficeDismissReason::Purge))
                freed.push_back(seat);
        }
        reward_offices(freed);
    }

    void concessions() const {
        pressure(rules.consequences_part_authority, rules.consequences_part_legacy_x100);
        honor(result.plot.organizer, rules.consequences_part_organizer_honor, kPlotParticipation);
        for (const auto house : participating_houses(result.plot, result.members)) {
            const bool organizer = house == result.plot.organizer;
            suspicion(house,
                      organizer ? rules.consequences_part_organizer_susp
                                : rules.consequences_part_member_susp,
                      organizer ? SuspicionReason::Organizer : SuspicionReason::Member);
        }
        if (!content.court)
            return;
        auto remaining = rules.consequences_part_concession_offices;
        const auto offices = world.court().offices;
        for (const auto& seat : offices) {
            const auto* def = content.court->find_office(seat.type);
            if (!def || def->appointer != OfficeAppointer::Emperor)
                continue;
            if (def->group == OfficeGroup::Favourite)
                (void)dismiss(seat, 0, cmd::OfficeDismissReason::Sovereign);
            else if (remaining > 0 && dismiss(seat, 0, cmd::OfficeDismissReason::Sovereign))
                --remaining;
        }
    }

    std::int32_t penalty_factor(DynastyId house) const {
        auto factor = result.outcome == CoupOutcome::PlotExposed ? rules.consequences_exposed_mild_pm : kOne;
        if (house == result.informer)
            factor = scaled(factor, rules.suspicion_informer_leniency_pm);
        return factor;
    }

    void punish_houses(bool severe, bool exposed) const {
        for (const auto house : participating_houses(result.plot, result.members)) {
            if (!world.exists(house) || world.dynasty_extinct(house))
                continue;
            const auto factor = penalty_factor(house);
            const bool leader = house == result.plot.organizer;
            const auto loss =
                leader ? rules.consequences_fail_organizer_honor : rules.consequences_fail_member_honor;
            honor(house, scaled(loss, factor), kPlotParticipation);
            if (leader) {
                const auto unity = scaled(severe ? rules.consequences_hard_organizer_unity
                                                 : rules.consequences_fail_organizer_unity,
                                          factor);
                if (unity)
                    issue({{}, cmd::AdjustUnity{house, core::Fixed32::from_int(unity), kPlotParticipation}});
            }
            const auto share = leader ? (severe ? rules.consequences_hard_organizer_confiscate_pm
                                                : rules.consequences_fail_organizer_confiscate_pm)
                                      : rules.consequences_fail_member_confiscate_pm;
            (void)court::confiscate_to_crown(world, house, scaled(share, factor));
            // An early discovery has already charged each house once through E12-T10, including
            // the special accused and informer rates. A failed attempt has its own schedule.
            if (!exposed)
                suspicion(house,
                          leader ? rules.consequences_fail_organizer_susp
                                 : rules.consequences_fail_member_susp,
                          leader ? SuspicionReason::Organizer : SuspicionReason::Member);
        }
    }

    void condemn_organizer() const {
        const auto penalty = rules.consequences_hard_execution_pm;
        const auto organizer = result.plot.organizer_char;
        if (!rules.consequences_execution_enabled || !penalty || !world.is_alive(organizer))
            return;
        const auto age = age_years(world.characters().birth_date[organizer.index()], world.today());
        if (age < 18 || age < succession_or_default(content.succession).adult_age)
            return;
        // A separate sanction draw only when the severe outcome has actually been accepted.
        // No extra stream or save field. The normal Die order carries succession and the chronicle.
        const auto roll = permille_bucket(world.rng().stream("crisis.coup", 0).next_u32());
        if (roll < static_cast<std::uint64_t>(penalty))
            issue({{}, cmd::Die{organizer, CauseOfDeath::Execution}});
    }

    void failure() const {
        const bool exposed = result.outcome == CoupOutcome::PlotExposed;
        const bool severe = !exposed && result.severity == 2;
        if (exposed)
            pressure(rules.consequences_exposed_authority, rules.consequences_exposed_legacy_x100);
        else if (severe)
            pressure(rules.consequences_hard_authority, rules.consequences_hard_legacy_x100);
        else
            pressure(rules.consequences_fail_authority, rules.consequences_fail_legacy_x100);

        const auto& plot = result.plot;
        for (const auto& member : result.members) {
            const auto days = member.role == PlotRole::Organizer
                                  ? rules.consequences_fail_organizer_disgrace_days
                                  : rules.consequences_fail_member_disgrace_days;
            remove_posts(member.character,
                         scaled(days, penalty_factor(member.dynasty)),
                         cmd::OfficeDismissReason::Investigation,
                         member.role == PlotRole::Organizer);
        }
        punish_houses(severe, exposed);
        const auto candidate = plot.candidate;
        if (exposed) {
            honor(house_of(candidate), rules.consequences_exposed_candidate_honor, kPlotParticipation);
        } else if (is_head(candidate)) {
            remove_posts(candidate, 0, cmd::OfficeDismissReason::Investigation);
            honor(house_of(candidate),
                  severe ? rules.consequences_hard_candidate_honor : rules.consequences_fail_candidate_honor,
                  kPlotParticipation);
        } else {
            if (severe)
                disown(candidate);
            tonsure(candidate);
        }
        if (severe) {
            for (const auto& member : result.members) {
                if (member.character == candidate || is_head(member.character))
                    continue;
                disown(member.character);
                if (member.role == PlotRole::Member)
                    tonsure(member.character);
            }
        }

        const auto loss = scaled(rules.consequences_fail_house_opinion, penalty_factor(plot.organizer));
        if (loss != 0 && world.is_alive(plot.organizer_char)) {
            for (const auto head : world.dynasties().head) {
                if (world.is_alive(head) && house_of(head) != plot.organizer)
                    issue({{},
                           cmd::AdjustOpinion{
                               head, plot.organizer_char, core::Fixed32::from_int(loss), kPlotExposure}});
            }
        }
        if (severe)
            condemn_organizer();
    }
};

}  // namespace

void settle_consequences(World& world,
                         const Settlement& snapshot,
                         const CommandContent& content,
                         AuthorityBatch& batch,
                         const EffectSink& submit) {
    const Consequences effects{world, snapshot, content, content.crisis->balance, batch, submit};
    if (snapshot.purge_level >= 2) {
        effects.purge();
        return;
    }
    switch (snapshot.outcome) {
        case CoupOutcome::Success:
            effects.victory();
            break;
        case CoupOutcome::Partial:
            effects.concessions();
            break;
        case CoupOutcome::Failed:
        case CoupOutcome::PlotExposed:
            effects.failure();
            break;
    }
}

}  // namespace pat::sim::crisis
