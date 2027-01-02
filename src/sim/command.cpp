#include "pat/sim/command.hpp"

#include "pat/sim/ai/commands.hpp"
#include "pat/sim/army/commands.hpp"
#include "pat/sim/army/guard_source.hpp"
#include "pat/sim/command_changes.hpp"
#include "pat/sim/command_log.hpp"
#include "pat/sim/court/commands.hpp"
#include "pat/sim/court/favor.hpp"
#include "pat/sim/court_text.hpp"
#include "pat/sim/crisis/agenda.hpp"
#include "pat/sim/crisis/consequences.hpp"
#include "pat/sim/crisis/denunciation.hpp"
#include "pat/sim/crisis/emperor.hpp"
#include "pat/sim/crisis/guard.hpp"
#include "pat/sim/crisis/phase.hpp"
#include "pat/sim/crisis/plot.hpp"
#include "pat/sim/crisis/stability.hpp"
#include "pat/sim/crisis/stance.hpp"
#include "pat/sim/crisis/suspicion.hpp"
#include "pat/sim/crisis/throne.hpp"
#include "pat/sim/diplomacy/relations.hpp"
#include "pat/sim/diplomacy/rules.hpp"
#include "pat/sim/economy/construction.hpp"
#include "pat/sim/economy/loans.hpp"
#include "pat/sim/economy/mood.hpp"
#include "pat/sim/economy/quotas.hpp"
#include "pat/sim/economy/recruits.hpp"
#include "pat/sim/economy/rules.hpp"
#include "pat/sim/economy/unrest.hpp"
#include "pat/sim/events/dispatch.hpp"
#include "pat/sim/events/event_set.hpp"
#include "pat/sim/events/state_effects.hpp"
#include "pat/sim/game/founding.hpp"
#include "pat/sim/game/goal_commands.hpp"
#include "pat/sim/game/key_decisions.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/marriage_envoy.hpp"
#include "pat/sim/marriage_godparents.hpp"
#include "pat/sim/marriage_negotiations.hpp"
#include "pat/sim/marriage_tonsure.hpp"
#include "pat/sim/marriage_weddings.hpp"
#include "pat/sim/relations_causes.hpp"
#include "pat/sim/relations_commands.hpp"
#include "pat/sim/religion/commands.hpp"
#include "pat/sim/religion/faith_policy.hpp"
#include "pat/sim/religion/favor.hpp"
#include "pat/sim/religion/stance.hpp"
#include "pat/sim/roster_commands.hpp"
#include "pat/sim/succession_commands.hpp"
#include "pat/sim/succession_disputes.hpp"
#include "pat/sim/succession_regency.hpp"
#include "pat/sim/traits.hpp"

#include <algorithm>
#include <array>
#include <concepts>
#include <limits>
#include <optional>

#include "army/rebel_changes.hpp"
#include "religion/event_changes.hpp"

namespace pat::sim {

namespace {

using core::Result;

template <class C>
concept OfficeCommand = std::same_as<C, cmd::AssignOffice> || std::same_as<C, cmd::ResignOffice> ||
                        std::same_as<C, cmd::DismissOffice>;

template <class C>
concept ServantChangeCommand = std::same_as<C, cmd::HireServant> || std::same_as<C, cmd::FireServant>;

template <class C>
concept PetitionCommand = std::same_as<C, cmd::PetitionForOffice> || std::same_as<C, cmd::WithdrawPetition>;

template <class C>
concept FavorCommand = std::same_as<C, cmd::GiftToEmperor> || std::same_as<C, cmd::AdjustFavor>;

template <class C>
concept PlotCommand =
    std::same_as<C, cmd::StartPlot> || std::same_as<C, cmd::JoinPlot> || std::same_as<C, cmd::LeavePlot> ||
    std::same_as<C, cmd::ContributeToPlot> || std::same_as<C, cmd::AdvancePlot> ||
    std::same_as<C, cmd::ExecuteCoup> || std::same_as<C, cmd::ResolveCoup>;

constexpr core::Fixed32 kZeroFixed = core::Fixed32::zero();

[[nodiscard]] Result<void, CommandError> reject(Rejection reason, const char* detail) {
    return Result<void, CommandError>::err(CommandError{reason, detail});
}
[[nodiscard]] Result<void, CommandError> accept() {
    return Result<void, CommandError>::ok();
}

const MarriageRules& rules_or_default(const MarriageRules* rules) {
    static const MarriageRules defaults = MarriageRules::defaults();
    return rules != nullptr ? *rules : defaults;
}

const diplomacy::DiplomacyRules& diplomacy_or_default(const CommandContent& content) {
    static const auto defaults = diplomacy::DiplomacyRules::defaults();
    return content.diplomacy != nullptr ? *content.diplomacy : defaults;
}

Result<void, CommandError> marriage_verdict(const MarriageDenials& denials) {
    if (denials.empty()) {
        return accept();
    }
    const MarriageDenial first = denials.front();
    Rejection rejection = Rejection::InvalidState;
    switch (first) {
        case MarriageDenial::NotAlive:
        case MarriageDenial::NegotiationNotFound:
            rejection = Rejection::UnknownEntity;
            break;
        case MarriageDenial::NotYourMember:
        case MarriageDenial::NotInitiator:
            rejection = Rejection::NotAuthorized;
            break;
        default:
            break;
    }
    return Result<void, CommandError>::err(
        CommandError{rejection, marriage_denial_key(first).data(), static_cast<std::uint16_t>(first)});
}

using roster::trait_verdict;

Result<void, CommandError> loan_verdict(economy::LoanStatus status) {
    using economy::LoanStatus;
    switch (status) {
        case LoanStatus::Ok:
            return accept();
        case LoanStatus::NoEconomy:
            return reject(Rejection::InvalidState, "the world has no economy");
        case LoanStatus::UnknownDynasty:
            return reject(Rejection::UnknownEntity, "unknown borrower");
        case LoanStatus::UnknownLoan:
            return reject(Rejection::UnknownEntity, "unknown loan");
        case LoanStatus::InvalidAmount:
            return reject(Rejection::InvalidArgument, "the loan amount is invalid");
        case LoanStatus::LimitExceeded:
            return reject(Rejection::InvalidArgument, "the amount exceeds the remaining loan limit");
        case LoanStatus::TooManyLoans:
            return reject(Rejection::InvalidState, "the borrower has the maximum number of loans");
        case LoanStatus::Bankrupt:
            return reject(Rejection::InvalidState, "a bankrupt dynasty cannot borrow");
        case LoanStatus::InsufficientFunds:
            return reject(Rejection::InvalidState, "the borrower cannot afford the repayment");
        case LoanStatus::InvalidState:
            return reject(Rejection::InvalidState, "the loan transaction cannot be applied");
    }
    return reject(Rejection::InvalidState, "unknown loan status");
}

/// The system (invalid actor) may do anything that is otherwise valid; a dynasty may act only for itself.
using roster::may_act_for;

struct Validator {
    const World& world;
    DynastyId actor;
    const TraitCatalog* traits;
    const economy::EconomyRules* economy;
    const MarriageRules* marriage;
    const FaithPolicy* faith;
    const SuccessionRules* succession;
    const events::EventSettings* events;
    const CommandContent& content;

    Result<void, CommandError> operator()(const ai::FrameworkCommand auto& c) const {
        return ai::validate_command(world, actor, c, content);
    }
    Result<void, CommandError> operator()(const PlotCommand auto& c) const {
        return crisis::validate_plot_command(world, actor, c, content);
    }
    Result<void, CommandError> operator()(const cmd::PressClaim& c) const {
        return crisis::validate_claim(world, actor, c, content);
    }
    Result<void, CommandError> operator()(const cmd::WithdrawClaim& c) const {
        return crisis::validate_claim(world, actor, c, content);
    }
    Result<void, CommandError> operator()(const cmd::SupportClaim& c) const {
        return crisis::validate_claim(world, actor, c, content);
    }
    Result<void, CommandError> operator()(const cmd::TransferThrone& c) const {
        return crisis::validate_transfer(world, actor, c, content);
    }
    Result<void, CommandError> operator()(const cmd::SetRealmState& c) const {
        if (c.kind == cmd::SetRealmState::kIllness)
            return crisis::validate_illness(world, actor, c, content);
        return crisis::validate_realm_command(world, actor, c, content.crisis);
    }
    Result<void, CommandError> operator()(const cmd::SetFaithStance& c) const {
        return religion::validate_command(world, actor, c, content);
    }
    Result<void, CommandError> operator()(const cmd::DonateToChurch& c) const {
        return religion::validate_command(world, actor, c, content);
    }
    Result<void, CommandError> operator()(const cmd::AdjustChurchFavor& c) const {
        return religion::validate_command(world, actor, c, content);
    }
    Result<void, CommandError> operator()(const cmd::ApplyFaithStance& c) const {
        return religion::validate_command(world, actor, c, content);
    }
    Result<void, CommandError> operator()(const cmd::AdjustFaithShare& c) const {
        return religion::validate_command(world, actor, c, content);
    }
    Result<void, CommandError> operator()(const cmd::SetChurchPolicy& c) const {
        return religion::validate_command(world, actor, c, content);
    }
    Result<void, CommandError> operator()(const cmd::AdjustChurchState& c) const {
        return religion::validate_command(world, actor, c, content);
    }
    Result<void, CommandError> operator()(const cmd::AdvanceChurchHead& c) const {
        return religion::validate_command(world, actor, c, content);
    }
    Result<void, CommandError> operator()(const cmd::AdjustSuspicion& c) const {
        return crisis::validate_suspicion(world, actor, c, content);
    }
    Result<void, CommandError> operator()(const cmd::Denounce& c) const {
        return crisis::validate_report(world, actor, c, content);
    }
    Result<void, CommandError> operator()(const cmd::ResolveDenunciation& c) const {
        return crisis::validate_report(world, actor, c, content);
    }
    Result<void, CommandError> operator()(const cmd::SetCrisisPhase& c) const {
        return crisis::validate_phase(world, actor, c, content);
    }
    Result<void, CommandError> operator()(const cmd::SetEmperorAgenda& c) const {
        return crisis::validate_realm_command(world, actor, c, content.crisis);
    }
    Result<void, CommandError> operator()(const cmd::SetGuardControl& c) const {
        return crisis::validate_realm_command(world, actor, c);
    }
    Result<void, CommandError> operator()(const cmd::SetRealmInput& c) const {
        return crisis::validate_realm_command(world, actor, c);
    }
    Result<void, CommandError> operator()(const cmd::SetStance& c) const {
        return crisis::validate_realm_command(world, actor, c);
    }
    Result<void, CommandError> operator()(const army::ArmyCommand auto& c) const {
        return army::validate_command(world, actor, c, content);
    }
    Result<void, CommandError> operator()(const OfficeCommand auto& c) const {
        return validate_office_command(world, actor, c, content);
    }
    Result<void, CommandError> operator()(const cmd::OpenVacancy& c) const {
        return validate_office_command(world, actor, c, content);
    }
    Result<void, CommandError> operator()(const cmd::EndDisgrace& c) const {
        return validate_office_command(world, actor, c, content);
    }
    Result<void, CommandError> operator()(const PetitionCommand auto& c) const {
        return validate_office_command(world, actor, c, content);
    }
    Result<void, CommandError> operator()(const cmd::DecideAppointment& c) const {
        return validate_office_command(world, actor, c, content);
    }
    Result<void, CommandError> operator()(const ServantChangeCommand auto& c) const {
        return validate_servant_command(world, actor, c, content);
    }
    Result<void, CommandError> operator()(const cmd::AdjustServantLoyalty& c) const {
        return validate_servant_command(world, actor, c, content);
    }
    Result<void, CommandError> operator()(const cmd::SetServantMarket& c) const {
        return validate_servant_command(world, actor, c, content);
    }
    Result<void, CommandError> operator()(const FavorCommand auto& c) const {
        return validate_favor_command(world, actor, c, content);
    }
    Result<void, CommandError> operator()(const cmd::AssignParty& c) const {
        return validate_party_command(world, actor, c, content);
    }

    Result<void, CommandError> operator()(const cmd::AdjustRelation& c) const {
        return diplomacy::validate_adjust_relation(world, diplomacy_or_default(content), actor, c);
    }

    Result<void, CommandError> operator()(const cmd::SendMarriageEnvoy& c) const {
        if (c.dispensation > 1) {
            return reject(Rejection::InvalidArgument, "dispensation must be zero or one");
        }
        return marriage_verdict(can_send_envoy(
            world, rules_or_default(marriage), actor, c.groom, c.bride, c.dispensation != 0, faith));
    }
    Result<void, CommandError> operator()(const cmd::WithdrawMarriageEnvoy& c) const {
        return marriage_verdict(can_withdraw_envoy(world, actor, c.negotiation));
    }
    Result<void, CommandError> operator()(const cmd::RespondMarriage& c) const {
        return validate_marriage_response(world, rules_or_default(marriage), actor, c, faith);
    }

    Result<void, CommandError> operator()(const cmd::Betroth& c) const {
        if (actor.valid()) {
            return reject(Rejection::NotAuthorized, "only the system may contract a betrothal");
        }
        return validate_betroth(world, rules_or_default(marriage), c, faith);
    }
    Result<void, CommandError> operator()(const cmd::BreakBetrothal& c) const {
        return validate_break_betrothal(world, rules_or_default(marriage), actor, c, faith);
    }
    Result<void, CommandError> operator()(const cmd::SetHeir& c) const {
        return roster::validate(world, actor, c, content);
    }
    Result<void, CommandError> operator()(const cmd::ChangeSuccessionLaw& c) const {
        return validate_succession_command(world, succession_or_default(succession), actor, c);
    }
    Result<void, CommandError> operator()(const cmd::OpenSuccessionDispute& c) const {
        if (actor.valid())
            return reject(Rejection::NotAuthorized, "succession step is system only");
        return validate_succession_step(world, succession_or_default(succession), c);
    }
    Result<void, CommandError> operator()(const cmd::Succeed& c) const {
        if (actor.valid())
            return reject(Rejection::NotAuthorized, "succession step is system only");
        return validate_succession_step(world, succession_or_default(succession), c);
    }
    Result<void, CommandError> operator()(const cmd::ResolveSuccessionDispute& c) const {
        if (actor.valid())
            return reject(Rejection::NotAuthorized, "succession step is system only");
        return validate_succession_step(world, succession_or_default(succession), c);
    }
    Result<void, CommandError> operator()(const cmd::AssignRegent& c) const {
        return validate_regency_command(world, succession_or_default(succession), actor, c);
    }
    Result<void, CommandError> operator()(const cmd::DismissRegent& c) const {
        return validate_regency_command(world, succession_or_default(succession), actor, c);
    }
    Result<void, CommandError> operator()(const cmd::RegencyCheck& c) const {
        return validate_regency_command(world, succession_or_default(succession), actor, c);
    }
    Result<void, CommandError> operator()(const cmd::Disown& c) const {
        return validate_succession_command(world, succession_or_default(succession), actor, c);
    }
    Result<void, CommandError> operator()(const cmd::GrantLand& c) const {
        return validate_succession_command(world, succession_or_default(succession), actor, c);
    }
    Result<void, CommandError> operator()(const cmd::PartitionEstate& c) const {
        if (actor.valid())
            return reject(Rejection::NotAuthorized, "succession step is system only");
        if (succession == nullptr)
            return reject(Rejection::InvalidState, "the world has no configured succession rules");
        return validate_estate_partition(world, *succession, c);
    }
    Result<void, CommandError> operator()(const cmd::Tonsure& c) const {
        return validate_tonsure(world, actor, c);
    }
    Result<void, CommandError> operator()(const cmd::Wed& c) const {
        if (actor.valid()) {
            return reject(Rejection::NotAuthorized, "only the system may perform a wedding");
        }
        return validate_wed(world, rules_or_default(marriage), c, faith);
    }
    Result<void, CommandError> operator()(const cmd::SettleWidowhood& c) const {
        if (actor.valid()) {
            return reject(Rejection::NotAuthorized, "only the system may settle widowhood");
        }
        return validate_settle_widowhood(world, c);
    }

    Result<void, CommandError> operator()(const cmd::AssignGodparents& c) const {
        if (actor.valid()) {
            return reject(Rejection::NotAuthorized, "only the system may assign godparents");
        }
        return validate_assign_godparents(world, c);
    }

    Result<void, CommandError> operator()(const cmd::FoundDynasty& c) const {
        return game::validate_start(world, actor, c, content);
    }
    Result<void, CommandError> operator()(const cmd::SetGoal& c) const {
        return game::validate_goal(world, actor, c, content);
    }
    Result<void, CommandError> operator()(const cmd::ChangeGoal& c) const {
        return game::validate_goal(world, actor, c, content);
    }
    Result<void, CommandError> operator()(const cmd::EndGame& c) const {
        return game::validate_goal(world, actor, c, content);
    }
    Result<void, CommandError> operator()(const cmd::ResolveGoal& c) const {
        return game::validate_goal(world, actor, c, content);
    }
    Result<void, CommandError> operator()(const cmd::RecordKeyDecision& c) const {
        const auto* row = content.key_decision;
        if (actor.valid() || row == nullptr || c != game::decision_receipt(*row)) {
            return reject(Rejection::NotAuthorized, "only an accepted player order can record a decision");
        }
        if (!world.accepts_decision_receipt(row->date)) {
            return reject(Rejection::InvalidState, "the decision journal is closed");
        }
        return accept();
    }
    Result<void, CommandError> operator()(const cmd::SetPlayerDynasty& c) const {
        return game::validate_start(world, actor, c, content);
    }
    Result<void, CommandError> operator()(const cmd::SetProvinceOwner& c) const {
        if (!world.exists(c.province)) {
            return reject(Rejection::UnknownEntity, "unknown province");
        }
        if (c.new_owner.valid() && !world.exists(c.new_owner)) {
            return reject(Rejection::UnknownEntity, "unknown new owner");
        }
        if (!c.new_owner.valid() && actor.valid()) {
            return reject(Rejection::NotAuthorized, "only the system may leave a province unowned");
        }
        const DynastyId current = world.provinces().owner[c.province.index()];
        if (actor.valid() && actor != current) {
            return reject(Rejection::NotAuthorized, "the actor does not own the province");
        }
        if (current == c.new_owner) {
            return reject(Rejection::InvalidState, "the province already has this owner");
        }
        return accept();
    }

    Result<void, CommandError> operator()(const cmd::CreateCharacter& c) const {
        if (!world.exists(c.dynasty)) {
            return reject(Rejection::UnknownEntity, "unknown dynasty");
        }
        if (!may_act_for(actor, c.dynasty)) {
            return reject(Rejection::NotAuthorized, "the actor may not create characters of another dynasty");
        }
        if (c.birth_date > world.today()) {
            return reject(Rejection::InvalidArgument, "birth date is in the future");
        }
        if (!world.can_create_character()) {
            return reject(Rejection::InvalidState, "the character table is full");
        }
        return check_parents(c.father, c.mother, c.birth_date);
    }

    Result<void, CommandError> check_parents(CharacterId father, CharacterId mother, Date birth_date) const {
        return roster::check_parents(world, father, mother, birth_date);
    }

    Result<void, CommandError> operator()(const cmd::CreatePerson& c) const {
        return roster::validate(world, actor, c, content);
    }

    /// Everything that makes a CharacterInit acceptable except the parents (CreatePerson and Birth). A
    /// newborn of parents without a house has no dynasty either.
    Result<void, CommandError> check_person(const CharacterInit& init,
                                            bool dynasty_may_be_none = false) const {
        return roster::check_person(world, traits, init, dynasty_may_be_none);
    }

    Result<void, CommandError> operator()(const cmd::Conceive& c) const {
        if (actor.valid()) {
            return reject(Rejection::NotAuthorized, "only the system may start a pregnancy");
        }
        if (!world.dynasty_mode()) {
            return reject(Rejection::InvalidState, "pregnancies need dynasty mode");
        }
        if (!world.is_alive(c.mother) || !world.is_alive(c.father)) {
            return reject(Rejection::UnknownEntity, "the mother or the father does not exist");
        }
        const CharacterTable& t = world.characters();
        if (t.sex[c.mother.index()] != Sex::Female || t.sex[c.father.index()] != Sex::Male) {
            return reject(Rejection::InvalidArgument, "the mother must be a woman and the father a man");
        }
        if (static_cast<std::uint8_t>(c.end) >= kPregnancyEndCount ||
            static_cast<std::uint8_t>(c.legitimacy) >= kLegitimacyCount) {
            return reject(Rejection::InvalidArgument, "unknown pregnancy outcome or legitimacy");
        }
        if (!is_sane_date(c.conceived) || !is_sane_date(c.due) || c.conceived > world.today() ||
            c.due <= c.conceived || c.due - c.conceived > kMaxPregnancyDays) {
            return reject(Rejection::InvalidArgument, "invalid conception or due date");
        }
        if (world.is_pregnant(c.mother)) {
            return reject(Rejection::InvalidState, "the mother already carries a child");
        }
        return accept();
    }

    Result<void, CommandError> operator()(const cmd::Birth& c) const {
        if (actor.valid()) {
            return reject(Rejection::NotAuthorized, "only the system may deliver a child");
        }
        if (!world.dynasty_mode()) {
            return reject(Rejection::InvalidState, "births need dynasty mode");
        }
        if (!world.is_alive(c.mother)) {
            return reject(Rejection::UnknownEntity, "the mother does not exist or is dead");
        }
        const auto pregnancy = world.pregnancy_of(c.mother);
        if (!pregnancy) {
            return reject(Rejection::InvalidState, "the mother is not pregnant");
        }
        if (pregnancy->due > world.today()) {
            return reject(Rejection::InvalidState, "the child is not due yet");
        }
        if (static_cast<std::uint8_t>(c.outcome) >= kBirthOutcomeCount) {
            return reject(Rejection::InvalidArgument, "unknown birth outcome");
        }
        if ((pregnancy->end == PregnancyEnd::Miscarriage) != (c.outcome == BirthOutcome::Miscarriage)) {
            return reject(Rejection::InvalidArgument, "the outcome does not match the pregnancy");
        }
        if (c.outcome == BirthOutcome::Live) {
            if (!world.can_create_character()) {
                return reject(Rejection::InvalidState, "the character table is full");
            }
            CharacterInit init = c.newborn;  // checked like CreatePerson, as it will be created
            init.birth_date = world.today();
            init.father = CharacterId();
            init.mother = CharacterId();
            return check_person(init, true);
        }
        return accept();
    }

    Result<void, CommandError> operator()(const cmd::SetEducation& c) const {
        if (!world.dynasty_mode()) {
            return reject(Rejection::InvalidState, "education needs dynasty mode");
        }
        if (!world.is_alive(c.child)) {
            return reject(Rejection::UnknownEntity, "the child does not exist or is dead");
        }
        const CharacterTable& t = world.characters();
        if (!may_act_for(actor, t.dynasty[c.child.index()])) {
            return reject(Rejection::NotAuthorized, "the actor does not raise this child");
        }
        if (age_years(t.birth_date[c.child.index()], world.today()) >= kComingOfAgeYears) {
            return reject(Rejection::InvalidState, "the child is already of age");
        }
        if (c.focus < 1 || c.focus > kEducationFocusCount) {
            return reject(Rejection::InvalidArgument, "the education focus must be 1...5");
        }
        if (c.tutor.valid()) {
            if (!world.is_alive(c.tutor)) {
                return reject(Rejection::UnknownEntity, "the tutor does not exist or is dead");
            }
            if (c.tutor == c.child) {
                return reject(Rejection::InvalidArgument, "a child cannot be its own tutor");
            }
            if (age_years(t.birth_date[c.tutor.index()], world.today()) < kComingOfAgeYears) {
                return reject(Rejection::InvalidState, "the tutor must be of age");
            }
        }
        return accept();
    }

    Result<void, CommandError> operator()(const cmd::ComeOfAge& c) const {
        if (actor.valid()) {
            return reject(Rejection::NotAuthorized, "only the system may let a character come of age");
        }
        if (!world.dynasty_mode()) {
            return reject(Rejection::InvalidState, "coming of age needs dynasty mode");
        }
        if (!world.is_alive(c.character)) {
            return reject(Rejection::UnknownEntity, "the character does not exist or is dead");
        }
        if (age_years(world.characters().birth_date[c.character.index()], world.today()) <
            kComingOfAgeYears) {
            return reject(Rejection::InvalidState, "the character is not 16 yet");
        }
        if (c.bonus < kZeroFixed || c.bonus > kSkillMax) {
            return reject(Rejection::InvalidArgument, "the skill bonus must be within 0..20");
        }
        if (c.trait != 0) {
            if (traits == nullptr) {
                return reject(Rejection::InvalidState, "an education trait needs a trait catalogue");
            }
            return trait_verdict(check_grant_trait(world, *traits, c.character, c.trait));
        }
        return accept();
    }

    Result<void, CommandError> trait_command() const {
        if (actor.valid()) {
            return reject(Rejection::NotAuthorized, "only the system may change traits directly");
        }
        if (!world.dynasty_mode() || traits == nullptr) {
            return reject(Rejection::InvalidState, "trait commands need dynasty mode and a trait catalogue");
        }
        return accept();
    }
    Result<void, CommandError> operator()(const cmd::GrantTrait& c) const {
        if (actor == kDeveloperActor && content.developer_mode) {
            if (!world.dynasty_mode() || traits == nullptr) {
                return reject(Rejection::InvalidState,
                              "trait commands need dynasty mode and a trait catalogue");
            }
            return trait_verdict(check_grant_trait(world, *traits, c.character, c.trait));
        }
        const auto allowed = trait_command();
        return allowed ? trait_verdict(check_grant_trait(world, *traits, c.character, c.trait)) : allowed;
    }
    Result<void, CommandError> operator()(const cmd::RevokeTrait& c) const {
        const auto allowed = trait_command();
        return allowed ? trait_verdict(check_revoke_trait(world, *traits, c.character, c.trait)) : allowed;
    }

    Result<void, CommandError> operator()(const cmd::Marry& c) const {
        return roster::validate(world, actor, c, content);
    }

    Result<void, CommandError> operator()(const cmd::EndMarriage& c) const {
        if (actor.valid()) {
            return reject(Rejection::NotAuthorized, "only the system may end a marriage");
        }
        if (!world.dynasty_mode()) {
            return reject(Rejection::InvalidState, "marriages need dynasty mode");
        }
        if (!world.is_alive(c.a)) {
            return reject(Rejection::UnknownEntity, "unknown or dead character");
        }
        if (static_cast<std::uint8_t>(c.reason) >= kMarriageEndCount) {
            return reject(Rejection::InvalidArgument, "unknown reason to end a marriage");
        }
        if (!world.is_alive(world.characters().spouse[c.a.index()])) {
            return reject(Rejection::InvalidState, "the character is not married");
        }
        return accept();
    }

    Result<void, CommandError> operator()(const cmd::Die& c) const {
        if (actor.valid()) {
            return reject(Rejection::NotAuthorized, "only the system may let a character die");
        }
        if (!world.dynasty_mode()) {
            return reject(Rejection::InvalidState, "Die needs dynasty mode (use KillCharacter in E1 mode)");
        }
        if (!world.exists(c.character)) {
            return reject(Rejection::UnknownEntity, "unknown character");
        }
        if (!world.is_alive(c.character)) {
            return reject(Rejection::InvalidState, "the character is already dead");
        }
        if (c.cause == CauseOfDeath::None || static_cast<std::uint8_t>(c.cause) >= kCauseOfDeathCount) {
            return reject(Rejection::InvalidArgument, "unknown cause of death");
        }
        if (world.characters().birth_date[c.character.index()] > world.today()) {
            return reject(Rejection::InvalidState, "the character is not born yet");
        }
        return accept();
    }

    Result<void, CommandError> operator()(const cmd::PlanDeath& c) const {
        if (actor.valid()) {
            return reject(Rejection::NotAuthorized, "only the system may plan a death");
        }
        if (!world.dynasty_mode()) {
            return reject(Rejection::InvalidState, "PlanDeath needs dynasty mode");
        }
        if (!world.exists(c.character)) {
            return reject(Rejection::UnknownEntity, "unknown character");
        }
        if (!world.is_alive(c.character)) {
            return reject(Rejection::InvalidState, "the character is already dead");
        }
        if (!planned_death_is_valid(world.characters().birth_date[c.character.index()], c.date)) {
            return reject(Rejection::InvalidArgument, "invalid planned death date");
        }
        return accept();
    }

    Result<void, CommandError> operator()(const cmd::RecordChronicle& c) const {
        if (actor.valid()) {
            return reject(Rejection::NotAuthorized, "only the system may write a chronicle note");
        }
        if (!world.dynasty_mode() || !is_sane_date(world.today())) {
            return reject(Rejection::InvalidState, "RecordChronicle needs dynasty mode and a valid date");
        }
        if (c.kind != ChronicleKind::Note) {
            return reject(Rejection::InvalidArgument, "RecordChronicle accepts editorial notes only");
        }
        if (!world.exists(c.dynasty) || (c.a.valid() && !world.exists(c.a)) ||
            (c.b.valid() && !world.exists(c.b))) {
            return reject(Rejection::UnknownEntity, "unknown chronicle dynasty or participant");
        }
        return accept();
    }

    Result<void, CommandError> operator()(const cmd::AdjustOpinion& c) const {
        if (actor.valid()) {
            return reject(Rejection::NotAuthorized, "only the system may adjust an opinion");
        }
        if (!world.dynasty_mode()) {
            return reject(Rejection::InvalidState, "opinions need dynasty mode");
        }
        if (!world.is_alive(c.from) || !world.is_alive(c.to)) {
            return reject(Rejection::UnknownEntity, "unknown or dead character");
        }
        if (c.from == c.to) {
            return reject(Rejection::InvalidArgument, "an opinion needs two different characters");
        }
        return accept();
    }

    Result<void, CommandError> operator()(const cmd::SetFeudLevel& c) const {
        if (actor.valid()) {
            return reject(Rejection::NotAuthorized, "only the system may set a feud level");
        }
        if (!world.dynasty_mode()) {
            return reject(Rejection::InvalidState, "feud levels need dynasty mode");
        }
        if (!world.is_alive(c.holder) || !world.is_alive(c.target)) {
            return reject(Rejection::UnknownEntity, "unknown or dead character");
        }
        if (!world.feud_pair_ok(c.holder, c.target) ||
            !is_known_feud_level(static_cast<std::uint8_t>(c.level)) ||
            !is_known_feud_change(static_cast<std::uint8_t>(c.reason))) {
            return reject(Rejection::InvalidArgument, "invalid feud pair, level or change reason");
        }
        if (c.reason == FeudChange::TruceEnded || c.reason == FeudChange::TruceBroken) {
            const auto* row = world.feud_pair(c.holder, c.target);
            if (row == nullptr || row->truce_until == kNoDate ||
                (c.reason == FeudChange::TruceEnded && row->has_truce(world.today()))) {
                return reject(Rejection::InvalidState, "no matching truce to end");
            }
        }
        return accept();
    }
    Result<void, CommandError> operator()(const cmd::MediateFeud& c) const {
        return validate_relations_command(world, actor, c, content);
    }
    Result<void, CommandError> operator()(const cmd::GiftToMember& c) const {
        return validate_relations_command(world, actor, c, content);
    }

    Result<void, CommandError> operator()(const cmd::AssignProvinceAdministrator& c) const {
        if (!world.economy_present()) {
            return reject(Rejection::InvalidState, "the world has no economy");
        }
        if (!world.exists(c.province)) {
            return reject(Rejection::UnknownEntity, "unknown province");
        }
        if (c.administrator.valid()) {
            if (!world.exists(c.administrator)) {
                return reject(Rejection::UnknownEntity, "unknown character");
            }
            if (!world.is_alive(c.administrator) || world.is_tonsured(c.administrator)) {
                return reject(Rejection::InvalidState, "the character is dead or tonsured");
            }
        }
        const std::size_t p = c.province.index();
        if (actor.valid()) {
            const bool owns = world.economy().provinces.owner_kind[p] ==
                                  static_cast<std::uint8_t>(economy::OwnerKind::Dynasty) &&
                              world.provinces().owner[p] == actor;
            if (!owns) {
                return reject(Rejection::NotAuthorized, "the actor does not own the province");
            }
            if (c.administrator.valid() && world.characters().dynasty[c.administrator.index()] != actor) {
                return reject(Rejection::NotAuthorized,
                              "the administrator must belong to the house of the owner");
            }
        }
        if (world.economy().provinces.administrator[p] == c.administrator) {
            return reject(Rejection::InvalidState, "the province already has this administrator");
        }
        return accept();
    }

    Result<void, CommandError> policy(DynastyId dynasty, std::uint8_t level, std::uint8_t levels) const {
        if (!world.economy_present()) {
            return reject(Rejection::InvalidState, "the world has no economy");
        }
        if (!world.exists(dynasty)) {
            return reject(Rejection::UnknownEntity, "unknown dynasty");
        }
        if (!may_act_for(actor, dynasty)) {
            return reject(Rejection::NotAuthorized, "a dynasty sets only its own policy");
        }
        // Without the number of levels of the rules (0, never set) only the structural limit holds.
        const std::size_t limit = levels != 0 ? levels : economy::kMaxPolicyLevels;
        if (level >= limit) {
            return reject(Rejection::InvalidArgument, "the policy has no such level");
        }
        return accept();
    }
    Result<void, CommandError> operator()(const cmd::SetTaxPolicy& c) const {
        return policy(c.dynasty, c.level, world.economy().meta.tax_levels);
    }
    Result<void, CommandError> operator()(const cmd::SetRecruitPolicy& c) const {
        return policy(c.dynasty, c.level, world.economy().meta.recruit_levels);
    }

    Result<void, CommandError> operator()(const cmd::ConscriptRecruits& c) const {
        if (!world.economy_present()) {
            return reject(Rejection::InvalidState, "the world has no economy");
        }
        if (!world.exists(c.province)) {
            return reject(Rejection::UnknownEntity, "unknown province");
        }
        const std::size_t p = c.province.index();
        const bool held = world.economy().provinces.owner_kind[p] ==
                              static_cast<std::uint8_t>(economy::OwnerKind::Dynasty) &&
                          world.provinces().owner[p].valid();
        if (actor.valid() && !(held && world.provinces().owner[p] == actor)) {
            return reject(Rejection::NotAuthorized, "the actor does not own the province");
        }
        const bool crown =
            !actor.valid() && world.army_enabled() &&
            world.economy().provinces.owner_kind[p] == static_cast<std::uint8_t>(economy::OwnerKind::Crown);
        if (!held && !crown) {
            return reject(Rejection::InvalidState, "no dynasty or enabled crown holds the province");
        }
        if (c.count == 0) {
            return reject(Rejection::InvalidArgument, "nobody to conscript");
        }
        if (c.count > world.economy().provinces.recruit_pool[p]) {
            return reject(Rejection::InvalidState, "more than the recruit pool of the province");
        }
        std::array<std::uint32_t, economy::kGroupCount> size{};
        for (std::size_t g = 0; g < economy::kGroupCount; ++g) {
            size[g] = world.economy().groups.size[p * economy::kGroupCount + g];
        }
        if (c.count > economy::recruit_population(size)) {
            return reject(Rejection::InvalidState, "fewer people in the recruit groups than asked for");
        }
        const std::uint32_t reserve =
            crown ? world.army().meta.crown_manpower
                  : world.economy().dynasties.manpower_reserve[world.provinces().owner[p].index()];
        if (c.count > std::numeric_limits<std::uint32_t>::max() - reserve) {
            return reject(Rejection::InvalidState, "the manpower reserve cannot hold that many");
        }
        return accept();
    }

    /// The verdict of the construction rules as a rejection (the refusal texts are static strings).
    static Result<void, CommandError> construction_verdict(economy::ConstructionRefusal refusal) {
        using economy::ConstructionRefusal;
        const char* text = economy::refusal_text(refusal);
        switch (refusal) {
            case ConstructionRefusal::None:
                return accept();
            case ConstructionRefusal::UnknownProvince:
            case ConstructionRefusal::NoConstruction:
                return reject(Rejection::UnknownEntity, text);
            case ConstructionRefusal::UnknownBuilding:
                return reject(Rejection::InvalidArgument, text);
            case ConstructionRefusal::NotOwner:
            case ConstructionRefusal::NotPayer:
                return reject(Rejection::NotAuthorized, text);
            case ConstructionRefusal::NoEconomy:
            case ConstructionRefusal::NoRules:
            case ConstructionRefusal::NotHeld:
            case ConstructionRefusal::WrongKind:
            case ConstructionRefusal::TooLittleDevelopment:
            case ConstructionRefusal::TooMany:
            case ConstructionRefusal::NoFreeSlot:
            case ConstructionRefusal::NoMoney:
                return reject(Rejection::InvalidState, text);
        }
        return reject(Rejection::InvalidState, text);
    }

    Result<void, CommandError> operator()(const cmd::StartConstruction& c) const {
        if (!world.economy_present()) {
            return construction_verdict(economy::ConstructionRefusal::NoEconomy);
        }
        if (economy == nullptr) {
            return construction_verdict(economy::ConstructionRefusal::NoRules);
        }
        return construction_verdict(
            economy::check_start_construction(world, *economy, actor, c.province, c.building).refusal);
    }

    Result<void, CommandError> operator()(const cmd::CancelConstruction& c) const {
        return construction_verdict(economy::check_cancel_construction(world, actor, c.province, c.slot));
    }

    Result<void, CommandError> operator()(const cmd::TakeLoan& c) const {
        if (!world.economy_present()) {
            return loan_verdict(economy::LoanStatus::NoEconomy);
        }
        if (economy == nullptr) {
            return reject(Rejection::InvalidState, "the simulation has no economy rules");
        }
        if (!actor.valid()) {
            return reject(Rejection::NotAuthorized, "taking a loan requires a borrower dynasty");
        }
        return loan_verdict(economy::check_take_loan(world, economy->loans, actor, c.amount_kop));
    }

    Result<void, CommandError> operator()(const cmd::RepayLoan& c) const {
        if (!world.economy_present()) {
            return loan_verdict(economy::LoanStatus::NoEconomy);
        }
        if (economy == nullptr) {
            return reject(Rejection::InvalidState, "the simulation has no economy rules");
        }
        const auto row = economy::find_loan(world, c.loan_id);
        if (!row) {
            return loan_verdict(economy::LoanStatus::UnknownLoan);
        }
        if (!may_act_for(actor, world.economy().loans.borrower[*row])) {
            return reject(Rejection::NotAuthorized, "only the borrower may repay the loan");
        }
        return loan_verdict(economy::check_repay_loan(world, c.loan_id, c.amount_kop));
    }

    Result<void, CommandError> operator()(const cmd::SetQuota& c) const {
        if (actor.valid()) {
            return reject(Rejection::NotAuthorized, "only the system may impose a quota");
        }
        using economy::QuotaStatus;
        switch (economy::check_set_quota(world, c.dynasty, c.kind, c.amount, c.period_start, c.deadline)) {
            case QuotaStatus::Ok:
                return accept();
            case QuotaStatus::UnknownDynasty:
                return reject(Rejection::UnknownEntity, "unknown dynasty");
            case QuotaStatus::InvalidTerms:
                return reject(Rejection::InvalidArgument, "invalid quota kind, amount or dates");
            case QuotaStatus::Unavailable:
                return reject(Rejection::InvalidState, "the world cannot record a quota");
        }
        return reject(Rejection::InvalidState, "unknown quota status");
    }

    Result<void, CommandError> operator()(const cmd::KillCharacter& c) const {
        if (world.dynasty_mode()) {
            return reject(Rejection::InvalidState, "characters do not disappear in dynasty mode (use Die)");
        }
        if (!world.is_alive(c.character)) {
            return reject(Rejection::UnknownEntity, "unknown or already dead character");
        }
        if (!may_act_for(actor, world.characters().dynasty[c.character.index()])) {
            return reject(Rejection::NotAuthorized, "the actor does not control this character");
        }
        return accept();
    }

    Result<void, CommandError> operator()(const cmd::SetDynastyHead& c) const {
        return roster::validate(world, actor, c, content);
    }

    Result<void, CommandError> standing_change(DynastyId dynasty) const {
        if (actor.valid()) {
            return reject(Rejection::NotAuthorized, "only the system may adjust dynasty standing");
        }
        if (!world.dynasty_mode()) {
            return reject(Rejection::InvalidState, "standing changes need dynasty mode");
        }
        if (!world.exists(dynasty)) {
            return reject(Rejection::UnknownEntity, "unknown dynasty");
        }
        return accept();
    }

    Result<void, CommandError> operator()(const cmd::AdjustUnity& c) const {
        return standing_change(c.dynasty);
    }
    Result<void, CommandError> operator()(const cmd::AdjustPrestige& c) const {
        return standing_change(c.dynasty);
    }
    Result<void, CommandError> operator()(const cmd::AdjustHonorWithReason& c) const {
        return standing_change(c.dynasty);
    }
    Result<void, CommandError> operator()(const cmd::AdjustInfluence& c) const {
        if (actor.valid()) {
            return reject(Rejection::NotAuthorized, "only the system may adjust influence");
        }
        if (!world.dynasty_mode()) {
            return reject(Rejection::InvalidState, "influence changes need dynasty mode");
        }
        if (!world.exists(c.dynasty)) {
            return reject(Rejection::UnknownEntity, "unknown dynasty");
        }
        if (c.delta_x100 == 0 || c.delta_x100 < -kMaxInfluenceX100 || c.delta_x100 > kMaxInfluenceX100 ||
            !is_known_influence_reason(static_cast<std::uint16_t>(c.reason))) {
            return reject(Rejection::InvalidArgument, "invalid influence delta or reason");
        }
        return accept();
    }

    Result<void, CommandError> vital_change(CharacterId character, core::Fixed32 delta) const {
        if (actor.valid()) {
            return reject(Rejection::NotAuthorized, "only the system may adjust skills, health or stress");
        }
        if (!world.dynasty_mode()) {
            return reject(Rejection::InvalidState, "skill, health and stress changes need dynasty mode");
        }
        if (!world.is_alive(character)) {
            return reject(Rejection::UnknownEntity, "unknown or dead character");
        }
        if (delta > cmd::kMaxVitalDelta || delta < -cmd::kMaxVitalDelta) {
            return reject(Rejection::InvalidArgument, "the change is larger than 100 points");
        }
        return accept();
    }
    Result<void, CommandError> operator()(const cmd::AdjustSkill& c) const {
        if (c.skill >= kSkillCount) {
            return reject(Rejection::InvalidArgument, "unknown skill");
        }
        return vital_change(c.character, c.delta);
    }
    Result<void, CommandError> operator()(const cmd::AdjustHealth& c) const {
        return vital_change(c.character, c.delta);
    }
    Result<void, CommandError> operator()(const cmd::AdjustStress& c) const {
        return vital_change(c.character, c.delta);
    }

    // ---- the effects of events over provinces and money (E11-T10) ----
    Result<void, CommandError>
    province_shift(ProvinceId province, core::Fixed32 delta, bool needs_rules = false) const {
        if (actor.valid()) {
            return reject(Rejection::NotAuthorized, "only the system may shift the unrest, control or mood");
        }
        if (!world.economy_present()) {
            return reject(Rejection::InvalidState, "the world has no economy");
        }
        if (needs_rules && economy == nullptr) {
            return reject(Rejection::InvalidState, "the simulation has no economy rules");
        }
        if (!world.exists(province)) {
            return reject(Rejection::UnknownEntity, "unknown province");
        }
        if (delta > cmd::kMaxVitalDelta || delta < -cmd::kMaxVitalDelta) {
            return reject(Rejection::InvalidArgument, "the change is larger than 100 points");
        }
        return accept();
    }
    Result<void, CommandError> operator()(const cmd::AdjustProvinceUnrest& c) const {
        return province_shift(c.province, c.delta, true);
    }
    Result<void, CommandError> operator()(const cmd::AdjustProvinceControl& c) const {
        return province_shift(c.province, c.delta);
    }
    Result<void, CommandError> operator()(const cmd::AdjustGroupMood& c) const {
        if (c.group >= economy::kGroupCount) {
            return reject(Rejection::InvalidArgument, "unknown population group");
        }
        return province_shift(c.province, c.delta);
    }
    Result<void, CommandError> operator()(const cmd::PostEventMoney& c) const {
        if (actor.valid()) {
            return reject(Rejection::NotAuthorized, "only the system may post the money of an event");
        }
        if (!world.economy_present()) {
            return reject(Rejection::InvalidState, "the world has no economy");
        }
        const economy::AccountRef house = economy::AccountRef::of(c.dynasty);
        if (!world.exists(c.dynasty) || !world.resolve_account(house)) {
            return reject(Rejection::UnknownEntity, "unknown house");
        }
        if (c.ledger != economy::LedgerCode::EventExpense && c.ledger != economy::LedgerCode::EventIncome) {
            return reject(Rejection::InvalidArgument, "not a ledger line of an event payment");
        }
        if (c.amount_kop <= 0 || c.amount_kop > economy::kMaxPostingKop) {
            return reject(Rejection::InvalidArgument, "the amount is out of range");
        }
        if (c.ledger == economy::LedgerCode::EventExpense && world.treasury(house) < c.amount_kop) {
            return reject(Rejection::InvalidState, "the house cannot afford the payment");
        }
        return accept();
    }

    // ---- the queue of the player (E11-T12) ----
    [[nodiscard]] Result<void, CommandError> event_command(events::Scope scope, events::EventKey key) const {
        if (actor.valid() && actor != kDeveloperActor) {
            return reject(Rejection::NotAuthorized, "only the system or developer may edit event state");
        }
        if (content.event_set == nullptr) {
            return reject(Rejection::InvalidState, "event systems are disabled");
        }
        if (key == 0) {
            return reject(Rejection::InvalidArgument, "empty event key");
        }
        return world.event_scope_valid(scope) ? accept()
                                              : reject(Rejection::UnknownEntity, "unknown event scope");
    }

    Result<void, CommandError> operator()(const cmd::FireEvent& c) const {
        const auto allowed = event_command(c.scope, c.key);
        if (!allowed) {
            return allowed;
        }
        const events::EventDef* def = content.event_set->find(c.key);
        if (def == nullptr) {
            return reject(Rejection::UnknownEntity, "unknown event");
        }
        if (c.scope.kind != def->scope) {
            return reject(Rejection::InvalidArgument, "wrong root scope kind for event");
        }
        if (c.force && actor != kDeveloperActor) {
            return reject(Rejection::NotAuthorized, "only a developer can force a launch");
        }
        return accept();
    }

    Result<void, CommandError> operator()(const cmd::SetEventFlag& c) const {
        const auto allowed = event_command(c.scope, c.key);
        if (!allowed) {
            return allowed;
        }
        if (c.days > 0 && (c.days > events::kMaxStateDays || !is_sane_date(world.today() + c.days))) {
            return reject(Rejection::InvalidArgument, "invalid flag expiry");
        }
        if (c.days != 0 && world.event_state().flags.size() >= events::kMaxFlags &&
            world.find_event_flag(c.scope, c.key) == nullptr) {
            return reject(Rejection::InvalidState, "flag table is full");
        }
        return accept();
    }

    Result<void, CommandError> operator()(const cmd::SetEventVariable& c) const {
        const auto allowed = event_command(c.scope, c.key);
        if (!allowed) {
            return allowed;
        }
        if (world.event_state().vars.size() >= events::kMaxVars &&
            world.find_event_var(c.scope, c.key) == nullptr) {
            return reject(Rejection::InvalidState, "variable table is full");
        }
        return accept();
    }

    Result<void, CommandError> operator()(const cmd::EventSetReloaded&) const {
        return reject(Rejection::NotAuthorized, "event set reload markers cannot be submitted");
    }

    [[nodiscard]] const events::EventSettings& event_settings() const {
        static const events::EventSettings kDefaults{};
        return events != nullptr ? *events : kDefaults;
    }
    /// The instance waits for the answer of the actor: it exists, belongs to the actor, is Pending.
    Result<void, CommandError> waiting_instance(events::InstanceId id) const {
        const events::Instance* row = world.find_event_instance(id);
        if (row == nullptr) {
            return reject(Rejection::UnknownEntity, "unknown or already resolved event");
        }
        if (!may_act_for(actor, row->recipient)) {
            return reject(Rejection::NotAuthorized, "the event is addressed to another house");
        }
        if (row->state != events::InstanceState::Pending) {
            return reject(Rejection::InvalidState, "the event does not wait for a choice");
        }
        return accept();
    }
    Result<void, CommandError> operator()(const cmd::ChooseEventOption& c) const {
        auto verdict = waiting_instance(c.instance);
        if (!verdict.has_value()) {
            return verdict;
        }
        const events::Instance* row = world.find_event_instance(c.instance);
        if (c.option >= 8 || (row->avail_mask & (1U << c.option)) == 0) {
            return reject(Rejection::InvalidArgument, "the option is not available");
        }
        return accept();
    }
    Result<void, CommandError> operator()(const cmd::DeferEvent& c) const {
        auto verdict = waiting_instance(c.instance);
        if (!verdict.has_value()) {
            return verdict;
        }
        const events::EventSettings& settings = event_settings();
        if (settings.defer_days <= 0 ||
            world.find_event_instance(c.instance)->defer_count >= std::min(settings.defer_max, 255)) {
            return reject(Rejection::InvalidState, "the event cannot be deferred again");
        }
        return accept();
    }
    Result<void, CommandError> operator()(const cmd::AcknowledgeJournal& c) const {
        const events::Meta& meta = world.event_state().meta;
        if (!game::is_player(world, actor)) {
            return reject(Rejection::NotAuthorized,
                          "only the receiving player may acknowledge notifications");
        }
        if (c.up_to_seq >= meta.next_journal_seq) {
            return reject(Rejection::InvalidArgument, "the journal sequence has not been issued");
        }
        return accept();
    }
    Result<void, CommandError> operator()(const cmd::SetEventSettings& c) const {
        if (c.frequency_permille == 0 || c.frequency_permille > events::kMaxFrequencyPermille) {
            return reject(Rejection::InvalidArgument, "the frequency is out of range");
        }
        if (events != nullptr && !events->frequency_choices.empty() &&
            std::ranges::find(events->frequency_choices, std::int32_t{c.frequency_permille}) ==
                events->frequency_choices.end()) {
            return reject(Rejection::InvalidArgument, "the frequency is not one of the choices");
        }
        if (c.anchors_enabled > 1) {
            return reject(Rejection::InvalidArgument, "anchors must be 0 or 1");
        }
        if (c.player_count != 0 || std::ranges::any_of(c.players, [](DynastyId d) { return d.valid(); })) {
            // E30-T03 (game-start-model.md section 6.5): GameSetup names the player, the list stays empty.
            constexpr auto code = static_cast<std::uint16_t>(game::GameDenial::PlayerListMoved);
            return Result<void, CommandError>::err(
                {Rejection::InvalidArgument, "the players are set by GameSetup", code});
        }
        if (actor.valid() && !game::is_player(world, actor)) {
            return reject(Rejection::NotAuthorized, "only the system or the player may change the settings");
        }
        return accept();
    }

    Result<void, CommandError> operator()(const cmd::AdjustHonor& c) const {
        if (actor.valid()) {
            return reject(Rejection::NotAuthorized, "only the system may adjust honor directly");
        }
        if (!world.exists(c.dynasty)) {
            return reject(Rejection::UnknownEntity, "unknown dynasty");
        }
        return accept();
    }
};

std::array<bool, ai::kLastGoalKind + 1> current_ai_goals(const World& world, DynastyId dynasty) {
    std::array<bool, ai::kLastGoalKind + 1> current{};
    for (const auto& goal : world.ai_goals_of(dynasty)) {
        if ((goal.flags & ai::kGoalCurrent) != 0)
            current[static_cast<std::uint8_t>(goal.goal)] = true;
    }
    return current;
}

struct Applier {
    void operator()(const army::ArmyCommand auto& c) const {
        using T = std::decay_t<decltype(c)>;
        if constexpr (std::same_as<T, cmd::SetFrontState>) {
            if (command_changes && c.kind == cmd::FrontStep::State) {
                if (const auto* row = world.find_front(c.front); row && c.state != row->state)
                    record(FrontStateChange{0, static_cast<std::uint8_t>(row->state)},
                           &CommandChanges::front_state_changes);
            }
        }
        // Only accepted operations capable of breaking the garrison need its previous state.
        // A march, a merger or a failed order can never produce a political shock.
        std::optional<army::GuardSummary> guard;
        bool lost_battle = false;
        if constexpr (std::same_as<T, cmd::ApplyArmyAttrition> || std::same_as<T, cmd::DisbandArmy> ||
                      std::same_as<T, cmd::ResolveBattle> || std::same_as<T, cmd::AdvanceSiege>) {
            if (command_changes && world.crisis().realm.enabled && world.army().meta.capital.valid()) {
                const auto capital = world.army().meta.capital;
                bool at_capital = false;
                if constexpr (std::same_as<T, cmd::ResolveBattle>) {
                    at_capital = c.report && c.report->province == capital;
                    if (at_capital) {
                        const auto loser = c.report->sides[c.report->winner_side == 0 ? 1 : 0].army;
                        const auto* unit = world.find_army(loser);
                        lost_battle = unit && army::is_capital_guard(world, *unit);
                    }
                } else if constexpr (std::same_as<T, cmd::DisbandArmy>) {
                    const auto* unit = world.find_army(c.army);
                    at_capital = unit && army::is_capital_guard(world, *unit);
                } else {
                    at_capital = c.province == capital;
                }
                if (at_capital)
                    guard = army::summarize_guard(world);
            }
        }
        std::optional<army::Siege> before;
        DynastyId holder;
        std::uint8_t end_kind = 0;
        if (command_changes && !world.army().sieges.empty()) {
            ProvinceId province;
            if constexpr (std::same_as<T, cmd::AdvanceSiege>) {
                province = c.province;
                end_kind = static_cast<std::uint8_t>(c.end_kind);
            } else if constexpr (std::same_as<T, cmd::ResolveBattle>) {
                if (c.report && c.report->kind == army::BattleKind::Relief) {
                    province = c.report->province;
                    end_kind = static_cast<std::uint8_t>(cmd::SiegeEnd::Relief);
                }
            } else if constexpr (std::same_as<T, cmd::ApplyArmyAttrition>) {
                province = c.province;
                end_kind = static_cast<std::uint8_t>(cmd::SiegeEnd::Abandoned);
            } else if constexpr (std::same_as<T, cmd::DisbandArmy>) {
                if (const auto* unit = world.find_army(c.army)) {
                    province = unit->province;
                    end_kind = static_cast<std::uint8_t>(cmd::SiegeEnd::Abandoned);
                }
            }
            if (end_kind != 0) {
                if (const auto* siege = world.find_siege_at(province)) {
                    before = *siege;
                    const auto* fort = world.find_fortress(province);
                    if (fort && fort->holder == army::FortHolder::Owner)
                        holder = events::recipient_of(
                            world, events::Scope::make(events::ScopeKind::Province, province.value()));
                }
            }
        }
        if constexpr (std::same_as<T, cmd::ResolveBattle> || std::same_as<T, cmd::ApplyArmyAttrition> ||
                      std::same_as<T, cmd::DisbandArmy>) {
            army::RebelLosses losses;
            if (command_changes)
                losses.capture(world, c);
            army::apply_command(world, c, content, {command_changes, command_index});
            if (command_changes)
                losses.publish(world, *command_changes, command_index);
        } else if constexpr (std::same_as<T, cmd::SetFrontState> || std::same_as<T, cmd::AdvanceSiege>) {
            army::apply_command(world, c, content, {command_changes, command_index});
        } else if constexpr (std::same_as<T, cmd::RaiseArmy> || std::same_as<T, cmd::SpawnInsurgents>) {
            const auto created = world.army().meta.next_army_id;
            army::apply_command(world, c, content);
            if (command_changes) {
                if (const auto* row = world.find_army(created))
                    army::UnitJournal{command_changes, command_index}.raised(*row);
            }
        } else {
            army::apply_command(world, c, content);
        }
        if (guard && guard->present) {
            const auto after = army::summarize_guard(world);
            if (lost_battle || !after.present)
                record(GuardChange{0, GuardChange::Kind::Defeated}, &CommandChanges::guard_changes);
            else if (!guard->unreliable && after.unreliable)
                record(GuardChange{0, GuardChange::Kind::Unreliable}, &CommandChanges::guard_changes);
        }
        if (before && !world.find_siege(before->id)) {
            const auto besieger =
                before->besieger_kind == army::OwnerKind::Dynasty ? before->besieger : DynastyId{};
            record(SiegeEndChange{0, before->province, besieger, holder, end_kind},
                   &CommandChanges::siege_ends);
        }
    }
    World& world;
    DynastyId actor;
    const TraitCatalog* traits;
    const economy::EconomyRules* economy;
    const MarriageRules* marriage;
    const FaithPolicy* faith;
    const SuccessionRules* succession;
    const events::EventSettings* events;
    const CommandContent& content;
    CommandChanges* command_changes;
    std::size_t command_index;

    template <class Change>
    void record(Change change, std::vector<Change> CommandChanges::* journal) const {
        if (command_changes != nullptr) {
            change.command_index = command_index - command_changes->begin;
            (command_changes->*journal).push_back(change);
        }
    }
    void operator()(const cmd::StepArmy& step) const {
        if (command_changes && step.kind == cmd::ArmyStepKind::Arrive) {
            const auto from = world.find_army(step.army)->province;
            army::apply_command(world, step, content);
            // An edge whose access closed en route sends the army back to its starting bank.
            if (world.find_army(step.army)->province != from)
                record(ArmyArrival{0, step.army, from}, &CommandChanges::arrivals);
            return;
        }
        army::apply_command(world, step, content);
    }
    void operator()(const ai::FrameworkCommand auto& c) const { ai::apply_command(world, c, content); }
    void operator()(const cmd::AgentDeliberated& c) const {
        if (command_changes == nullptr) {
            ai::apply_command(world, c, content);
            return;
        }
        const auto previous = current_ai_goals(world, c.dynasty);
        ai::apply_command(world, c, content);
        const auto current = current_ai_goals(world, c.dynasty);
        std::uint8_t old = 1;
        for (std::uint8_t goal = 1; goal <= ai::kLastGoalKind; ++goal) {
            if (!current[goal] || previous[goal])
                continue;
            // Pair new and departed goals by GoalKind. An additional current goal has no predecessor.
            while (old <= ai::kLastGoalKind && (!previous[old] || current[old]))
                ++old;
            const auto replaced = old <= ai::kLastGoalKind ? old++ : std::uint8_t{0};
            record(AiChange{0, c.dynasty, {}, replaced, goal}, &CommandChanges::ai);
        }
    }
    void operator()(const cmd::SetAgentTier& c) const {
        if (command_changes == nullptr) {
            ai::apply_command(world, c, content);
            return;
        }
        const auto previous = world.find_ai_agent(c.dynasty)->tier;
        ai::apply_command(world, c, content);
        const auto current = world.find_ai_agent(c.dynasty)->tier;
        if (previous != current)
            record(AiChange{0, c.dynasty, {}, previous, current}, &CommandChanges::ai);
    }
    void operator()(const cmd::ConfigureAgent& c) const {
        if (command_changes == nullptr) {
            ai::apply_command(world, c, content);
            return;
        }
        const auto* agent = world.find_ai_agent(c.dynasty);
        const auto previous = agent ? static_cast<std::uint8_t>(agent->archetype) : std::uint8_t{0};
        const auto head = world.dynasties().head[c.dynasty.index()];
        ai::apply_command(world, c, content);
        agent = world.find_ai_agent(c.dynasty);
        if (previous != 0 && agent != nullptr) {
            const auto current = static_cast<std::uint8_t>(agent->archetype);
            if (previous != current)
                record(AiChange{0, c.dynasty, head, previous, current}, &CommandChanges::ai);
        }
    }
    template <PlotCommand T>
    void operator()(const T& c) const {
        if constexpr (std::same_as<T, cmd::StartPlot>) {
            record(
                PlotChange{
                    0, actor, c.organizer_char, c.candidate, c.target, world.crisis().realm.next_plot_id},
                &CommandChanges::plots);
        } else if constexpr (std::same_as<T, cmd::JoinPlot> || std::same_as<T, cmd::LeavePlot>) {
            if (command_changes) {
                const auto& plot = *world.find_crisis_plot(c.plot);
                record(PlotChange{0, plot.organizer, c.character, plot.candidate, plot.target, plot.id},
                       &CommandChanges::plots);
            }
        }
        crisis::apply_plot_command(world, actor, c, content);
    }
    void operator()(const cmd::PressClaim& c) const { crisis::apply_claim(world, actor, c, content); }
    void operator()(const cmd::WithdrawClaim& c) const { crisis::apply_claim(world, actor, c, content); }
    void operator()(const cmd::SupportClaim& c) const { crisis::apply_claim(world, actor, c, content); }
    void operator()(const cmd::TransferThrone& c) const { crisis::apply_transfer(world, c, content); }
    void operator()(const cmd::SetRealmState& c) const {
        if (c.kind == cmd::SetRealmState::kIllness)
            crisis::apply_illness(world, c);
        else
            crisis::apply_realm_command(world, c);
    }
    template <class T>
    void apply_religious_order(const T& c) const {
        if (!command_changes) {
            religion::apply_command(world, c, content);
            return;
        }
        const auto cursor = world.religion().meta.log_seq;
        bool track_metrics = std::same_as<T, cmd::AdvanceChurchHead>;
        // Individual Delta orders already emit their own Metric entries.
        if constexpr (std::same_as<T, cmd::AdjustChurchState>)
            track_metrics = c.kind == cmd::AdjustChurchState::kMonthly;
        const auto previous =
            track_metrics ? religion::church_metrics(world.religion().church) : religion::ChurchMetrics{};
        religion::apply_command(world, c, content);
        auto& changes = command_changes->religion_changes;
        if (cursor != world.religion().meta.log_seq)
            religion::append_event_rows(changes, world, cursor);
        if (track_metrics)
            religion::append_metric_events(changes, world, previous, religion::rules_for(content));
    }
    void operator()(const cmd::SetFaithStance& c) const { apply_religious_order(c); }
    void operator()(const cmd::DonateToChurch& c) const { apply_religious_order(c); }
    void operator()(const cmd::AdjustChurchFavor& c) const { apply_religious_order(c); }
    void operator()(const cmd::ApplyFaithStance& c) const { apply_religious_order(c); }
    void operator()(const cmd::AdjustFaithShare& c) const { apply_religious_order(c); }
    void operator()(const cmd::SetChurchPolicy& c) const { apply_religious_order(c); }
    void operator()(const cmd::AdjustChurchState& c) const { apply_religious_order(c); }
    void operator()(const cmd::AdvanceChurchHead& c) const { apply_religious_order(c); }
    void operator()(const cmd::AdjustSuspicion& c) const {
        const auto step = crisis::suspicion_after(world, c.dynasty, c.delta_x100, content.crisis->balance);
        PAT_VERIFY(world.set_crisis_suspicion(step.row));
        if (step.crossed != 0)
            record(InvestigationChange{0, c.dynasty, {}, {}, 0, step.threshold},
                   &CommandChanges::investigations);
    }
    void operator()(const cmd::Denounce& c) const {
        crisis::file_report(world, actor, c, content.crisis->balance);
    }
    void operator()(const cmd::ResolveDenunciation& c) const { crisis::close_report(world, c); }
    void operator()(const cmd::SetCrisisPhase& c) const { crisis::apply_phase(world, c); }
    void operator()(const cmd::SetEmperorAgenda& c) const {
        crisis::apply_realm_command(world, c, *content.crisis);
    }
    void operator()(const cmd::SetGuardControl& c) const { crisis::apply_realm_command(world, c); }
    void operator()(const cmd::SetRealmInput& c) const { crisis::apply_realm_command(world, c); }
    void operator()(const cmd::SetStance& c) const { crisis::apply_realm_command(world, c); }
    void operator()(const OfficeCommand auto& c) const {
        record(apply_office_command(world, actor, c, content), &CommandChanges::offices);
    }
    void operator()(const cmd::OpenVacancy& c) const { apply_vacancy_command(world, c, *content.court); }
    void operator()(const cmd::EndDisgrace& c) const { apply_end_disgrace(world, c, content); }
    void operator()(const PetitionCommand auto& c) const { apply_petition_command(world, actor, c, content); }
    void operator()(const cmd::DecideAppointment& c) const {
        if (auto change = apply_appointment_command(world, c, content))
            record(*change, &CommandChanges::offices);
    }
    void operator()(const cmd::HireServant& c) const {
        record(apply_servant_command(world, actor, c, content), &CommandChanges::servants);
    }
    void operator()(const cmd::FireServant& c) const {
        record(apply_servant_command(world, c), &CommandChanges::servants);
    }
    void operator()(const cmd::AdjustServantLoyalty& c) const { apply_servant_command(world, c); }
    void operator()(const cmd::AdjustRelation& c) const {
        diplomacy::apply_adjust_relation(world, diplomacy_or_default(content), actor, c);
    }
    void operator()(const cmd::SetServantMarket& c) const {
        PAT_VERIFY(world.set_court_market(c.month, c.seed));
    }
    void operator()(const FavorCommand auto& c) const {
        const auto crossed = apply_favor_command(world, c, *content.court);
        if (crossed != 0) {
            record(FavorChange{.dynasty = c.dynasty, .crossed = crossed}, &CommandChanges::favor);
        }
    }
    void operator()(const cmd::AssignParty& c) const { apply_party_command(world, c); }

    void operator()(const cmd::SendMarriageEnvoy& c) const {
        (void)send_marriage_envoy(
            world, rules_or_default(marriage), actor, c.groom, c.bride, c.dispensation != 0, faith);
    }
    void operator()(const cmd::WithdrawMarriageEnvoy& c) const {
        withdraw_marriage_envoy(world, rules_or_default(marriage), c.negotiation);
    }
    void operator()(const cmd::RespondMarriage& c) const {
        respond_marriage(world, rules_or_default(marriage), c, faith);
    }

    void operator()(const cmd::Betroth& c) const { apply_betroth(world, rules_or_default(marriage), c); }
    void operator()(const cmd::BreakBetrothal& c) const {
        apply_break_betrothal(world, rules_or_default(marriage), actor, c);
    }
    void operator()(const cmd::SetHeir& c) const { roster::apply(world, actor, c, content); }
    void operator()(const cmd::ChangeSuccessionLaw& c) const {
        apply_succession_command(world, succession_or_default(succession), actor, c, content.relations);
    }
    void operator()(const cmd::OpenSuccessionDispute& c) const {
        apply_succession_step(world, succession_or_default(succession), c);
    }
    void operator()(const cmd::Succeed& c) const {
        apply_succession_step(world, succession_or_default(succession), c);
    }
    void operator()(const cmd::ResolveSuccessionDispute& c) const {
        apply_succession_step(world, succession_or_default(succession), c);
    }
    void operator()(const cmd::AssignRegent& c) const {
        apply_regency_command(world, succession_or_default(succession), c);
    }
    void operator()(const cmd::DismissRegent& c) const {
        apply_regency_command(world, succession_or_default(succession), c);
    }
    void operator()(const cmd::RegencyCheck& c) const {
        apply_regency_command(world, succession_or_default(succession), c);
    }
    void operator()(const cmd::Disown& c) const {
        apply_succession_command(world, succession_or_default(succession), actor, c);
    }
    void operator()(const cmd::GrantLand& c) const {
        apply_succession_command(world, succession_or_default(succession), actor, c, content.relations);
    }
    void operator()(const cmd::PartitionEstate& c) const {
        apply_estate_partition(world, succession_or_default(succession), c);
    }
    void operator()(const cmd::Tonsure& c) const {
        apply_tonsure(world, rules_or_default(marriage), actor, c);
    }
    void operator()(const cmd::Wed& c) const {
        DynastyId recipient;
        if (command_changes != nullptr && content.religion != nullptr && world.religion_enabled()) {
            if (const auto* betrothal = world.find_family_betrothal(c.betrothal)) {
                recipient =
                    religion::mixed_marriage_recipient(world, betrothal->groom_house, betrothal->bride_house);
            }
        }
        const auto next_marriage = world.family().next_marriage_id;
        apply_wed(world, rules_or_default(marriage), c, content.relations);
        if (recipient.valid() && world.family().next_marriage_id != next_marriage) {
            record(MixedMarriageChange{.recipient = recipient}, &CommandChanges::mixed_marriages);
        }
    }
    void operator()(const cmd::SettleWidowhood& c) const {
        apply_settle_widowhood(world, rules_or_default(marriage), c);
    }
    void operator()(const cmd::AssignGodparents& c) const { apply_assign_godparents(world, c); }

    void operator()(const cmd::GrantTrait& c) const {
        if (traits != nullptr) {
            (void)grant_trait(world, *traits, c.character, c.trait);
        }
    }
    void operator()(const cmd::RevokeTrait& c) const {
        if (traits != nullptr) {
            (void)revoke_trait(world, *traits, c.character, c.trait);
        }
    }

    void operator()(const cmd::FoundDynasty& c) const { game::apply_start(world, c, *content.founding); }
    void operator()(const cmd::SetPlayerDynasty& c) const { game::apply_start(world, c, *content.founding); }
    void operator()(const cmd::SetGoal& c) const { game::apply_goal(world, c, content); }
    void operator()(const cmd::ChangeGoal& c) const { game::apply_goal(world, c, content); }
    void operator()(const cmd::EndGame& c) const { game::apply_goal(world, c, content); }
    void operator()(const cmd::ResolveGoal& c) const { game::apply_goal(world, c, content); }
    void operator()(const cmd::RecordKeyDecision&) const {
        (void)world.commit_decision_receipt(*content.key_decision);
    }
    void operator()(const cmd::SetProvinceOwner& c) const {
        world.set_province_owner(c.province, c.new_owner);
    }
    void operator()(const cmd::CreateCharacter& c) const {
        CharacterInit init;
        init.dynasty = c.dynasty;
        init.birth_date = c.birth_date;
        init.sex = c.sex;
        init.father = c.father;
        init.mother = c.mother;
        (void)world.create_character(init);
    }
    void operator()(const cmd::KillCharacter& c) const { (void)world.destroy_character(c.character); }
    void operator()(const cmd::SetDynastyHead& c) const { roster::apply(world, actor, c, content); }
    void operator()(const cmd::AdjustHonor& c) const { world.add_honor(c.dynasty, c.delta); }
    void operator()(const cmd::AdjustUnity& c) const { world.add_unity(c.dynasty, c.delta, c.reason); }
    void operator()(const cmd::AdjustPrestige& c) const { world.add_prestige(c.dynasty, c.delta, c.reason); }
    void operator()(const cmd::AdjustHonorWithReason& c) const {
        world.add_honor(c.dynasty, c.delta, c.reason);
    }
    void operator()(const cmd::AdjustInfluence& c) const {
        (void)world.add_influence(c.dynasty, c.delta_x100, c.reason);
    }

    void operator()(const cmd::CreatePerson& c) const { roster::apply(world, actor, c, content); }
    void operator()(const cmd::Conceive& c) const {
        (void)world.begin_pregnancy({c.mother, c.father, c.conceived, c.due, c.end, c.legitimacy});
    }
    void operator()(const cmd::Birth& c) const {
        const auto pregnancy = world.end_pregnancy(c.mother);
        if (pregnancy && c.outcome == BirthOutcome::Live) {
            CharacterInit init = c.newborn;
            init.birth_date = world.today();
            init.father = pregnancy->father;
            init.mother = c.mother;
            init.legitimacy = pregnancy->legitimacy;
            (void)world.create_character(init);
        }
    }
    void operator()(const cmd::SetEducation& c) const {
        const CharacterTable& t = world.characters();
        const std::size_t i = c.child.index();
        const std::uint8_t level = t.education_focus[i] == c.focus ? t.education_level[i] : 0;
        (void)world.set_character_education(c.child, Education{c.focus, c.tutor, level});
    }
    void operator()(const cmd::ComeOfAge& c) const {
        const CharacterTable& t = world.characters();
        const std::size_t i = c.character.index();
        const std::uint8_t focus = t.education_focus[i];
        if (focus != 0) {
            const auto skill = static_cast<Skill>(focus - 1);
            world.set_character_skill(c.character, skill, t.skills[i][focus - 1] + c.bonus);
        }
        if (c.trait != 0 && traits != nullptr) {
            (void)grant_trait(world, *traits, c.character, c.trait);
        }
        // The education is over: the tutor goes, the focus and the level stay as the record.
        (void)world.set_character_education(c.character,
                                            Education{focus, CharacterId(), t.education_level[i]});
        const DynastyId dynasty = t.dynasty[i];
        if (dynasty.valid()) {
            (void)world.record_chronicle_note(dynasty, c.character, CharacterId(), kNoteComeOfAge);
        }
    }
    void operator()(const cmd::Die& c) const { (void)world.die(c.character, c.cause, succession != nullptr); }
    void operator()(const cmd::PlanDeath& c) const {
        (void)world.set_character_planned_death(c.character, c.date);
    }
    void operator()(const cmd::RecordChronicle& c) const {
        (void)world.record_chronicle_note(c.dynasty, c.a, c.b, c.param);
    }
    void operator()(const cmd::AdjustOpinion& c) const {
        if (content.relations != nullptr && c.reason == relations::kDefiedHead) {
            relations::apply_defied_head(world, *content.relations, c.from, c.to, c.delta);
            return;
        }
        (void)world.add_opinion(c.from, c.to, c.delta, c.reason);
    }
    void operator()(const cmd::SetFeudLevel& c) const {
        const auto directed = world.feud_level(c.holder, c.target);
        const auto before = world.feud_effective_level(c.holder, c.target);
        if (!world.set_feud_level(c.holder, c.target, c.level, world.today())) {
            return;  // A full table can refuse its weakest pair.
        }
        if (c.reason == FeudChange::TruceEnded || c.reason == FeudChange::TruceBroken) {
            PAT_VERIFY(world.begin_truce(c.holder, c.target, kNoDate));
        }
        const auto house = world.characters().dynasty[c.holder.index()];
        if (directed != c.level)
            record(FeudEventChange{.house = house, .previous = directed}, &CommandChanges::feuds);
        const auto after = world.feud_effective_level(c.holder, c.target);
        if (before != after && (before == FeudLevel::Feud || after == FeudLevel::Feud)) {
            const auto note = after == FeudLevel::Feud ? kNoteFeudBegan : kNoteFeudEnded;
            PAT_VERIFY(world.record_chronicle_note(house, c.holder, c.target, note));
        }
    }
    void operator()(const cmd::MediateFeud& c) const {
        const auto mediator = apply_relations_command(world, actor, c, content);
        record(FeudEventChange{.house = actor, .mediator = mediator}, &CommandChanges::feuds);
    }
    void operator()(const cmd::GiftToMember& c) const { apply_relations_command(world, actor, c, content); }
    void operator()(const cmd::AdjustSkill& c) const {
        const auto skill = static_cast<Skill>(c.skill);
        world.set_character_skill(
            c.character, skill, world.characters().skills[c.character.index()][c.skill] + c.delta);
    }
    void operator()(const cmd::AdjustHealth& c) const {
        world.set_character_health(c.character, world.characters().health[c.character.index()] + c.delta);
    }
    void operator()(const cmd::AdjustStress& c) const {
        world.set_character_stress(c.character, world.characters().stress[c.character.index()] + c.delta);
    }
    void operator()(const cmd::PostEventMoney& c) const {
        // One transfer of the pair EventExpense -> EventIncome between the house and the crown.
        const economy::AccountRef house = economy::AccountRef::of(c.dynasty);
        const bool pays = c.ledger == economy::LedgerCode::EventExpense;
        (void)world.transfer(pays ? house : economy::AccountRef::crown(),
                             pays ? economy::AccountRef::crown() : house,
                             economy::LedgerCode::EventExpense,
                             economy::LedgerCode::EventIncome,
                             c.amount_kop);
    }
    void operator()(const cmd::AdjustProvinceUnrest& c) const {
        if (economy != nullptr) {
            (void)economy::shift_province_unrest(world, *economy, c.province, c.delta);
        }
    }
    void operator()(const cmd::AdjustProvinceControl& c) const {
        (void)economy::shift_province_control(world, c.province, c.delta);
    }
    void operator()(const cmd::AdjustGroupMood& c) const {
        (void)economy::shift_group_mood(world, c.province, static_cast<economy::Group>(c.group), c.delta);
    }
    void operator()(const cmd::ChooseEventOption& c) const {
        events::Instance row = *world.find_event_instance(c.instance);
        row.state = events::InstanceState::Chosen;
        row.option = c.option;
        (void)world.update_event_instance(row);
    }
    void operator()(const cmd::DeferEvent& c) const {
        static const events::EventSettings kDefaults{};
        const events::EventSettings& settings = events != nullptr ? *events : kDefaults;
        events::Instance row = *world.find_event_instance(c.instance);
        row.state = events::InstanceState::Deferred;
        row.defer_until = world.today() + settings.defer_days;
        ++row.defer_count;
        (void)world.update_event_instance(row);
    }
    void operator()(const cmd::AcknowledgeJournal& c) const {
        world.acknowledge_event_journal(actor, c.up_to_seq);
    }
    void operator()(const cmd::FireEvent&) const {}  // the dispatcher consumes the accepted command
    void operator()(const cmd::SetEventFlag& c) const {
        if (c.days == 0) {
            (void)world.clear_event_flag(c.scope, c.key);
        } else {
            (void)world.set_event_flag(c.scope, c.key, c.days < 0 ? kNoDate : world.today() + c.days);
        }
    }
    void operator()(const cmd::SetEventVariable& c) const {
        (void)world.set_event_var(c.scope, c.key, c.value);
    }
    void operator()(const cmd::EventSetReloaded&) const {}
    void operator()(const cmd::SetEventSettings& c) const {
        events::Meta meta = world.event_state().meta;
        meta.frequency_permille = c.frequency_permille;
        meta.anchors_enabled = c.anchors_enabled;
        meta.player_count = c.player_count;
        meta.players = c.players;
        (void)world.set_event_meta(meta);
    }
    void operator()(const cmd::AssignProvinceAdministrator& c) const {
        (void)world.set_province_administrator(c.province, c.administrator);
    }
    void operator()(const cmd::SetTaxPolicy& c) const {
        (void)world.set_dynasty_tax_policy(c.dynasty, c.level);
    }
    void operator()(const cmd::SetRecruitPolicy& c) const {
        (void)world.set_dynasty_recruit_policy(c.dynasty, c.level);
    }
    void operator()(const cmd::ConscriptRecruits& c) const {
        (void)world.conscript_recruits(c.province, c.count);
    }
    void operator()(const cmd::StartConstruction& c) const {
        if (economy != nullptr) {
            (void)economy::start_construction(world, *economy, actor, c.province, c.building);
        }
    }
    void operator()(const cmd::CancelConstruction& c) const {
        if (economy != nullptr) {
            (void)economy::cancel_construction(world, *economy, actor, c.province, c.slot);
        }
    }
    void operator()(const cmd::TakeLoan& c) const {
        if (economy != nullptr) {
            (void)world.take_loan(actor, c.amount_kop, economy->loans);
        }
    }
    void operator()(const cmd::RepayLoan& c) const {
        if (economy != nullptr) {
            (void)world.repay_loan(c.loan_id, c.amount_kop, economy->loans);
        }
    }
    void operator()(const cmd::SetQuota& c) const {
        (void)world.set_quota(c.dynasty, c.kind, c.amount, c.period_start, c.deadline);
    }
    void operator()(const cmd::Marry& c) const {
        if (roster::apply(world, actor, c, content) && events != nullptr && is_sane_date(world.today())) {
            const auto& chars = world.characters();
            const bool a_is_groom = chars.sex[c.a.index()] == Sex::Male;
            const CharacterId groom = a_is_groom ? c.a : c.b;
            const CharacterId bride = a_is_groom ? c.b : c.a;
            record_wedding_chronicle(
                world, chars.dynasty[groom.index()], chars.dynasty[bride.index()], groom, bride);
        }
    }
    void operator()(const cmd::EndMarriage& c) const { (void)world.end_marriage(c.a); }
};

// ---- stable tags ------------------------------------------------------------------------------
// One specialisation per payload type. A new command without one does not compile; the tag of an
// existing command must never change (it is written to replays and saves).

template <class T>
struct CommandTag;  // intentionally undefined for unknown payload types

template <>
struct CommandTag<cmd::SetProvinceOwner> {
    static constexpr CommandType value = CommandType::SetProvinceOwner;
};
template <>
struct CommandTag<cmd::CreateCharacter> {
    static constexpr CommandType value = CommandType::CreateCharacter;
};
template <>
struct CommandTag<cmd::KillCharacter> {
    static constexpr CommandType value = CommandType::KillCharacter;
};
template <>
struct CommandTag<cmd::SetDynastyHead> {
    static constexpr CommandType value = CommandType::SetDynastyHead;
};
template <>
struct CommandTag<cmd::AdjustHonor> {
    static constexpr CommandType value = CommandType::AdjustHonor;
};
template <>
struct CommandTag<cmd::CreatePerson> {
    static constexpr CommandType value = CommandType::CreatePerson;
};
template <>
struct CommandTag<cmd::GrantTrait> {
    static constexpr CommandType value = CommandType::GrantTrait;
};
template <>
struct CommandTag<cmd::RevokeTrait> {
    static constexpr CommandType value = CommandType::RevokeTrait;
};
template <>
struct CommandTag<cmd::Conceive> {
    static constexpr CommandType value = CommandType::Conceive;
};
template <>
struct CommandTag<cmd::Birth> {
    static constexpr CommandType value = CommandType::Birth;
};
template <>
struct CommandTag<cmd::SetEducation> {
    static constexpr CommandType value = CommandType::SetEducation;
};
template <>
struct CommandTag<cmd::ComeOfAge> {
    static constexpr CommandType value = CommandType::ComeOfAge;
};
template <>
struct CommandTag<cmd::Die> {
    static constexpr CommandType value = CommandType::Die;
};
template <>
struct CommandTag<cmd::Marry> {
    static constexpr CommandType value = CommandType::Marry;
};
template <>
struct CommandTag<cmd::EndMarriage> {
    static constexpr CommandType value = CommandType::EndMarriage;
};
template <>
struct CommandTag<cmd::PlanDeath> {
    static constexpr CommandType value = CommandType::PlanDeath;
};
template <>
struct CommandTag<cmd::RecordChronicle> {
    static constexpr CommandType value = CommandType::RecordChronicle;
};
template <>
struct CommandTag<cmd::AdjustOpinion> {
    static constexpr CommandType value = CommandType::AdjustOpinion;
};
template <>
struct CommandTag<cmd::SetFeudLevel> {
    static constexpr CommandType value = CommandType::SetFeudLevel;
};
template <>
struct CommandTag<cmd::MediateFeud> {
    static constexpr CommandType value = CommandType::MediateFeud;
};
template <>
struct CommandTag<cmd::GiftToMember> {
    static constexpr CommandType value = CommandType::GiftToMember;
};
template <>
struct CommandTag<cmd::AdjustUnity> {
    static constexpr CommandType value = CommandType::AdjustUnity;
};
template <>
struct CommandTag<cmd::AdjustPrestige> {
    static constexpr CommandType value = CommandType::AdjustPrestige;
};
template <>
struct CommandTag<cmd::AdjustHonorWithReason> {
    static constexpr CommandType value = CommandType::AdjustHonorWithReason;
};
template <>
struct CommandTag<cmd::AdjustInfluence> {
    static constexpr CommandType value = CommandType::AdjustInfluence;
};

template <>
struct CommandTag<cmd::AssignProvinceAdministrator> {
    static constexpr CommandType value = CommandType::AssignProvinceAdministrator;
};

template <>
struct CommandTag<cmd::SetTaxPolicy> {
    static constexpr CommandType value = CommandType::SetTaxPolicy;
};
template <>
struct CommandTag<cmd::SetRecruitPolicy> {
    static constexpr CommandType value = CommandType::SetRecruitPolicy;
};
template <>
struct CommandTag<cmd::RaiseArmy> {
    static constexpr CommandType value = CommandType::RaiseArmy;
};
template <>
struct CommandTag<cmd::DisbandArmy> {
    static constexpr CommandType value = CommandType::DisbandArmy;
};
template <>
struct CommandTag<cmd::MergeArmies> {
    static constexpr CommandType value = CommandType::MergeArmies;
};
template <>
struct CommandTag<cmd::SplitArmy> {
    static constexpr CommandType value = CommandType::SplitArmy;
};
template <>
struct CommandTag<cmd::AssignCommander> {
    static constexpr CommandType value = CommandType::AssignCommander;
};
template <>
struct CommandTag<cmd::OrderMove> {
    static constexpr CommandType value = CommandType::OrderMove;
};
template <>
struct CommandTag<cmd::OrderSiege> {
    static constexpr CommandType value = CommandType::OrderSiege;
};
template <>
struct CommandTag<cmd::AdvanceSiege> {
    static constexpr CommandType value = CommandType::AdvanceSiege;
};
template <>
struct CommandTag<cmd::SpawnInsurgents> {
    static constexpr CommandType value = CommandType::SpawnInsurgents;
};
template <>
struct CommandTag<cmd::AssignToFront> {
    static constexpr CommandType value = CommandType::AssignToFront;
};
template <>
struct CommandTag<cmd::RecallFromFront> {
    static constexpr CommandType value = CommandType::RecallFromFront;
};
template <>
struct CommandTag<cmd::SetFrontState> {
    static constexpr CommandType value = CommandType::SetFrontState;
};
template <>
struct CommandTag<cmd::SetFortress> {
    static constexpr CommandType value = CommandType::SetFortress;
};
template <>
struct CommandTag<cmd::StepArmy> {
    static constexpr CommandType value = CommandType::StepArmy;
};
template <>
struct CommandTag<cmd::ResolveBattle> {
    static constexpr CommandType value = CommandType::ResolveBattle;
};
template <>
struct CommandTag<cmd::ApplyArmyAttrition> {
    static constexpr CommandType value = CommandType::ApplyArmyAttrition;
};
template <>
struct CommandTag<cmd::ConscriptRecruits> {
    static constexpr CommandType value = CommandType::ConscriptRecruits;
};
template <>
struct CommandTag<cmd::StartConstruction> {
    static constexpr CommandType value = CommandType::StartConstruction;
};
template <>
struct CommandTag<cmd::CancelConstruction> {
    static constexpr CommandType value = CommandType::CancelConstruction;
};
template <>
struct CommandTag<cmd::TakeLoan> {
    static constexpr CommandType value = CommandType::TakeLoan;
};
template <>
struct CommandTag<cmd::RepayLoan> {
    static constexpr CommandType value = CommandType::RepayLoan;
};
template <>
struct CommandTag<cmd::SetQuota> {
    static constexpr CommandType value = CommandType::SetQuota;
};
template <>
struct CommandTag<cmd::SendMarriageEnvoy> {
    static constexpr CommandType value = CommandType::SendMarriageEnvoy;
};
template <>
struct CommandTag<cmd::WithdrawMarriageEnvoy> {
    static constexpr CommandType value = CommandType::WithdrawMarriageEnvoy;
};
template <>
struct CommandTag<cmd::RespondMarriage> {
    static constexpr CommandType value = CommandType::RespondMarriage;
};

template <>
struct CommandTag<cmd::Betroth> {
    static constexpr CommandType value = CommandType::Betroth;
};
template <>
struct CommandTag<cmd::BreakBetrothal> {
    static constexpr CommandType value = CommandType::BreakBetrothal;
};
template <>
struct CommandTag<cmd::SetHeir> {
    static constexpr CommandType value = CommandType::SetHeir;
};
template <>
struct CommandTag<cmd::ChangeSuccessionLaw> {
    static constexpr CommandType value = CommandType::ChangeSuccessionLaw;
};
template <>
struct CommandTag<cmd::OpenSuccessionDispute> {
    static constexpr CommandType value = CommandType::OpenSuccessionDispute;
};
template <>
struct CommandTag<cmd::Succeed> {
    static constexpr CommandType value = CommandType::Succeed;
};
template <>
struct CommandTag<cmd::ResolveSuccessionDispute> {
    static constexpr CommandType value = CommandType::ResolveSuccessionDispute;
};
template <>
struct CommandTag<cmd::AssignRegent> {
    static constexpr CommandType value = CommandType::AssignRegent;
};
template <>
struct CommandTag<cmd::DismissRegent> {
    static constexpr CommandType value = CommandType::DismissRegent;
};
template <>
struct CommandTag<cmd::RegencyCheck> {
    static constexpr CommandType value = CommandType::RegencyCheck;
};
template <>
struct CommandTag<cmd::Disown> {
    static constexpr CommandType value = CommandType::Disown;
};
template <>
struct CommandTag<cmd::GrantLand> {
    static constexpr CommandType value = CommandType::GrantLand;
};
template <>
struct CommandTag<cmd::PartitionEstate> {
    static constexpr CommandType value = CommandType::PartitionEstate;
};
template <>
struct CommandTag<cmd::Tonsure> {
    static constexpr CommandType value = CommandType::Tonsure;
};
template <>
struct CommandTag<cmd::Wed> {
    static constexpr CommandType value = CommandType::Wed;
};
template <>
struct CommandTag<cmd::SettleWidowhood> {
    static constexpr CommandType value = CommandType::SettleWidowhood;
};
template <>
struct CommandTag<cmd::AssignGodparents> {
    static constexpr CommandType value = CommandType::AssignGodparents;
};
template <>
struct CommandTag<cmd::AdjustSkill> {
    static constexpr CommandType value = CommandType::AdjustSkill;
};
template <>
struct CommandTag<cmd::AdjustHealth> {
    static constexpr CommandType value = CommandType::AdjustHealth;
};
template <>
struct CommandTag<cmd::AdjustStress> {
    static constexpr CommandType value = CommandType::AdjustStress;
};
template <>
struct CommandTag<cmd::PostEventMoney> {
    static constexpr CommandType value = CommandType::PostEventMoney;
};
template <>
struct CommandTag<cmd::AdjustProvinceUnrest> {
    static constexpr CommandType value = CommandType::AdjustProvinceUnrest;
};
template <>
struct CommandTag<cmd::AdjustProvinceControl> {
    static constexpr CommandType value = CommandType::AdjustProvinceControl;
};
template <>
struct CommandTag<cmd::AdjustGroupMood> {
    static constexpr CommandType value = CommandType::AdjustGroupMood;
};
template <>
struct CommandTag<cmd::ChooseEventOption> {
    static constexpr CommandType value = CommandType::ChooseEventOption;
};
template <>
struct CommandTag<cmd::DeferEvent> {
    static constexpr CommandType value = CommandType::DeferEvent;
};
template <>
struct CommandTag<cmd::AcknowledgeJournal> {
    static constexpr CommandType value = CommandType::AcknowledgeJournal;
};
template <>
struct CommandTag<cmd::FireEvent> {
    static constexpr CommandType value = CommandType::FireEvent;
};
template <>
struct CommandTag<cmd::SetEventFlag> {
    static constexpr CommandType value = CommandType::SetEventFlag;
};
template <>
struct CommandTag<cmd::SetEventVariable> {
    static constexpr CommandType value = CommandType::SetEventVariable;
};
template <>
struct CommandTag<cmd::EventSetReloaded> {
    static constexpr CommandType value = CommandType::EventSetReloaded;
};
template <>
struct CommandTag<cmd::SetEventSettings> {
    static constexpr CommandType value = CommandType::SetEventSettings;
};
template <>
struct CommandTag<cmd::AssignOffice> {
    static constexpr CommandType value = CommandType::AssignOffice;
};
template <>
struct CommandTag<cmd::ResignOffice> {
    static constexpr CommandType value = CommandType::ResignOffice;
};
template <>
struct CommandTag<cmd::DismissOffice> {
    static constexpr CommandType value = CommandType::DismissOffice;
};
template <>
struct CommandTag<cmd::OpenVacancy> {
    static constexpr CommandType value = CommandType::OpenVacancy;
};
template <>
struct CommandTag<cmd::EndDisgrace> {
    static constexpr CommandType value = CommandType::EndDisgrace;
};
template <>
struct CommandTag<cmd::PetitionForOffice> {
    static constexpr CommandType value = CommandType::PetitionForOffice;
};
template <>
struct CommandTag<cmd::WithdrawPetition> {
    static constexpr CommandType value = CommandType::WithdrawPetition;
};
template <>
struct CommandTag<cmd::DecideAppointment> {
    static constexpr CommandType value = CommandType::DecideAppointment;
};
template <>
struct CommandTag<cmd::HireServant> {
    static constexpr CommandType value = CommandType::HireServant;
};
template <>
struct CommandTag<cmd::FireServant> {
    static constexpr CommandType value = CommandType::FireServant;
};
template <>
struct CommandTag<cmd::GiftToEmperor> {
    static constexpr CommandType value = CommandType::GiftToEmperor;
};
template <>
struct CommandTag<cmd::PressClaim> {
    static constexpr CommandType value = CommandType::PressClaim;
};
template <>
struct CommandTag<cmd::WithdrawClaim> {
    static constexpr CommandType value = CommandType::WithdrawClaim;
};
template <>
struct CommandTag<cmd::SupportClaim> {
    static constexpr CommandType value = CommandType::SupportClaim;
};
template <>
struct CommandTag<cmd::StartPlot> {
    static constexpr CommandType value = CommandType::StartPlot;
};
template <>
struct CommandTag<cmd::JoinPlot> {
    static constexpr CommandType value = CommandType::JoinPlot;
};
template <>
struct CommandTag<cmd::LeavePlot> {
    static constexpr CommandType value = CommandType::LeavePlot;
};
template <>
struct CommandTag<cmd::ContributeToPlot> {
    static constexpr CommandType value = CommandType::ContributeToPlot;
};
template <>
struct CommandTag<cmd::ExecuteCoup> {
    static constexpr CommandType value = CommandType::ExecuteCoup;
};
template <>
struct CommandTag<cmd::ResolveCoup> {
    static constexpr CommandType value = CommandType::ResolveCoup;
};
template <>
struct CommandTag<cmd::AdvancePlot> {
    static constexpr CommandType value = CommandType::AdvancePlot;
};
template <>
struct CommandTag<cmd::TransferThrone> {
    static constexpr CommandType value = CommandType::TransferThrone;
};
template <>
struct CommandTag<cmd::SetRealmState> {
    static constexpr CommandType value = CommandType::SetRealmState;
};
template <>
struct CommandTag<cmd::SetFaithStance> {
    static constexpr CommandType value = CommandType::SetFaithStance;
};
template <>
struct CommandTag<cmd::DonateToChurch> {
    static constexpr CommandType value = CommandType::DonateToChurch;
};
template <>
struct CommandTag<cmd::AdjustChurchFavor> {
    static constexpr CommandType value = CommandType::AdjustChurchFavor;
};
template <>
struct CommandTag<cmd::ApplyFaithStance> {
    static constexpr CommandType value = CommandType::ApplyFaithStance;
};
template <>
struct CommandTag<cmd::AdjustFaithShare> {
    static constexpr CommandType value = CommandType::AdjustFaithShare;
};
template <>
struct CommandTag<cmd::SetChurchPolicy> {
    static constexpr CommandType value = CommandType::SetChurchPolicy;
};
template <>
struct CommandTag<cmd::AdjustChurchState> {
    static constexpr CommandType value = CommandType::AdjustChurchState;
};
template <>
struct CommandTag<cmd::AdvanceChurchHead> {
    static constexpr CommandType value = CommandType::AdvanceChurchHead;
};
template <>
struct CommandTag<cmd::AdjustSuspicion> {
    static constexpr CommandType value = CommandType::AdjustSuspicion;
};
template <>
struct CommandTag<cmd::Denounce> {
    static constexpr CommandType value = CommandType::Denounce;
};
template <>
struct CommandTag<cmd::ResolveDenunciation> {
    static constexpr CommandType value = CommandType::ResolveDenunciation;
};
template <>
struct CommandTag<cmd::SetCrisisPhase> {
    static constexpr CommandType value = CommandType::SetCrisisPhase;
};
template <>
struct CommandTag<cmd::SetEmperorAgenda> {
    static constexpr CommandType value = CommandType::SetEmperorAgenda;
};
template <>
struct CommandTag<cmd::SetGuardControl> {
    static constexpr CommandType value = CommandType::SetGuardControl;
};
template <>
struct CommandTag<cmd::SetRealmInput> {
    static constexpr CommandType value = CommandType::SetRealmInput;
};
template <>
struct CommandTag<cmd::SetStance> {
    static constexpr CommandType value = CommandType::SetStance;
};
template <>
struct CommandTag<cmd::AdjustFavor> {
    static constexpr CommandType value = CommandType::AdjustFavor;
};
template <>
struct CommandTag<cmd::AdjustServantLoyalty> {
    static constexpr CommandType value = CommandType::AdjustServantLoyalty;
};
template <>
struct CommandTag<cmd::AssignParty> {
    static constexpr CommandType value = CommandType::AssignParty;
};
template <>
struct CommandTag<cmd::ConfigureAgent> {
    static constexpr CommandType value = CommandType::ConfigureAgent;
};
template <>
struct CommandTag<cmd::AgentDeliberated> {
    static constexpr CommandType value = CommandType::AgentDeliberated;
};
template <>
struct CommandTag<cmd::AgentCommandRejected> {
    static constexpr CommandType value = CommandType::AgentCommandRejected;
};
template <>
struct CommandTag<cmd::SetAgentTier> {
    static constexpr CommandType value = CommandType::SetAgentTier;
};
template <>
struct CommandTag<cmd::AdjustAgentGoal> {
    static constexpr CommandType value = CommandType::AdjustAgentGoal;
};
template <>
struct CommandTag<cmd::FoundDynasty> {
    static constexpr CommandType value = CommandType::FoundDynasty;
};
template <>
struct CommandTag<cmd::SetPlayerDynasty> {
    static constexpr CommandType value = CommandType::SetPlayerDynasty;
};
template <>
struct CommandTag<cmd::SetGoal> {
    static constexpr CommandType value = CommandType::SetGoal;
};
template <>
struct CommandTag<cmd::ChangeGoal> {
    static constexpr CommandType value = CommandType::ChangeGoal;
};
template <>
struct CommandTag<cmd::EndGame> {
    static constexpr CommandType value = CommandType::EndGame;
};
template <>
struct CommandTag<cmd::ResolveGoal> {
    static constexpr CommandType value = CommandType::ResolveGoal;
};
template <>
struct CommandTag<cmd::RecordKeyDecision> {
    static constexpr CommandType value = CommandType::RecordKeyDecision;
};
template <>
struct CommandTag<cmd::SetAiOptions> {
    static constexpr CommandType value = CommandType::SetAiOptions;
};

template <>
struct CommandTag<cmd::SetServantMarket> {
    static constexpr CommandType value = CommandType::SetServantMarket;
};

template <>
struct CommandTag<cmd::AdjustRelation> {
    static constexpr CommandType value = CommandType::AdjustRelation;
};

template <class Variant>
struct TagTable;
template <class... Alternatives>
struct TagTable<std::variant<Alternatives...>> {
    static constexpr std::array<CommandType, sizeof...(Alternatives)> value = {
        CommandTag<Alternatives>::value...};
};

constexpr auto kTagByAlternative = TagTable<CommandPayload>::value;

constexpr bool tags_are_valid_and_unique() {
    for (std::size_t i = 0; i < kTagByAlternative.size(); ++i) {
        // 0 is not a tag; kMaxCommandTag is the largest value the two-byte varint can carry
        if (static_cast<std::uint16_t>(kTagByAlternative[i]) == 0 ||
            static_cast<std::uint16_t>(kTagByAlternative[i]) > kMaxCommandTag) {
            return false;
        }
        for (std::size_t j = i + 1; j < kTagByAlternative.size(); ++j) {
            if (kTagByAlternative[i] == kTagByAlternative[j]) {
                return false;
            }
        }
    }
    return true;
}
static_assert(tags_are_valid_and_unique(), "every command needs its own non-zero tag");

}  // namespace

CommandType type_of(const Command& command) noexcept {
    return kTagByAlternative[command.payload.index()];  // the payload is never valueless
}

std::string_view to_string(CommandType type) noexcept {
    switch (type) {
        case CommandType::SetProvinceOwner:
            return "SetProvinceOwner";
        case CommandType::CreateCharacter:
            return "CreateCharacter";
        case CommandType::KillCharacter:
            return "KillCharacter";
        case CommandType::SetDynastyHead:
            return roster::kSetDynastyHeadName;
        case CommandType::AdjustHonor:
            return "AdjustHonor";
        case CommandType::CreatePerson:
            return roster::kCreatePersonName;
        case CommandType::Conceive:
            return "Conceive";
        case CommandType::Birth:
            return "Birth";
        case CommandType::SetEducation:
            return "SetEducation";
        case CommandType::ComeOfAge:
            return "ComeOfAge";
        case CommandType::GrantTrait:
            return "GrantTrait";
        case CommandType::RevokeTrait:
            return "RevokeTrait";
        case CommandType::Die:
            return "Die";
        case CommandType::Marry:
            return roster::kMarryName;
        case CommandType::EndMarriage:
            return "EndMarriage";
        case CommandType::PlanDeath:
            return "PlanDeath";
        case CommandType::RecordChronicle:
            return "RecordChronicle";
        case CommandType::AdjustOpinion:
            return "AdjustOpinion";
        case CommandType::SetFeudLevel:
            return "SetFeudLevel";
        case CommandType::MediateFeud:
            return "MediateFeud";
        case CommandType::GiftToMember:
            return "GiftToMember";
        case CommandType::AssignProvinceAdministrator:
            return "AssignProvinceAdministrator";
        case CommandType::SetTaxPolicy:
            return "SetTaxPolicy";
        case CommandType::SetRecruitPolicy:
            return "SetRecruitPolicy";
        case CommandType::RaiseArmy:
            return "RaiseArmy";
        case CommandType::DisbandArmy:
            return "DisbandArmy";
        case CommandType::MergeArmies:
            return "MergeArmies";
        case CommandType::SplitArmy:
            return "SplitArmy";
        case CommandType::AssignCommander:
            return "AssignCommander";
        case CommandType::OrderMove:
            return "OrderMove";
        case CommandType::OrderSiege:
            return "OrderSiege";
        case CommandType::AdvanceSiege:
            return "AdvanceSiege";
        case CommandType::SpawnInsurgents:
            return "SpawnInsurgents";
        case CommandType::SetFortress:
            return "SetFortress";
        case CommandType::AssignToFront:
            return "AssignToFront";
        case CommandType::RecallFromFront:
            return "RecallFromFront";
        case CommandType::SetFrontState:
            return "SetFrontState";
        case CommandType::StepArmy:
            return "StepArmy";
        case CommandType::ResolveBattle:
            return "ResolveBattle";
        case CommandType::ApplyArmyAttrition:
            return "ApplyArmyAttrition";
        case CommandType::ConscriptRecruits:
            return "ConscriptRecruits";
        case CommandType::StartConstruction:
            return "StartConstruction";
        case CommandType::CancelConstruction:
            return "CancelConstruction";
        case CommandType::TakeLoan:
            return "TakeLoan";
        case CommandType::RepayLoan:
            return "RepayLoan";
        case CommandType::SetQuota:
            return "SetQuota";
        case CommandType::SendMarriageEnvoy:
            return "SendMarriageEnvoy";
        case CommandType::WithdrawMarriageEnvoy:
            return "WithdrawMarriageEnvoy";
        case CommandType::RespondMarriage:
            return "RespondMarriage";
        case CommandType::Betroth:
            return "Betroth";
        case CommandType::BreakBetrothal:
            return "BreakBetrothal";
        case CommandType::SetHeir:
            return roster::kSetHeirName;
        case CommandType::ChangeSuccessionLaw:
            return "ChangeSuccessionLaw";
        case CommandType::OpenSuccessionDispute:
            return "OpenSuccessionDispute";
        case CommandType::Succeed:
            return "Succeed";
        case CommandType::ResolveSuccessionDispute:
            return "ResolveSuccessionDispute";
        case CommandType::AssignRegent:
            return "AssignRegent";
        case CommandType::DismissRegent:
            return "DismissRegent";
        case CommandType::RegencyCheck:
            return "RegencyCheck";
        case CommandType::Disown:
            return "Disown";
        case CommandType::GrantLand:
            return "GrantLand";
        case CommandType::PartitionEstate:
            return "PartitionEstate";
        case CommandType::Tonsure:
            return "Tonsure";
        case CommandType::Wed:
            return "Wed";
        case CommandType::SettleWidowhood:
            return "SettleWidowhood";
        case CommandType::AssignGodparents:
            return "AssignGodparents";
        case CommandType::AdjustSkill:
            return "AdjustSkill";
        case CommandType::AdjustHealth:
            return "AdjustHealth";
        case CommandType::AdjustStress:
            return "AdjustStress";
        case CommandType::PostEventMoney:
            return "PostEventMoney";
        case CommandType::AdjustProvinceUnrest:
            return "AdjustProvinceUnrest";
        case CommandType::AdjustProvinceControl:
            return "AdjustProvinceControl";
        case CommandType::AdjustGroupMood:
            return "AdjustGroupMood";
        case CommandType::AssignOffice:
            return "AssignOffice";
        case CommandType::ResignOffice:
            return "ResignOffice";
        case CommandType::DismissOffice:
            return "DismissOffice";
        case CommandType::OpenVacancy:
            return "OpenVacancy";
        case CommandType::EndDisgrace:
            return "EndDisgrace";
        case CommandType::PetitionForOffice:
            return "PetitionForOffice";
        case CommandType::WithdrawPetition:
            return "WithdrawPetition";
        case CommandType::DecideAppointment:
            return "DecideAppointment";
        case CommandType::HireServant:
            return "HireServant";
        case CommandType::FireServant:
            return "FireServant";
        case CommandType::GiftToEmperor:
            return "GiftToEmperor";
        case CommandType::AdjustFavor:
            return "AdjustFavor";
        case CommandType::AdjustServantLoyalty:
            return "AdjustServantLoyalty";
        case CommandType::AssignParty:
            return "AssignParty";
        case CommandType::PressClaim:
            return "PressClaim";
        case CommandType::WithdrawClaim:
            return "WithdrawClaim";
        case CommandType::SupportClaim:
            return "SupportClaim";
        case CommandType::StartPlot:
            return "StartPlot";
        case CommandType::JoinPlot:
            return "JoinPlot";
        case CommandType::LeavePlot:
            return "LeavePlot";
        case CommandType::ContributeToPlot:
            return "ContributeToPlot";
        case CommandType::ExecuteCoup:
            return "ExecuteCoup";
        case CommandType::ResolveCoup:
            return "ResolveCoup";
        case CommandType::AdvancePlot:
            return "AdvancePlot";
        case CommandType::TransferThrone:
            return "TransferThrone";
        case CommandType::SetRealmState:
            return "SetRealmState";
        case CommandType::SetFaithStance:
            return "SetFaithStance";
        case CommandType::DonateToChurch:
            return "DonateToChurch";
        case CommandType::AdjustChurchFavor:
            return "AdjustChurchFavor";
        case CommandType::ApplyFaithStance:
            return "ApplyFaithStance";
        case CommandType::AdjustFaithShare:
            return "AdjustFaithShare";
        case CommandType::SetChurchPolicy:
            return "SetChurchPolicy";
        case CommandType::AdjustChurchState:
            return "AdjustChurchState";
        case CommandType::AdvanceChurchHead:
            return "AdvanceChurchHead";
        case CommandType::AdjustSuspicion:
            return "AdjustSuspicion";
        case CommandType::Denounce:
            return "Denounce";
        case CommandType::ResolveDenunciation:
            return "ResolveDenunciation";
        case CommandType::SetCrisisPhase:
            return "SetCrisisPhase";
        case CommandType::SetEmperorAgenda:
            return "SetEmperorAgenda";
        case CommandType::SetGuardControl:
            return "SetGuardControl";
        case CommandType::SetRealmInput:
            return "SetRealmInput";
        case CommandType::SetStance:
            return "SetStance";
        case CommandType::AdjustRelation:
            return "AdjustRelation";
        case CommandType::SetServantMarket:
            return "SetServantMarket";
        case CommandType::ConfigureAgent:
            return "ConfigureAgent";
        case CommandType::AgentDeliberated:
            return "AgentDeliberated";
        case CommandType::AgentCommandRejected:
            return "AgentCommandRejected";
        case CommandType::SetAgentTier:
            return "SetAgentTier";
        case CommandType::AdjustAgentGoal:
            return "AdjustAgentGoal";
        case CommandType::FoundDynasty:
            return "FoundDynasty";
        case CommandType::SetPlayerDynasty:
            return "SetPlayerDynasty";
        case CommandType::SetGoal:
            return "SetGoal";
        case CommandType::ChangeGoal:
            return "ChangeGoal";
        case CommandType::EndGame:
            return "EndGame";
        case CommandType::ResolveGoal:
            return "ResolveGoal";
        case CommandType::RecordKeyDecision:
            return "RecordKeyDecision";
        case CommandType::SetAiOptions:
            return "SetAiOptions";

        case CommandType::ChooseEventOption:
            return "ChooseEventOption";
        case CommandType::DeferEvent:
            return "DeferEvent";
        case CommandType::AcknowledgeJournal:
            return "AcknowledgeJournal";
        case CommandType::FireEvent:
            return "FireEvent";
        case CommandType::SetEventFlag:
            return "SetEventFlag";
        case CommandType::SetEventVariable:
            return "SetEventVariable";
        case CommandType::EventSetReloaded:
            return "EventSetReloaded";
        case CommandType::SetEventSettings:
            return "SetEventSettings";
        case CommandType::AdjustUnity:
            return "AdjustUnity";
        case CommandType::AdjustPrestige:
            return "AdjustPrestige";
        case CommandType::AdjustHonorWithReason:
            return "AdjustHonorWithReason";
        case CommandType::AdjustInfluence:
            return "AdjustInfluence";
    }
    return "?";
}

Result<void, CommandError> validate(const World& world,
                                    const Command& command,
                                    const TraitCatalog* traits,
                                    const economy::EconomyRules* economy) {
    return validate(world, command, CommandContent{traits, economy});
}

namespace {

Result<void, CommandError>
validate_command_source(const World& world, const Command& command, CommandSource source) {
    if (source == CommandSource::External &&
        (std::holds_alternative<cmd::AdvanceChurchHead>(command.payload) ||
         std::holds_alternative<cmd::ApplyFaithStance>(command.payload) ||
         std::holds_alternative<cmd::AdjustChurchFavor>(command.payload) ||
         std::holds_alternative<cmd::SetChurchPolicy>(command.payload) ||
         std::holds_alternative<cmd::AdjustChurchState>(command.payload) ||
         std::holds_alternative<cmd::AdjustFaithShare>(command.payload))) {
        return religion::deny(religion::Denial::InternalOnly, Rejection::NotAuthorized);
    }
    const auto* recall = std::get_if<cmd::RecallFromFront>(&command.payload);
    if (((std::holds_alternative<cmd::SetFrontState>(command.payload) ||
          (recall && recall->reason == cmd::FrontRecall::Peace) ||
          std::holds_alternative<cmd::StepArmy>(command.payload) ||
          std::holds_alternative<cmd::ResolveBattle>(command.payload) ||
          std::holds_alternative<cmd::AdvanceSiege>(command.payload) ||
          std::holds_alternative<cmd::SpawnInsurgents>(command.payload) ||
          std::holds_alternative<cmd::SetFortress>(command.payload) ||
          std::holds_alternative<cmd::ApplyArmyAttrition>(command.payload)) &&
         (source != CommandSource::Internal || command.actor.valid())) ||
        ((std::holds_alternative<cmd::AssignToFront>(command.payload) || recall ||
          std::holds_alternative<cmd::OrderMove>(command.payload) ||
          std::holds_alternative<cmd::OrderSiege>(command.payload)) &&
         source == CommandSource::External && !command.actor.valid())) {
        return army::verdict({{army::ArmyDenial::NotSystem}});
    }
    if (std::holds_alternative<cmd::AdjustServantLoyalty>(command.payload) &&
        (source != CommandSource::Internal || command.actor.valid())) {
        constexpr auto code = CourtDenial::InternalOnly;
        return Result<void, CommandError>::err(
            {Rejection::NotAuthorized, court_denial_key(code).data(), static_cast<std::uint16_t>(code)});
    }
    if (const auto* withdrawal = std::get_if<cmd::WithdrawPetition>(&command.payload);
        withdrawal && withdrawal->reason != cmd::WithdrawPetition::kVoluntary &&
        (source != CommandSource::Internal || command.actor.valid())) {
        constexpr auto code = CourtDenial::InternalOnly;
        return Result<void, CommandError>::err(
            {Rejection::NotAuthorized, court_denial_key(code).data(), static_cast<std::uint16_t>(code)});
    }
    if (const auto* realm = std::get_if<cmd::SetRealmState>(&command.payload);
        realm && realm->kind == cmd::SetRealmState::kInit && source == CommandSource::External) {
        return reject(Rejection::NotAuthorized, "only the scenario may initialize the realm");
    }
    if ((source != CommandSource::Internal || command.actor.valid()) &&
        (std::holds_alternative<cmd::AdjustSuspicion>(command.payload) ||
         std::holds_alternative<cmd::ResolveDenunciation>(command.payload))) {
        return Result<void, CommandError>::err(
            {Rejection::NotAuthorized, "investigations are system only", 33});
    }
    if ((source != CommandSource::Internal || command.actor.valid()) &&
        std::holds_alternative<cmd::SetCrisisPhase>(command.payload)) {
        return reject(Rejection::NotAuthorized, "crisis phase is system only");
    }
    if ((source != CommandSource::Internal || command.actor.valid()) &&
        std::holds_alternative<cmd::SetEmperorAgenda>(command.payload)) {
        return reject(Rejection::NotAuthorized, "imperial projects are system only");
    }
    if (source == CommandSource::External && std::holds_alternative<cmd::TransferThrone>(command.payload)) {
        return reject(Rejection::NotAuthorized, "realm commands are system only");
    }
    if (source == CommandSource::External && std::holds_alternative<cmd::SetGuardControl>(command.payload)) {
        return reject(Rejection::NotAuthorized, "guard control is system only");
    }
    if ((source == CommandSource::External || command.actor.valid()) &&
        std::holds_alternative<cmd::SetStance>(command.payload)) {
        return reject(Rejection::NotAuthorized, "stance assignment is system only");
    }
    if (std::holds_alternative<cmd::AdvancePlot>(command.payload) ||
        std::holds_alternative<cmd::ExecuteCoup>(command.payload) ||
        std::holds_alternative<cmd::ResolveCoup>(command.payload) ||
        std::holds_alternative<cmd::LeavePlot>(command.payload) ||
        std::holds_alternative<cmd::JoinPlot>(command.payload) ||
        std::holds_alternative<cmd::ContributeToPlot>(command.payload)) {
        if (auto verdict = crisis::validate_plot_source(world, command, source); !verdict)
            return verdict;
    }
    if (source != CommandSource::External || !game::is_player(world, command.actor)) {
        return accept();
    }
    const auto status = game::game_status(world);
    if (status != game::GameStatus::Won && status != game::GameStatus::TimeUp &&
        status != game::GameStatus::Lost) {
        return accept();
    }
    const auto* change = std::get_if<cmd::ChangeGoal>(&command.payload);
    if (change != nullptr && game::sandbox_after_end(status, change->slot, change->goal)) {
        return accept();
    }
    return Result<void, CommandError>::err({Rejection::InvalidState,
                                            "game is no longer running",
                                            static_cast<std::uint16_t>(game::GameDenial::GameOver)});
}

Result<void, CommandError>
validate_command(const World& world, const Command& command, const CommandContent& content) {
    if (command.actor == kDeveloperActor &&
        (!content.developer_mode || (!std::holds_alternative<cmd::FireEvent>(command.payload) &&
                                     !std::holds_alternative<cmd::SetEventFlag>(command.payload) &&
                                     !std::holds_alternative<cmd::SetEventVariable>(command.payload) &&
                                     !std::holds_alternative<cmd::GrantTrait>(command.payload)))) {
        return reject(Rejection::NotAuthorized, "command requires developer mode");
    }
    if (roster::unknown_actor(world, command.actor) &&
        !std::holds_alternative<cmd::SendMarriageEnvoy>(command.payload) &&
        !std::holds_alternative<cmd::WithdrawMarriageEnvoy>(command.payload) &&
        !std::holds_alternative<cmd::BreakBetrothal>(command.payload) &&
        !std::holds_alternative<cmd::SetHeir>(command.payload) &&
        !std::holds_alternative<cmd::ChangeSuccessionLaw>(command.payload) &&
        !std::holds_alternative<cmd::Disown>(command.payload) &&
        !std::holds_alternative<cmd::MediateFeud>(command.payload) &&
        !std::holds_alternative<cmd::GiftToMember>(command.payload) &&
        !std::holds_alternative<cmd::AssignParty>(command.payload)) {
        return reject(Rejection::UnknownEntity, "unknown actor");
    }
    return std::visit(Validator{world,
                                command.actor,
                                content.traits,
                                content.economy,
                                content.marriage,
                                content.faith,
                                content.succession,
                                content.events,
                                content},
                      command.payload);
}

void apply_command(World& world,
                   const Command& command,
                   const CommandContent& content,
                   CommandChanges* command_changes,
                   std::size_t command_index) {
    std::visit(Applier{world,
                       command.actor,
                       content.traits,
                       content.economy,
                       content.marriage,
                       content.faith,
                       content.succession,
                       content.events,
                       content,
                       command_changes,
                       command_index},
               command.payload);
}

}  // namespace

Result<void, CommandError>
validate(const World& world, const Command& command, const CommandContent& content, CommandSource source) {
    if (auto verdict = validate_command_source(world, command, source); !verdict) {
        return verdict;
    }
    return validate_command(world, command, content);
}

void apply(World& world,
           const Command& command,
           const TraitCatalog* traits,
           const economy::EconomyRules* economy) {
    apply(world, command, CommandContent{traits, economy});
}

void apply(World& world, const Command& command, const CommandContent& content) {
    if (content.crisis && (std::holds_alternative<cmd::PressClaim>(command.payload) ||
                           std::holds_alternative<cmd::AdvancePlot>(command.payload) ||
                           std::holds_alternative<cmd::ResolveCoup>(command.payload) ||
                           std::holds_alternative<cmd::SetEmperorAgenda>(command.payload) ||
                           std::holds_alternative<cmd::ResolveDenunciation>(command.payload))) {
        // Direct callers have no journal, but must see the same immediate effects as a live tick.
        CommandLog scratch;
        const auto result = process_commands(world, {&command, 1}, CommandSource::Internal, scratch, content);
        PAT_VERIFY(result.rejected == 0);
        return;
    }
    apply_command(world, command, content, nullptr, 0);
    if (content.crisis) {
        if (const auto change = crisis::phase_response(world, command, content))
            crisis::apply_phase(world, *change);
    }
}

ApplyStats process_commands(World& world,
                            std::span<const Command> commands,
                            CommandSource source,
                            CommandLog& log,
                            std::vector<DepartedHead>* departed_heads,
                            const TraitCatalog* traits,
                            const economy::EconomyRules* economy) {
    return process_commands(world, commands, source, log, CommandContent{traits, economy}, departed_heads);
}

namespace {
ApplyStats process_batch(World& world,
                         std::span<const Command> commands,
                         CommandSource source,
                         CommandLog& log,
                         const CommandContent& content,
                         std::vector<DepartedHead>* departed_heads,
                         ApplyStats* internal_followups,
                         CommandChanges* command_changes,
                         const crisis::Disclosure& parent) {
    ApplyStats stats;
    crisis::AuthorityBatch authority{world.crisis().realm.authority_x100};
    const auto internal = [&](const Command& next, const crisis::Disclosure& report = {}) {
        const auto result = process_batch(world,
                                          {&next, 1},
                                          CommandSource::Internal,
                                          log,
                                          content,
                                          departed_heads,
                                          nullptr,
                                          command_changes,
                                          report);
        if (source == CommandSource::Internal || internal_followups != nullptr) {
            auto& target = source == CommandSource::Internal ? stats : *internal_followups;
            target.applied += result.applied;
            target.rejected += result.rejected;
        }
    };
    std::vector<Command> followups;
    for (const Command& command : commands) {
        crisis::Disclosure disclosure;
        std::optional<crisis::Settlement> settlement;
        const auto* dismissal = std::get_if<cmd::DismissRegent>(&command.payload);
        const auto* resignation = std::get_if<cmd::ResignOffice>(&command.payload);
        const bool holder_release = resignation != nullptr &&
                                    resignation->reason >= cmd::OfficeResignReason::Died &&
                                    resignation->reason <= cmd::OfficeResignReason::SeatClosed;
        const auto* fire = std::get_if<cmd::FireServant>(&command.payload);
        const bool internal_court = holder_release ||
                                    (fire != nullptr && fire->reason != cmd::ServantFireReason::Dismissed) ||
                                    std::holds_alternative<cmd::OpenVacancy>(command.payload) ||
                                    std::holds_alternative<cmd::EndDisgrace>(command.payload) ||
                                    std::holds_alternative<cmd::DecideAppointment>(command.payload) ||
                                    std::holds_alternative<cmd::AdjustFavor>(command.payload) ||
                                    std::holds_alternative<cmd::AdjustServantLoyalty>(command.payload) ||
                                    std::holds_alternative<cmd::AssignParty>(command.payload) ||
                                    std::holds_alternative<cmd::SetServantMarket>(command.payload);
        const bool internal_step =
            std::holds_alternative<cmd::Succeed>(command.payload) ||
            std::holds_alternative<cmd::PartitionEstate>(command.payload) ||
            std::holds_alternative<cmd::OpenSuccessionDispute>(command.payload) ||
            std::holds_alternative<cmd::ResolveSuccessionDispute>(command.payload) ||
            std::holds_alternative<cmd::AssignRegent>(command.payload) ||
            std::holds_alternative<cmd::RegencyCheck>(command.payload) ||
            (dismissal != nullptr &&
             (!command.actor.valid() || dismissal->reason != cmd::RegencyEndReason::Dismissed));
        const auto* adjustment = std::get_if<cmd::AdjustRelation>(&command.payload);
        LoggedCommand entry;
        entry.date = world.today();
        entry.source = source;
        entry.command = command;
        auto verdict = [&] {
            if (auto gate = validate_command_source(world, command, source); !gate) {
                return gate;
            }
            if (std::holds_alternative<cmd::RespondMarriage>(command.payload) &&
                command.actor.valid() != (source == CommandSource::External)) {
                return reject(Rejection::NotAuthorized,
                              "only player marriage answers use the external queue");
            }
            if (source == CommandSource::Internal && !command.actor.valid()) {
                if (auto* transfer = std::get_if<cmd::TransferThrone>(&entry.command.payload)) {
                    return crisis::validate_transfer(world, command.actor, *transfer, content, transfer);
                }
            }
            if (source == CommandSource::External) {
                if (std::holds_alternative<cmd::ResolveGoal>(command.payload) ||
                    std::holds_alternative<cmd::EndGame>(command.payload))
                    return reject(Rejection::NotAuthorized, "only the goals system can resolve a goal");
                if (std::holds_alternative<cmd::RecordKeyDecision>(command.payload))
                    return reject(Rejection::NotAuthorized, "decision receipts are internal only");
                if (internal_step) {
                    return reject(Rejection::NotAuthorized, "succession step is internal only");
                }
                if (adjustment != nullptr) {
                    return diplomacy::validate_adjust_relation(
                        world, diplomacy_or_default(content), command.actor, *adjustment, source);
                }
            }
            if (source == CommandSource::Internal &&
                (std::holds_alternative<cmd::FoundDynasty>(command.payload) ||
                 std::holds_alternative<cmd::SetGoal>(command.payload) ||
                 std::holds_alternative<cmd::ChangeGoal>(command.payload) ||
                 std::holds_alternative<cmd::SetPlayerDynasty>(command.payload)))
                return reject(Rejection::NotAuthorized, "start commands require the external day-zero queue");
            return validate_command(world, command, content);
        }();
        if (verdict && source == CommandSource::External &&
            std::holds_alternative<cmd::SetFeudLevel>(command.payload)) {
            verdict = reject(Rejection::NotAuthorized, "feud levels are internal only");
        }
        if (verdict && source == CommandSource::External && command.actor != kDeveloperActor &&
            (std::holds_alternative<cmd::FireEvent>(command.payload) ||
             std::holds_alternative<cmd::SetEventFlag>(command.payload) ||
             std::holds_alternative<cmd::SetEventVariable>(command.payload))) {
            verdict = reject(Rejection::NotAuthorized, "external event commands require the developer actor");
        }
        if (verdict && source == CommandSource::External &&
            ((!command.actor.valid() && (std::holds_alternative<cmd::PressClaim>(command.payload) ||
                                         std::holds_alternative<cmd::WithdrawClaim>(command.payload))) ||
             std::holds_alternative<cmd::SetRealmState>(command.payload) ||
             std::holds_alternative<cmd::SetRealmInput>(command.payload))) {
            verdict = reject(Rejection::NotAuthorized, "realm commands are system only");
        }
        if (verdict && source == CommandSource::External && internal_court) {
            constexpr auto code = CourtDenial::InternalOnly;
            verdict = Result<void, CommandError>::err(
                {Rejection::NotAuthorized, court_denial_key(code).data(), static_cast<std::uint16_t>(code)});
        }
        const auto* conscription = std::get_if<cmd::ConscriptRecruits>(&command.payload);
        const bool crown_conscription =
            conscription && !command.actor.valid() && world.exists(conscription->province) &&
            world.economy_present() &&
            world.economy().provinces.owner_kind[conscription->province.index()] ==
                static_cast<std::uint8_t>(economy::OwnerKind::Crown);
        if (verdict && source == CommandSource::External &&
            (army::requires_internal(command) || crown_conscription)) {
            verdict = army::verdict({{army::ArmyDenial::NotSystem}});
        }
        DynastyId next_regency;
        CharacterId excluded;
        CharacterId partition_predecessor;
        bool disputed_partition = false;
        if (verdict.has_value()) {
            if (dismissal != nullptr) {
                const auto& row = *world.family_regency(dismissal->dynasty);
                std::get<cmd::DismissRegent>(entry.command.payload).ward = row.ward;
                if (dismissal->reason == cmd::RegencyEndReason::Dismissed ||
                    dismissal->reason == cmd::RegencyEndReason::RegentDied ||
                    dismissal->reason == cmd::RegencyEndReason::WardChanged) {
                    next_regency = row.dynasty;
                    if (dismissal->reason == cmd::RegencyEndReason::Dismissed) {
                        excluded = row.regent;
                    } else if (dismissal->reason == cmd::RegencyEndReason::RegentDied) {
                        excluded = row.excluded;
                    }
                }
            } else if (content.succession != nullptr) {
                if (const auto* accession = std::get_if<cmd::Succeed>(&command.payload)) {
                    next_regency = accession->dynasty;
                    if (world.dynasties().succession_law[next_regency.index()] == SuccessionLaw::Partition) {
                        partition_predecessor = succession_predecessor(world, next_regency);
                    }
                } else if (const auto* opening = std::get_if<cmd::OpenSuccessionDispute>(&command.payload)) {
                    next_regency = opening->dynasty;
                } else if (const auto* resolution =
                               std::get_if<cmd::ResolveSuccessionDispute>(&command.payload)) {
                    next_regency = resolution->dynasty;
                    if (resolution->winner.valid() &&
                        world.dynasties().succession_law[next_regency.index()] == SuccessionLaw::Partition) {
                        partition_predecessor = world.family_dispute(next_regency)->predecessor;
                        disputed_partition = true;
                    }
                    if (const auto* row = world.family_regency(next_regency)) {
                        internal({{},
                                  cmd::DismissRegent{
                                      next_regency, cmd::RegencyEndReason::DisputeResolved, row->ward}});
                    }
                } else if (const auto* appointment = std::get_if<cmd::SetDynastyHead>(&command.payload)) {
                    next_regency = appointment->dynasty;
                }
            }
            if (departed_heads != nullptr) {
                if (const auto* death = std::get_if<cmd::Die>(&command.payload)) {
                    const DynastyId dynasty = world.characters().dynasty[death->character.index()];
                    if (dynasty.valid() && world.dynasties().head[dynasty.index()] == death->character) {
                        DepartedHead departure{dynasty, death->character, {}};
                        if (content.succession != nullptr &&
                            world.dynasties().succession_law[dynasty.index()] == SuccessionLaw::Partition) {
                            departure.partition_estate = inheritable_estate(world, dynasty, death->character);
                        }
                        const auto position =
                            std::ranges::lower_bound(*departed_heads, dynasty, {}, &DepartedHead::dynasty);
                        if (position != departed_heads->end() && position->dynasty == dynasty) {
                            *position = std::move(departure);
                        } else {
                            departed_heads->insert(position, std::move(departure));
                        }
                    }
                }
            }
            if (auto* change = std::get_if<cmd::AdjustFavor>(&entry.command.payload)) {
                change->crossed =
                    court::favor_crossing(world, *content.court, change->dynasty, change->delta_x100);
            }
            const auto* to_apply = &command;
            if (auto* change = std::get_if<cmd::AdjustSuspicion>(&entry.command.payload)) {
                change->crossed = crisis::suspicion_after(
                                      world, change->dynasty, change->delta_x100, content.crisis->balance)
                                      .crossed;
                to_apply = &entry.command;
            }
            if (const auto* input = std::get_if<cmd::SetRealmInput>(&command.payload)) {
                authority.record(*input);
            } else if (auto* state = std::get_if<cmd::SetRealmState>(&entry.command.payload);
                       state && state->kind == cmd::SetRealmState::kMonthly) {
                crisis::settle_monthly(world, *content.crisis, authority, *state);
                to_apply = &entry.command;
            }
            const auto* transfer = std::get_if<cmd::TransferThrone>(&entry.command.payload);
            if (transfer) {
                followups = crisis::throne_followups(world, *transfer, content);
                to_apply = &entry.command;
            } else if (const auto* appointment = std::get_if<cmd::DecideAppointment>(&command.payload)) {
                followups = appointment_followups(world, *appointment, content);
            } else if (const auto* dismiss = std::get_if<cmd::DismissOffice>(&command.payload);
                       dismiss != nullptr && dismiss->disgrace_days > 0) {
                followups = disgrace_followups(world, *dismiss, content);
            } else if (const auto* death = std::get_if<cmd::Die>(&command.payload);
                       death != nullptr && content.court && world.court_disgrace(death->character)) {
                // A later order in this batch may need the freed slot.
                followups.push_back({{}, cmd::EndDisgrace{death->character}});
            } else if (const auto* stance = std::get_if<cmd::ApplyFaithStance>(&command.payload)) {
                // A cancelled or superseded change must never issue its penalties.
                followups = religion::stance_followups(world, *stance, content);
            } else if (const auto* donation = std::get_if<cmd::DonateToChurch>(&command.payload)) {
                if (auto cost = religion::donation_favor_cost(world, *donation, content))
                    followups.push_back({DynastyId{}, *cost});
            }
            if (content.crisis) {
                settlement = crisis::capture_settlement(world, *to_apply, parent);
                disclosure = crisis::investigation_effects(world, *to_apply, content, parent, followups);
                if (const auto* report = std::get_if<cmd::ResolveDenunciation>(&command.payload);
                    report && command_changes) {
                    const auto& row = *world.find_crisis_denunciation(report->id);
                    const auto informer = disclosure.informer.valid()
                                              ? world.dynasties().head[disclosure.informer.index()]
                                              : CharacterId{};
                    command_changes->investigations.push_back({log.size() - command_changes->begin,
                                                               row.denouncer,
                                                               row.accused,
                                                               informer,
                                                               disclosure.plot,
                                                               0});
                }
            }
            if (source == CommandSource::External && command_changes && content.game_rules) {
                game::capture_player_decision(world, *to_apply, content, *command_changes, log.size());
            }
            apply_command(world, *to_apply, content, command_changes, log.size());
            if (transfer) {
                authority = crisis::AuthorityBatch{world.crisis().realm.authority_x100, 0, true};
                if (transfer->to.valid()) {
                    const auto house = world.crisis().realm.throne_house;
                    if (world.dynasties().head[house.index()] == transfer->to)
                        next_regency = house;
                }
            }
            ++stats.applied;
        } else {
            entry.outcome = verdict.error().reason;
            if (adjustment != nullptr && source == CommandSource::Internal) {
                diplomacy::record_adjust_relation_rejection(world, *adjustment, verdict.error());
            }
            ++stats.rejected;
        }
        log.append(entry);
        if (entry.accepted() && content.crisis) {
            if (const auto change = crisis::phase_response(world, entry.command, content))
                internal({{}, *change});
        }
        for (const auto& effect : followups)
            internal(effect, disclosure);
        followups.clear();
        if (settlement) {
            crisis::settle_consequences(
                world, *settlement, content, authority, [&](const Command& action) { internal(action); });
        }
        if (partition_predecessor.valid() && world.economy_present()) {
            std::vector<ProvinceId> direct_estate;
            auto estate = world.provinces_of(next_regency);
            if (!disputed_partition) {
                const DepartedHead* departure = nullptr;
                if (departed_heads != nullptr) {
                    const auto position =
                        std::ranges::lower_bound(*departed_heads, next_regency, {}, &DepartedHead::dynasty);
                    if (position != departed_heads->end() && position->dynasty == next_regency &&
                        position->predecessor == partition_predecessor) {
                        departure = &*position;
                    }
                }
                direct_estate = departure != nullptr
                                    ? departure->partition_estate
                                    : inheritable_estate(world, next_regency, partition_predecessor);
                const auto& administrators = world.economy().provinces.administrator;
                std::erase_if(direct_estate,
                              [&](ProvinceId province) { return administrators[province.index()].valid(); });
                estate = direct_estate;
            }
            if (auto partition = plan_estate_partition(
                    world, *content.succession, next_regency, partition_predecessor, estate)) {
                internal({{}, std::move(*partition)});
            }
        }
        if (next_regency.valid()) {
            if (const auto appointment =
                    choose_regent(world, succession_or_default(content.succession), next_regency, excluded)) {
                internal({{}, *appointment});
            }
        }
    }
    return stats;
}
}  // namespace

ApplyStats process_commands(World& world,
                            std::span<const Command> commands,
                            CommandSource source,
                            CommandLog& log,
                            const CommandContent& content,
                            std::vector<DepartedHead>* departed_heads,
                            ApplyStats* internal_followups,
                            CommandChanges* command_changes) {
    return process_batch(
        world, commands, source, log, content, departed_heads, internal_followups, command_changes, {});
}

}  // namespace pat::sim
