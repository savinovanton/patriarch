#include "pat/sim/roster_commands.hpp"

#include "pat/sim/succession_commands.hpp"

#include <algorithm>
#include <initializer_list>

namespace pat::sim {

std::string_view to_string(Rejection reason) noexcept {
    switch (reason) {
        case Rejection::None:
            return "accepted";
        case Rejection::UnknownEntity:
            return "unknown entity";
        case Rejection::NotAuthorized:
            return "not authorized";
        case Rejection::InvalidArgument:
            return "invalid argument";
        case Rejection::InvalidState:
            return "invalid state";
    }
    return "?";
}

namespace roster {
namespace {
using core::Result;
constexpr auto kZeroFixed = core::Fixed32::zero();
Result<void, CommandError> reject(Rejection reason, const char* detail) {
    return Result<void, CommandError>::err(CommandError{reason, detail});
}
Result<void, CommandError> accept() {
    return Result<void, CommandError>::ok();
}
Result<void, CommandError> roster_actor(const World& world, DynastyId actor, bool allow_unknown) {
    if (actor == kDeveloperActor)
        return reject(Rejection::NotAuthorized, "command requires developer mode");
    if (!allow_unknown && unknown_actor(world, actor))
        return reject(Rejection::UnknownEntity, "unknown actor");
    return accept();
}
}  // namespace

[[nodiscard]] bool may_act_for(DynastyId actor, DynastyId owner) noexcept {
    return !actor.valid() || actor == owner;
}

Result<void, CommandError> trait_verdict(TraitStatus status) {
    switch (status) {
        case TraitStatus::Ok:
            return accept();
        case TraitStatus::NotAlive:
            return reject(Rejection::UnknownEntity, "unknown or dead character");
        case TraitStatus::Unknown:
            return reject(Rejection::UnknownEntity, "unknown trait");
        case TraitStatus::AlreadyPresent:
            return reject(Rejection::InvalidState, "the character already has this trait");
        case TraitStatus::Missing:
            return reject(Rejection::InvalidState, "the character does not have this trait");
        case TraitStatus::SlotsFull:
            return reject(Rejection::InvalidState, "the character has no free trait slot");
        case TraitStatus::Opposite:
            return reject(Rejection::InvalidArgument, "the character has the opposite trait");
        case TraitStatus::CongenitalLimit:
            return reject(Rejection::InvalidArgument, "the congenital trait limit is three");
        case TraitStatus::InvalidSet:
            return reject(Rejection::InvalidArgument, "the trait set is not valid");
    }
    return reject(Rejection::InvalidArgument, "unknown trait status");
}

Result<void, CommandError>
check_parents(const World& world, CharacterId father, CharacterId mother, Date birth_date) {
    if (world.dynasty_mode()) {
        // The family tree of dynasty mode needs real ancestors (GDD 01 section 13.3).
        for (const CharacterId parent : {father, mother}) {
            if (parent.valid() && world.is_alive(parent) &&
                world.characters().birth_date[parent.index()] >= birth_date) {
                return reject(Rejection::InvalidArgument, "a parent must be born before the child");
            }
        }
    }
    if (father.valid()) {
        if (!world.is_alive(father)) {
            return reject(Rejection::UnknownEntity, "father does not exist");
        }
        if (world.characters().sex[father.index()] != Sex::Male) {
            return reject(Rejection::InvalidArgument, "father must be male");
        }
    }
    if (mother.valid()) {
        if (!world.is_alive(mother)) {
            return reject(Rejection::UnknownEntity, "mother does not exist");
        }
        if (world.characters().sex[mother.index()] != Sex::Female) {
            return reject(Rejection::InvalidArgument, "mother must be female");
        }
    }
    return accept();
}

Result<void, CommandError> check_person(const World& world,
                                        const TraitCatalog* traits,
                                        const CharacterInit& init,
                                        bool dynasty_may_be_none) {
    if (!world.exists(init.dynasty) && !(dynasty_may_be_none && !init.dynasty.valid())) {
        return reject(Rejection::UnknownEntity, "unknown dynasty");
    }
    if (!is_sane_date(init.birth_date) || init.birth_date > world.today()) {
        return reject(Rejection::InvalidArgument, "birth date is in the future or implausible");
    }
    if (!world.can_create_character()) {
        return reject(Rejection::InvalidState, "the character table is full");
    }
    if (init.sex != Sex::Male && init.sex != Sex::Female) {
        return reject(Rejection::InvalidArgument, "unknown sex");
    }
    if (static_cast<std::uint8_t>(init.legitimacy) >= kLegitimacyCount) {
        return reject(Rejection::InvalidArgument, "unknown legitimacy");
    }
    if (init.health < kZeroFixed || init.health > kScaleMax) {
        return reject(Rejection::InvalidArgument, "health must be within 0..100");
    }
    for (const core::Fixed32 skill : init.skills) {
        if (skill < kZeroFixed || skill > kSkillMax) {
            return reject(Rejection::InvalidArgument, "skills must be within 0..20");
        }
    }
    for (const core::Fixed32 scale : {init.fertility, init.stress, init.piety}) {
        if (scale < kZeroFixed || scale > kScaleMax) {
            return reject(Rejection::InvalidArgument, "fertility, stress and piety must be within 0..100");
        }
    }
    for (const core::Fixed32 value : {init.ambition, init.loyalty_head, init.loyalty_emperor}) {
        if (value < -kSignedScaleMax || value > kSignedScaleMax) {
            return reject(Rejection::InvalidArgument, "ambition and loyalties must be within -100..100");
        }
    }
    if (!traits_are_canonical(init.traits)) {
        return reject(Rejection::InvalidArgument, "traits must be sorted, unique and packed");
    }
    if (traits != nullptr) {
        const auto verdict = trait_verdict(check_trait_set(*traits, init.traits));
        if (!verdict) {
            return verdict;
        }
    }
    if (init.education.focus > kEducationFocusCount || init.education.level > kMaxEducationLevel) {
        return reject(Rejection::InvalidArgument, "education focus or level out of range");
    }
    if (init.education.tutor.valid() && !world.is_alive(init.education.tutor)) {
        return reject(Rejection::UnknownEntity, "the tutor does not exist");
    }
    if (init.branch.valid() &&
        (!world.exists(init.branch) || world.branches().dynasty[init.branch.index()] != init.dynasty)) {
        return reject(Rejection::InvalidArgument, "the branch does not belong to the dynasty");
    }
    if (!planned_death_is_valid(init.birth_date, init.planned_death)) {
        return reject(Rejection::InvalidArgument, "planned death lies outside the lifetime");
    }
    return accept();
}

Result<void, CommandError>
validate(const World& world, DynastyId actor, const cmd::CreatePerson& c, const CommandContent& content) {
    if (const auto verdict = roster_actor(world, actor, false); !verdict)
        return verdict;
    if (actor.valid()) {
        return reject(Rejection::NotAuthorized, "only the system may create persons directly");
    }
    if (const auto verdict = check_person(world, content.traits, c.init); !verdict) {
        return verdict;
    }
    return check_parents(world, c.init.father, c.init.mother, c.init.birth_date);
}

Result<void, CommandError>
validate(const World& world, DynastyId actor, const cmd::Marry& c, const CommandContent&) {
    if (const auto verdict = roster_actor(world, actor, false); !verdict)
        return verdict;
    if (actor.valid()) {
        return reject(Rejection::NotAuthorized, "only the system may marry characters");
    }
    if (!world.dynasty_mode()) {
        return reject(Rejection::InvalidState, "marriages need dynasty mode");
    }
    if (!world.is_alive(c.a) || !world.is_alive(c.b)) {
        return reject(Rejection::UnknownEntity, "unknown or dead character");
    }
    if (c.a == c.b) {
        return reject(Rejection::InvalidArgument, "a character cannot marry itself");
    }
    if (world.is_tonsured(c.a) || world.is_tonsured(c.b)) {
        return reject(Rejection::InvalidState, "a tonsured person cannot marry");
    }
    const CharacterTable& t = world.characters();
    if (t.spouse[c.a.index()].valid() || t.spouse[c.b.index()].valid()) {
        return reject(Rejection::InvalidState, "already married");
    }
    if (t.marriages[c.a.index()] >= kMaxMarriages || t.marriages[c.b.index()] >= kMaxMarriages) {
        return reject(Rejection::InvalidState, "a person may marry at most three times");
    }
    const auto& ex = t.ex_spouses[c.a.index()];
    if (std::find(ex.begin(), ex.end(), c.b) != ex.end()) {
        return reject(Rejection::InvalidState, "these two have been married to each other before");
    }
    return accept();
}

Result<void, CommandError>
validate(const World& world, DynastyId actor, const cmd::SetDynastyHead& c, const CommandContent&) {
    if (const auto verdict = roster_actor(world, actor, false); !verdict)
        return verdict;
    if (!world.exists(c.dynasty)) {
        return reject(Rejection::UnknownEntity, "unknown dynasty");
    }
    if (!may_act_for(actor, c.dynasty)) {
        return reject(Rejection::NotAuthorized, "the actor may not change another dynasty's head");
    }
    if (world.family_regency(c.dynasty) != nullptr && c.head != world.dynasties().head[c.dynasty.index()]) {
        return reject(Rejection::InvalidState, "an active regency already governs this dynasty");
    }
    if (c.head.valid()) {
        if (world.family_dispute(c.dynasty) != nullptr) {
            return reject(Rejection::InvalidState, "an open dispute already governs this vacancy");
        }
        if (!world.is_alive(c.head)) {
            return reject(Rejection::UnknownEntity, "unknown or dead character");
        }
        if (world.is_tonsured(c.head)) {
            return reject(Rejection::InvalidState, "a tonsured person cannot head a dynasty");
        }
        if (world.characters().dynasty[c.head.index()] != c.dynasty) {
            return reject(Rejection::InvalidState, "the new head is not a member of the dynasty");
        }
    }
    return accept();
}

Result<void, CommandError>
validate(const World& world, DynastyId actor, const cmd::SetHeir& c, const CommandContent& content) {
    if (const auto verdict = roster_actor(world, actor, true); !verdict)
        return verdict;
    return validate_succession_command(world, succession_or_default(content.succession), actor, c);
}

void apply(World& world, DynastyId, const cmd::CreatePerson& c, const CommandContent&) {
    (void)world.create_character(c.init);
}
bool apply(World& world, DynastyId, const cmd::Marry& c, const CommandContent&) {
    return world.marry(c.a, c.b);
}
void apply(World& world, DynastyId, const cmd::SetDynastyHead& c, const CommandContent&) {
    (void)world.set_dynasty_head(c.dynasty, c.head);
}
void apply(World& world, DynastyId actor, const cmd::SetHeir& c, const CommandContent& content) {
    apply_succession_command(world, succession_or_default(content.succession), actor, c, content.relations);
}

}  // namespace roster
}  // namespace pat::sim
