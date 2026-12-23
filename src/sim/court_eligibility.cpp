// Eligibility of a candidate for an office seat (E10-T05, docs/dev/court-model.md section 8.1); see
// court/eligibility.hpp.

#include "pat/core/fixed.hpp"
#include "pat/sim/court/eligibility.hpp"
#include "pat/sim/court/invariants.hpp"
#include "pat/sim/family/tables.hpp"
#include "pat/sim/marriage_check.hpp"
#include "pat/sim/relations_rules.hpp"
#include "pat/sim/traits.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace pat::sim {

bool religion::house_barred_from_office(const World& world, DynastyId house) {
    return world.religion_enabled() && world.religion().church.policy >= ChurchPolicy::Normal &&
           world.dynasty_faith(house).stance == FaithStance::Schism;
}

namespace {

bool holds_favourite(const OfficeDef* def) {
    return def != nullptr && def->group == OfficeGroup::Favourite;
}

void add_person_denials(const World& world,
                        const CourtRules& rules,
                        const OfficeDef& def,
                        CharacterId candidate,
                        const OfficeEligibilityContext& context,
                        Date on,
                        OfficeDenials& out) {
    const auto add = [&out](CourtDenial code, std::int32_t a = 0, std::int32_t b = 0) {
        out.push_back({code, a, b});
    };
    const CharacterTable& people = world.characters();
    const std::size_t index = candidate.index();
    const OfficeRequirements& req = def.requirements;
    const DynastyId dynasty = people.dynasty[index];
    const bool has_dynasty = world.exists(dynasty);

    const std::int32_t age = age_years(people.birth_date[index], on);
    if (age < req.min_age) {
        add(CourtDenial::TooYoung, age, req.min_age);
    }
    const Sex sex = people.sex[index];
    if ((req.sex_allowed == SexRule::Male && sex != Sex::Male) ||
        (req.sex_allowed == SexRule::Female && sex != Sex::Female)) {
        add(CourtDenial::SexNotAllowed);
    }
    const std::int32_t honor = has_dynasty ? world.dynasties().honor[dynasty.index()] : 0;
    if (honor < req.min_honor) {
        add(CourtDenial::RankTooLow, honor, req.min_honor);
    }
    for (std::size_t skill = 0; skill < kCourtSkillCount; ++skill) {
        const std::int32_t level = req.min_skill[skill];
        if (level > 0 && people.skills[index][skill] < core::Fixed32::from_int(level)) {
            add(CourtDenial::SkillTooLow, static_cast<std::int32_t>(skill), level);
        }
    }
    const auto& traits = people.traits[index];
    for (const std::uint16_t trait : req.not_traits) {
        if (trait != 0 && std::find(traits.begin(), traits.end(), trait) != traits.end()) {
            add(CourtDenial::ForbiddenTrait, trait);
        }
    }
    if (const family::PersonStatus* status = world.family_status(candidate)) {
        if ((status->flags & family::kPersonTonsured) != 0) {
            add(CourtDenial::Tonsured);
        }
        if ((status->flags & family::kPersonDisowned) != 0) {
            add(CourtDenial::Disowned);
        }
    }
    if (const court::Disgrace* disgrace = world.court_disgrace(candidate);
        disgrace != nullptr && disgrace->until > on) {
        add(CourtDenial::Disgraced, disgrace->until - on);
    }
    const bool restricted_appointment = def.faith_required && context.recheck_office == 0 &&
                                        religion::house_barred_from_office(world, dynasty);
    if (restricted_appointment || (context.faith != nullptr && context.faith_reference.valid() &&
                                   !context.faith->allows(world, candidate, context.faith_reference))) {
        add(CourtDenial::FaithMismatch);
    }

    // Offices per person: the favourite does not count, and holds no second favourite seat.
    const bool target_favourite = holds_favourite(&def);
    std::int32_t counted = 0;
    std::int32_t first_counted = 0;
    std::int32_t favourite_held = 0;
    const auto offices = world.court_offices_of(candidate);
    for (const court::OfficeId id : offices) {
        if (id == context.recheck_office) {
            continue;
        }
        const court::Office* held = world.find_court_office(id);
        if (held == nullptr) {
            continue;
        }
        if (holds_favourite(rules.find_office(held->type))) {
            favourite_held = held->type;
        } else if (counted++ == 0) {
            first_counted = held->type;
        }
    }
    const bool holder_full = context.recheck_office == 0 && offices.size() >= court::kMaxOfficesPerHolder;
    if (holder_full ||
        (target_favourite ? favourite_held != 0 : counted >= rules.balance.max_offices_per_person)) {
        add(CourtDenial::AlreadyHoldsOffice, target_favourite ? favourite_held : first_counted);
    }

    if (context.petitioner.valid() && dynasty != context.petitioner) {
        add(CourtDenial::NotInHouse);
    }
    if (has_dynasty && age < kComingOfAgeYears && world.dynasties().head[dynasty.index()] == candidate) {
        add(CourtDenial::ChildHead);
    }
    if (has_dynasty && context.recheck_office == 0 &&
        cooperation_with_head(world, candidate, CooperationKind::Office).denial == FeudDenial::FeudRefusal) {
        add(CourtDenial::FeudRefusal);
    }
}

void add_seat_denials(const World& world,
                      const OfficeDef& def,
                      std::uint32_t locus,
                      const OfficeEligibilityContext& context,
                      Date on,
                      OfficeDenials& out) {
    if (court_seat_problem(world, def, locus, nullptr) != nullptr) {
        out.push_back({CourtDenial::NoSuchSeat, 0, 0});
    } else if (const court::Office* held = world.court_office_at(def.slot, locus);
               held != nullptr && held->id != context.recheck_office) {
        out.push_back({CourtDenial::SeatOccupied, 0, 0});
    }
    if (const auto denial = office_date_denial(def, on); denial.code != CourtDenial::None) {
        out.push_back(denial);
    }
}

}  // namespace

bool court_seat_open(const World& world, const OfficeDef& def, std::uint32_t locus) {
    return court_seat_problem(world, def, locus, nullptr) == nullptr &&
           office_date_denial(def, world.today()).code == CourtDenial::None;
}

OfficeDenial office_date_denial(const OfficeDef& definition, Date on) noexcept {
    if (definition.from_date != kNoDate && on < definition.from_date) {
        return {CourtDenial::DateWindowClosed, definition.from_date - on, 0};
    }
    if (definition.to_date != kNoDate && on > definition.to_date) {
        return {CourtDenial::DateWindowClosed, 0, 0};
    }
    return {};
}

bool office_trait_available(const World& world,
                            const OfficeDef& definition,
                            CharacterId candidate,
                            const TraitCatalog* traits) {
    if (definition.grants_trait == 0)
        return true;
    if (traits == nullptr)
        return false;
    const auto status = check_grant_trait(world, *traits, candidate, definition.grants_trait);
    return status == TraitStatus::Ok || status == TraitStatus::AlreadyPresent;
}

bool is_soft_office_denial(CourtDenial code) noexcept {
    return code == CourtDenial::RankTooLow || code == CourtDenial::SkillTooLow;
}

bool office_denials_block(const OfficeDenials& denials, bool exceptional) noexcept {
    return std::any_of(denials.begin(), denials.end(), [exceptional](const OfficeDenial& denial) {
        return !exceptional || !is_soft_office_denial(denial.code);
    });
}

OfficeDenials check_office_eligibility(const World& world,
                                       const CourtRules& rules,
                                       court::OfficeTypeId type,
                                       std::uint32_t locus,
                                       CharacterId candidate,
                                       const OfficeEligibilityContext& context) {
    OfficeDenials out;
    const OfficeDef* def = rules.find_office(type);
    if (def == nullptr) {
        out.push_back({CourtDenial::NoSuchOfficeType, 0, 0});
        return out;
    }
    const Date on = context.on == kNoDate ? world.today() : context.on;
    if (world.is_alive(candidate)) {
        add_person_denials(world, rules, *def, candidate, context, on, out);
    } else {
        out.push_back({CourtDenial::NotAlive, 0, 0});
    }
    add_seat_denials(world, *def, locus, context, on, out);
    // Appended in code order already except for repeated codes; a stable sort keeps the contract
    // explicit should a check move.
    std::stable_sort(out.begin(), out.end(), [](const OfficeDenial& x, const OfficeDenial& y) {
        if (x.code != y.code) {
            return x.code < y.code;
        }
        return x.a < y.a;
    });
    return out;
}

}  // namespace pat::sim
