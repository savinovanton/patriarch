#include "pat/sim/world.hpp"

#include "pat/core/assert.hpp"
#include "pat/core/hash_stream.hpp"
#include "pat/sim/kinship.hpp"
#include "pat/sim/succession.hpp"

#include <algorithm>
#include <format>
#include <tuple>
#include <utility>

#include "sorted_rows.hpp"
#include "throne_vacancy.hpp"
#include "world_helpers.hpp"

namespace pat::sim {

namespace {

using detail::born_before;
using detail::rebuilt_birthday_due;

constexpr core::Fixed32 kZero = core::Fixed32::zero();

[[nodiscard]] core::Fixed32 clamp_skill(core::Fixed32 v) noexcept {
    return std::clamp(v, kZero, kSkillMax);
}
[[nodiscard]] core::Fixed32 clamp_scale(core::Fixed32 v) noexcept {
    return std::clamp(v, kZero, kScaleMax);
}
[[nodiscard]] core::Fixed32 clamp_signed_scale(core::Fixed32 v) noexcept {
    return std::clamp(v, -kSignedScaleMax, kSignedScaleMax);
}
/// Due date of the first birthday entry of a character created now: a newborn gets its "year 0"
/// roll on the birth date, everyone else on the next anniversary (ADR-0006 D4).
[[nodiscard]] Date first_birthday_due(Date birth, Date today) noexcept {
    return birth >= today ? birth : next_anniversary_on_or_after(birth, today);
}

[[nodiscard]] int chronicle_priority(ChronicleKind kind) noexcept {
    switch (kind) {
        case ChronicleKind::HeadChanged:
        case ChronicleKind::Extinction:
            return 2;
        case ChronicleKind::Birth:
        case ChronicleKind::Death:
            return 1;
        case ChronicleKind::Note:
            return 0;
    }
    return 0;
}

}  // namespace

std::string ext_part_name(std::size_t number) {
    switch (static_cast<ExtPart>(number)) {
        case ExtPart::Mode:
            return "mode";
        case ExtPart::CharacterExt:
            return "character_ext";
        case ExtPart::Archive:
            return "archive";
        case ExtPart::DynastyExt:
            return "dynasty_ext";
        case ExtPart::Pregnancy:
            return "pregnancy";
        case ExtPart::Chronicle:
            return "chronicle";
        case ExtPart::Opinion:
            return "opinion";
        case ExtPart::Kinship:
            return "kinship";
        case ExtPart::Negotiation:
            return "negotiation";
        case ExtPart::Betrothal:
            return "betrothal";
        case ExtPart::MarriageRecord:
            return "marriage_record";
        case ExtPart::PersonStatus:
            return "person_status";
        case ExtPart::Succession:
            return "succession";
        case ExtPart::Regency:
            return "regency";
        case ExtPart::Dispute:
            return "dispute";
        case ExtPart::MarriageRefusals:
            return "marriage_refusals";
        case ExtPart::Economy:
            return "economy";
        case ExtPart::EventFlagsVars:
            return "event_flags_vars";
        case ExtPart::EventTimersCooldowns:
            return "event_timers_cooldowns";
        case ExtPart::EventChainsModifiers:
            return "event_chains_modifiers";
        case ExtPart::EventQueue:
            return "event_queue";
        case ExtPart::EventHistoryJournal:
            return "event_history_journal";
        case ExtPart::EventMeta:
            return "event_meta";
        case ExtPart::CourtMeta:
            return "court_meta";
        case ExtPart::CourtOffice:
            return "court_office";
        case ExtPart::CourtVacancy:
            return "court_vacancy";
        case ExtPart::CourtPetition:
            return "court_petition";
        case ExtPart::CourtServant:
            return "court_servant";
        case ExtPart::CourtFavor:
            return "court_favor";
        case ExtPart::Feud:
            return "feud";
        case ExtPart::CourtPortfolio:
            return "court_portfolio";
        case ExtPart::Influence:
            return "influence";
        case ExtPart::Realm:
            return "realm";
        case ExtPart::Suspicion:
            return "suspicion";
        case ExtPart::Throne:
            return "throne";
        case ExtPart::Plots:
            return "plots";
        case ExtPart::Denunciation:
            return "denunciation";
        case ExtPart::Stance:
            return "stance";
        case ExtPart::CoupLog:
            return "coup_log";
        case ExtPart::ArmyMeta:
            return "army_meta";
        case ExtPart::Army:
            return "army";
        case ExtPart::ArmyOrder:
            return "army_order";
        case ExtPart::Fortress:
            return "fortress";
        case ExtPart::Siege:
            return "siege";
        case ExtPart::Front:
            return "front";
        case ExtPart::BattleLog:
            return "battle_log";
        case ExtPart::AiAgents:
            return "ai_agents";
        case ExtPart::AiGoals:
            return "ai_goals";
        case ExtPart::AiFrames:
            return "ai_frames";
        case ExtPart::AiLog:
            return "ai_log";
        case ExtPart::Diplomacy:
            return "diplomacy";
        case ExtPart::Religion:
            return "religion";
        case ExtPart::Game:
            return "game";
        case ExtPart::MarriageSearch:
            return "marriage_search";
    }
    return std::format("ext[{}]", number);
}

World::World(Date start, std::uint64_t seed) : calendar_(start), rng_(seed) {}

// ---- mode ---------------------------------------------------------------------------------------

bool World::enable_dynasty_mode() {
    if (dynasty_mode()) {
        return true;
    }
    if (!characters_.ids.free_list().empty()) {
        return false;  // a freed id would be reused: the one thing dynasty mode must never do
    }
    // Dynasty mode keeps the family tree consistent; E1 worlds may carry parent references that
    // would break it (a parent of the wrong sex or born after the child, a stale slot).
    for (const CharacterId child : living_) {
        const std::size_t i = child.index();
        const CharacterId father = characters_.father[i];
        const CharacterId mother = characters_.mother[i];
        if ((father.valid() && !parent_link_is_valid(child, father, Sex::Male)) ||
            (mother.valid() && !parent_link_is_valid(child, mother, Sex::Female))) {
            return false;
        }
    }
    flags_ |= kWorldFlagDynastyMode;
    rebuild_derived_indexes();
    return true;
}

// ---- dynasties ----------------------------------------------------------------------------------

DynastyId World::create_dynasty(core::StringId name) {
    const DynastyId id(static_cast<std::uint32_t>(dynasties_.size()));
    dynasties_.name.push_back(name);
    dynasties_.head.emplace_back();
    dynasties_.honor.push_back(0);
    dynasties_.unity.push_back(kDefaultUnity);
    dynasties_.prestige.push_back(kDefaultPrestige);
    dynasties_.succession_law.push_back(SuccessionLaw::Majorat);
    members_.emplace_back();
    owned_provinces_.emplace_back();
    if (economy_.meta.present != 0) {
        economy_add_dynasty_rows();
    }
    return id;
}

bool World::set_dynasty_head(DynastyId dynasty,
                             CharacterId head,
                             std::uint16_t param,
                             CharacterId predecessor) {
    if (!exists(dynasty)) {
        return false;
    }
    if (head.valid()) {
        if (!is_alive(head) || is_tonsured(head) || characters_.dynasty[head.index()] != dynasty ||
            family_dispute(dynasty) != nullptr) {
            return false;
        }
    }
    const CharacterId previous = dynasties_.head[dynasty.index()];
    if (param != 0 && (!head.valid() || param > static_cast<std::uint16_t>(HeirReason::Kin))) {
        return false;
    }
    if (predecessor.valid() && (param == 0 || previous.valid() || !is_archived(predecessor) ||
                                characters_.dynasty[predecessor.index()] != dynasty)) {
        return false;
    }
    dynasties_.head[dynasty.index()] = head;
    if (dynasty_mode() && is_sane_date(today()) && previous != head) {
        append_chronicle(
            dynasty,
            {today(), ChronicleKind::HeadChanged, predecessor.valid() ? predecessor : previous, head, param});
    }
    return true;
}

void World::add_honor(DynastyId dynasty, std::int32_t delta, StandingReason reason) {
    PAT_ASSERT(exists(dynasty), "add_honor: unknown dynasty");
    if (!exists(dynasty)) {
        return;
    }
    auto& honor = dynasties_.honor[dynasty.index()];
    const auto previous = honor;
    const std::int64_t value = static_cast<std::int64_t>(previous) + delta;
    honor = static_cast<std::int32_t>(std::clamp<std::int64_t>(value, kMinHonor, kMaxHonor));
    if (dynasty_mode()) {
        append_standing_change(
            dynasty, StandingMetric::Honor, reason, core::Fixed32::from_int(honor - previous));
    }
}

void World::set_dynasty_unity(DynastyId dynasty, core::Fixed32 unity, StandingReason reason) {
    PAT_ASSERT(exists(dynasty), "set_dynasty_unity: unknown dynasty");
    if (exists(dynasty)) {
        auto& current = dynasties_.unity[dynasty.index()];
        const auto previous = current;
        current = clamp_scale(unity);
        if (dynasty_mode()) {
            append_standing_change(dynasty, StandingMetric::Unity, reason, current - previous);
        }
    }
}

void World::set_dynasty_succession_law(DynastyId dynasty, SuccessionLaw law) {
    PAT_ASSERT(exists(dynasty), "set_dynasty_succession_law: unknown dynasty");
    PAT_ASSERT(static_cast<std::uint8_t>(law) < kSuccessionLawCount, "set_dynasty_succession_law: bad law");
    if (exists(dynasty) && static_cast<std::uint8_t>(law) < kSuccessionLawCount) {
        dynasties_.succession_law[dynasty.index()] = law;
    }
}

// ---- branches -----------------------------------------------------------------------------------

BranchId World::create_branch(DynastyId dynasty, core::StringId name) {
    PAT_ASSERT(exists(dynasty), "create_branch: unknown dynasty");
    if (!exists(dynasty)) {
        return BranchId();
    }
    const BranchId id(static_cast<std::uint32_t>(branches_.size()));
    branches_.name.push_back(name);
    branches_.dynasty.push_back(dynasty);
    return id;
}

// ---- provinces ----------------------------------------------------------------------------------

ProvinceId World::create_province(core::StringId name, DynastyId owner, core::Fixed32 population) {
    PAT_ASSERT(!owner.valid() || exists(owner), "create_province: unknown owner");
    const ProvinceId id(static_cast<std::uint32_t>(provinces_.size()));
    provinces_.name.push_back(name);
    provinces_.owner.push_back(owner);
    provinces_.population.push_back(population);
    provinces_.development.push_back(1);
    if (exists(owner)) {
        owned_provinces_[owner.index()].insert(id);
    } else {
        provinces_.owner.back() = DynastyId();
    }
    if (economy_.meta.present != 0) {
        economy_add_province_rows(id.index());
    }
    return id;
}

void World::set_province_owner(ProvinceId province, DynastyId owner) {
    PAT_ASSERT(exists(province), "set_province_owner: unknown province");
    PAT_ASSERT(!owner.valid() || exists(owner), "set_province_owner: unknown owner");
    if (!exists(province)) {
        return;
    }
    DynastyId& current = provinces_.owner[province.index()];
    const DynastyId previous = current;
    if (exists(current)) {
        owned_provinces_[current.index()].erase(province);
    }
    current = exists(owner) ? owner : DynastyId();
    if (current.valid()) {
        owned_provinces_[current.index()].insert(province);
    }
    if (current != previous) {
        clear_family_land_grant(province);
    }
    if (economy_.meta.present != 0) {
        // owner_kind == Dynasty <=> there is an owner (economy-model E-S2)
        std::uint8_t& kind = economy_.provinces.owner_kind[province.index()];
        if (current.valid()) {
            kind = static_cast<std::uint8_t>(economy::OwnerKind::Dynasty);
        } else if (kind == static_cast<std::uint8_t>(economy::OwnerKind::Dynasty)) {
            kind = static_cast<std::uint8_t>(economy::OwnerKind::Unowned);
        }
        if (current != previous) {
            economy_release_foreign_administrator(province);
        }
        modifier_cache_.mark(province.index());  // the policy of the new owner decides the levels
    }
}

// ---- characters ---------------------------------------------------------------------------------

void World::reserve_character_headroom(std::size_t extra) {
    const std::size_t n = std::min<std::size_t>(characters_.ids.capacity() + extra, kMaxCharacterIds);
    CharacterTable& c = characters_;
    c.dynasty.reserve(n);
    c.birth_date.reserve(n);
    c.sex.reserve(n);
    c.health.reserve(n);
    c.father.reserve(n);
    c.mother.reserve(n);
    c.name.reserve(n);
    c.branch.reserve(n);
    c.portrait.reserve(n);
    c.legitimacy.reserve(n);
    c.cause_of_death.reserve(n);
    c.death_date.reserve(n);
    c.spouse.reserve(n);
    c.marriages.reserve(n);
    c.ex_spouses.reserve(n);
    c.godparent.reserve(n);
    c.first_child.reserve(n);
    c.next_by_father.reserve(n);
    c.next_by_mother.reserve(n);
    c.skills.reserve(n);
    c.fertility.reserve(n);
    c.stress.reserve(n);
    c.piety.reserve(n);
    c.ambition.reserve(n);
    c.loyalty_head.reserve(n);
    c.loyalty_emperor.reserve(n);
    c.traits.reserve(n);
    c.education_focus.reserve(n);
    c.education_tutor.reserve(n);
    c.education_level.reserve(n);
    c.planned_death.reserve(n);
    member_pos_.reserve(n);
}

void World::grow_character_columns() {
    characters_.dynasty.emplace_back();
    characters_.birth_date.emplace_back();
    characters_.sex.emplace_back();
    characters_.health.emplace_back();
    characters_.father.emplace_back();
    characters_.mother.emplace_back();
    characters_.name.emplace_back();
    characters_.branch.emplace_back();
    characters_.portrait.push_back(0);
    characters_.legitimacy.push_back(Legitimacy::Legitimate);
    characters_.cause_of_death.push_back(0);
    characters_.death_date.push_back(kNoDate);
    characters_.skills.emplace_back();
    characters_.fertility.emplace_back();
    characters_.stress.emplace_back();
    characters_.piety.emplace_back();
    characters_.ambition.emplace_back();
    characters_.loyalty_head.emplace_back();
    characters_.loyalty_emperor.emplace_back();
    characters_.traits.emplace_back();
    characters_.education_focus.push_back(0);
    characters_.education_tutor.emplace_back();
    characters_.education_level.push_back(0);
    characters_.planned_death.push_back(kNoDate);
    characters_.spouse.emplace_back();
    characters_.marriages.push_back(0);
    characters_.ex_spouses.emplace_back();
    characters_.godparent.emplace_back();
    characters_.first_child.emplace_back();
    characters_.next_by_father.emplace_back();
    characters_.next_by_mother.emplace_back();
    member_pos_.push_back(kNoMember);
}

bool World::kin_is_default(std::size_t i) const {
    const CharacterTable& c = characters_;
    return !c.spouse[i].valid() && c.marriages[i] == 0 &&
           c.ex_spouses[i] == std::array<CharacterId, kMaxExSpouses>{} &&
           c.godparent[i] == std::array<CharacterId, kGodparentSlots>{};
}

void World::reset_kinship(std::size_t i) {
    characters_.spouse[i] = CharacterId();
    characters_.marriages[i] = 0;
    characters_.ex_spouses[i] = {};
    characters_.godparent[i] = {};
    characters_.first_child[i] = CharacterId();
    characters_.next_by_father[i] = CharacterId();
    characters_.next_by_mother[i] = CharacterId();
}

bool World::parent_link_is_valid(CharacterId child, CharacterId parent, Sex role) const noexcept {
    return exists(parent) && child.valid() && child.index() < characters_.birth_date.size() &&
           parent != child && characters_.sex[parent.index()] == role &&
           characters_.birth_date[parent.index()] < characters_.birth_date[child.index()];
}

void World::link_child(CharacterId child) {
    CharacterTable& c = characters_;
    for (const Sex role : {Sex::Male, Sex::Female}) {
        const CharacterId parent = role == Sex::Male ? c.father[child.index()] : c.mother[child.index()];
        if (!parent_link_is_valid(child, parent, role)) {
            continue;
        }
        std::vector<CharacterId>& next = role == Sex::Male ? c.next_by_father : c.next_by_mother;
        CharacterId* link = &c.first_child[parent.index()];
        while (link->valid() && born_before(c, *link, child)) {
            link = &next[link->index()];
        }
        next[child.index()] = *link;
        *link = child;
    }
}

void World::rebuild_child_lists() {
    CharacterTable& c = characters_;
    const std::size_t capacity = c.ids.capacity();
    c.first_child.assign(capacity, CharacterId());
    c.next_by_father.assign(capacity, CharacterId());
    c.next_by_mother.assign(capacity, CharacterId());
    if (!dynasty_mode()) {
        return;
    }
    // Sort once and append: linear in the number of links however many children one parent has.
    std::vector<CharacterId> order;
    for (std::size_t i = 0; i < capacity; ++i) {
        if (c.ids.alive_flags()[i] == 0) {
            continue;
        }
        const CharacterId child(static_cast<std::uint32_t>(i));
        if (parent_link_is_valid(child, c.father[i], Sex::Male) ||
            parent_link_is_valid(child, c.mother[i], Sex::Female)) {
            order.push_back(child);
        }
    }
    std::sort(order.begin(), order.end(), [&](CharacterId a, CharacterId b) { return born_before(c, a, b); });
    std::vector<CharacterId> tail(capacity);
    for (const CharacterId child : order) {
        for (const Sex role : {Sex::Male, Sex::Female}) {
            const CharacterId parent = role == Sex::Male ? c.father[child.index()] : c.mother[child.index()];
            if (!parent_link_is_valid(child, parent, role)) {
                continue;
            }
            std::vector<CharacterId>& next = role == Sex::Male ? c.next_by_father : c.next_by_mother;
            CharacterId& last = tail[parent.index()];
            if (last.valid()) {
                next[last.index()] = child;
            } else {
                c.first_child[parent.index()] = child;
            }
            last = child;
        }
    }
}

void World::reset_character_extension(std::size_t i) {
    characters_.name[i] = core::StringId();
    characters_.branch[i] = BranchId();
    characters_.portrait[i] = 0;
    characters_.legitimacy[i] = Legitimacy::Legitimate;
    characters_.cause_of_death[i] = 0;
    characters_.death_date[i] = kNoDate;
    characters_.skills[i] = {};
    characters_.fertility[i] = kZero;
    characters_.stress[i] = kZero;
    characters_.piety[i] = kZero;
    characters_.ambition[i] = kZero;
    characters_.loyalty_head[i] = kZero;
    characters_.loyalty_emperor[i] = kZero;
    characters_.traits[i] = {};
    characters_.education_focus[i] = 0;
    characters_.education_tutor[i] = CharacterId();
    characters_.education_level[i] = 0;
    characters_.planned_death[i] = kNoDate;
}

bool World::character_extension_is_default(std::size_t i) const {
    const CharacterTable& c = characters_;
    return !c.name[i].valid() && !c.branch[i].valid() && c.portrait[i] == 0 &&
           c.legitimacy[i] == Legitimacy::Legitimate && c.cause_of_death[i] == 0 &&
           c.death_date[i] == kNoDate && c.skills[i] == std::array<core::Fixed32, kSkillCount>{} &&
           c.fertility[i] == kZero && c.stress[i] == kZero && c.piety[i] == kZero && c.ambition[i] == kZero &&
           c.loyalty_head[i] == kZero && c.loyalty_emperor[i] == kZero &&
           c.traits[i] == std::array<std::uint16_t, kTraitSlots>{} && c.education_focus[i] == 0 &&
           !c.education_tutor[i].valid() && c.education_level[i] == 0 && c.planned_death[i] == kNoDate;
}

void World::insert_living(CharacterId id) {
    if (living_.empty() || living_.back() < id) {
        living_.push_back(id);
    } else {
        living_.insert(std::lower_bound(living_.begin(), living_.end(), id), id);
    }
}

void World::member_add(DynastyId dynasty, CharacterId id) {
    PAT_ASSERT(member_pos_[id.index()] == kNoMember, "member_add: already a member");
    std::vector<CharacterId>& list = members_[dynasty.index()];
    member_pos_[id.index()] = static_cast<std::uint32_t>(list.size());
    list.push_back(id);
}

bool World::member_remove(DynastyId dynasty, CharacterId id) {
    if (!member_contains(dynasty, id)) {
        return false;
    }
    // Swap-remove: the last member takes the place of the removed one. The order is a function of
    // the sequence of insertions and removals only, and it is part of the saved state.
    std::vector<CharacterId>& list = members_[dynasty.index()];
    const std::uint32_t position = member_pos_[id.index()];
    const CharacterId last = list.back();
    list[position] = last;
    member_pos_[last.index()] = position;
    list.pop_back();
    member_pos_[id.index()] = kNoMember;
    return true;
}

bool World::member_contains(DynastyId dynasty, CharacterId id) const noexcept {
    if (!exists(dynasty) || !id.valid() || id.index() >= member_pos_.size()) {
        return false;
    }
    const std::uint32_t position = member_pos_[id.index()];
    const std::vector<CharacterId>& list = members_[dynasty.index()];
    return position < list.size() && list[position] == id;
}

void World::push_life_events(CharacterId id, Date birthday_due) {
    life_queue_.push(birthday_due, LifeEvent{LifeEventKind::Birthday, id});
    const Date planned = characters_.planned_death[id.index()];
    if (planned != kNoDate) {
        life_queue_.push(planned, LifeEvent{LifeEventKind::PlannedDeath, id});
    }
}

CharacterId World::create_character(const CharacterInit& init) {
    PAT_ASSERT(!init.dynasty.valid() || exists(init.dynasty), "create_character: unknown dynasty");
    PAT_ASSERT(can_create_character(), "create_character: the character table is full");
    if (!can_create_character()) {
        return CharacterId();
    }
    const CharacterId id = characters_.ids.create();
    const std::size_t index = id.index();
    if (index >= characters_.dynasty.size()) {  // fresh slot: grow every column
        grow_character_columns();
    }
    const DynastyId dynasty = exists(init.dynasty) ? init.dynasty : DynastyId();
    characters_.dynasty[index] = dynasty;
    characters_.birth_date[index] = init.birth_date;
    characters_.sex[index] = init.sex;
    characters_.health[index] = init.health;
    characters_.father[index] = init.father;
    characters_.mother[index] = init.mother;

    // Columns added in E7-T02: clamp and clear whatever would break an invariant.
    reset_character_extension(index);
    reset_kinship(index);
    characters_.name[index] = init.name;
    if (exists(init.branch) && branches_.dynasty[init.branch.index()] == dynasty) {
        characters_.branch[index] = init.branch;
    }
    characters_.portrait[index] = init.portrait;
    if (static_cast<std::uint8_t>(init.legitimacy) < kLegitimacyCount) {
        characters_.legitimacy[index] = init.legitimacy;
    }
    for (std::size_t s = 0; s < kSkillCount; ++s) {
        characters_.skills[index][s] = clamp_skill(init.skills[s]);
    }
    characters_.fertility[index] = clamp_scale(init.fertility);
    characters_.stress[index] = clamp_scale(init.stress);
    characters_.piety[index] = clamp_scale(init.piety);
    characters_.ambition[index] = clamp_signed_scale(init.ambition);
    characters_.loyalty_head[index] = clamp_signed_scale(init.loyalty_head);
    characters_.loyalty_emperor[index] = clamp_signed_scale(init.loyalty_emperor);
    characters_.traits[index] = sanitize_traits(init.traits);
    if (init.education.focus <= kEducationFocusCount) {
        characters_.education_focus[index] = init.education.focus;
    }
    if (is_alive(init.education.tutor) && init.education.tutor != id) {
        characters_.education_tutor[index] = init.education.tutor;
    }
    characters_.education_level[index] = std::min(init.education.level, kMaxEducationLevel);
    if (planned_death_is_valid(init.birth_date, init.planned_death)) {
        characters_.planned_death[index] = init.planned_death;
    }

    if (dynasty.valid()) {
        member_add(dynasty, id);
    }
    insert_living(id);
    if (dynasty_mode()) {
        // Kinship columns of a new row are at their defaults (reset above); the family tree only
        // keeps parents that can really be parents, then the child joins their lists.
        if (characters_.father[index].valid() &&
            !parent_link_is_valid(id, characters_.father[index], Sex::Male)) {
            characters_.father[index] = CharacterId();
        }
        if (characters_.mother[index].valid() &&
            !parent_link_is_valid(id, characters_.mother[index], Sex::Female)) {
            characters_.mother[index] = CharacterId();
        }
        link_child(id);
        if (is_sane_date(init.birth_date) && is_sane_date(today())) {
            push_life_events(id, first_birthday_due(init.birth_date, today()));
            if (adulthood_date(init.birth_date) >= today()) {
                adult_queue_.push(adulthood_date(init.birth_date), id);
            }
            if (dynasty.valid() && init.birth_date == today()) {
                append_chronicle(dynasty, {today(), ChronicleKind::Birth, id, {}, 0});
            }
        }
    }
    return id;
}

void World::reset_living_state(std::size_t i) {
    characters_.health[i] = kZero;
    characters_.skills[i] = {};
    characters_.fertility[i] = kZero;
    characters_.stress[i] = kZero;
    characters_.piety[i] = kZero;
    characters_.ambition[i] = kZero;
    characters_.loyalty_head[i] = kZero;
    characters_.loyalty_emperor[i] = kZero;
    characters_.traits[i] = {};
    characters_.education_focus[i] = 0;
    characters_.education_tutor[i] = CharacterId();
    characters_.education_level[i] = 0;
    characters_.planned_death[i] = kNoDate;
}

bool World::living_state_is_default(std::size_t i) const {
    const CharacterTable& c = characters_;
    return c.health[i] == kZero && c.skills[i] == std::array<core::Fixed32, kSkillCount>{} &&
           c.fertility[i] == kZero && c.stress[i] == kZero && c.piety[i] == kZero && c.ambition[i] == kZero &&
           c.loyalty_head[i] == kZero && c.loyalty_emperor[i] == kZero &&
           c.traits[i] == std::array<std::uint16_t, kTraitSlots>{} && c.education_focus[i] == 0 &&
           !c.education_tutor[i].valid() && c.education_level[i] == 0 && c.planned_death[i] == kNoDate;
}

bool World::die(CharacterId id, CauseOfDeath cause, bool track_unrecorded_widow) {
    if (!dynasty_mode() || !is_alive(id) || cause == CauseOfDeath::None ||
        static_cast<std::uint8_t>(cause) >= kCauseOfDeathCount) {
        return false;
    }
    const std::size_t i = id.index();
    if (!is_sane_date(today()) || characters_.birth_date[i] > today()) {
        return false;  // nobody dies before being born
    }

    // 1. Widowhood: both partners lose `spouse` and list each other as a former spouse. Done first,
    //    while the dead one still counts as alive for end_marriage().
    const auto spouse = track_unrecorded_widow ? characters_.spouse[i] : CharacterId{};
    (void)end_marriage(id);
    PAT_ASSERT(!characters_.spouse[i].valid(), "die: the marriage did not end");

    // 2. Out of the member list and the head slot (the successor is E7-T15's business).
    const DynastyId dynasty = characters_.dynasty[i];
    if (dynasty.valid()) {
        member_remove(dynasty, id);
        if (dynasties_.head[dynasty.index()] == id) {
            dynasties_.head[dynasty.index()] = CharacterId();
            // The outgoing head's decision does not bind the successor. Extinction drops the row below.
            if (religion_enabled() && !dynasty_extinct(dynasty)) {
                if (const auto* pending = find_dynasty_faith(dynasty); pending && pending->pending_target) {
                    auto row = *pending;
                    const auto target = row.pending_target;
                    religion::clear_pending_stance(row);
                    PAT_VERIFY(set_dynasty_faith(row));
                    (void)append_religion_log({0,
                                               kNoDate,
                                               religion::LogKind::StanceCancelled,
                                               dynasty.value(),
                                               target,
                                               static_cast<std::int32_t>(row.stance)});
                }
            }
        }
    }

    // 2b. A dead man administers nothing (economy invariant E-P4); a no-op without economy.
    economy_remove_administrator(id);

    // 3. The facts of the death, then the state of the living goes away.
    characters_.death_date[i] = today();
    characters_.cause_of_death[i] = static_cast<std::uint8_t>(cause);
    reset_living_state(i);

    // 4. The queue has no business with the dead (birthday and planned death).
    life_queue_.remove_if([id](Date, const LifeEvent& event) { return event.character == id; });
    (void)end_pregnancy(id);  // a mother who dies loses the child (Birth does this itself, see apply)

    // 5. The list of the living and the slot itself. The row is frozen from here on.
    living_.erase(std::lower_bound(living_.begin(), living_.end(), id));
    const bool retired = characters_.ids.retire(id);
    PAT_ASSERT(retired, "die: retire failed");
    erase_opinion_holder(id);
    erase_feud_pairs_of(id);  // R-8: no pair with the dead (E7-T26)
    ai_on_death(id);          // no commitment, candidate or cooldown aims at the dead (E17-T02)
    diplomacy_on_death(id);   // no treaty or offer aims at the dead (E15-T02)
    family_on_death(id, spouse);
    archive_sum_ += archive_row_hash(i);
    if (retired && dynasty.valid()) {
        append_chronicle(dynasty, {today(), ChronicleKind::Death, id, {}, static_cast<std::int32_t>(cause)});
        if (dynasty_extinct(dynasty)) {
            append_chronicle(dynasty, {today(), ChronicleKind::Extinction, id, {}, 0});
            ai_drop_house(dynasty);  // an extinct house has no agent (E17-T02)
            (void)erase_dynasty_faith(dynasty);
            diplomacy_on_extinction(dynasty);  // no offer or favour of an extinct house (E15-T02)
        }
    }
    return retired;
}

void World::append_chronicle(DynastyId dynasty, ChronicleEntry entry) {
    auto& entries = chronicles_[dynasty];
    const auto* vacancy = entries.size() == kMaxChronicleEntries && dynasty == crisis_.realm.throne_house
                              ? crisis::vacancy_note(*this, &entry)
                              : nullptr;
    const auto priority = [vacancy](const ChronicleEntry& item) {
        return &item == vacancy ? 3 : chronicle_priority(item.kind);
    };
    if (detail::make_room_by_priority(entries, kMaxChronicleEntries, entry, priority)) {
        entries.push_back(entry);
    }
}

bool World::record_chronicle_note(DynastyId dynasty, CharacterId a, CharacterId b, std::int32_t param) {
    if (!dynasty_mode() || !is_sane_date(today()) || !exists(dynasty) || (a.valid() && !exists(a)) ||
        (b.valid() && !exists(b))) {
        return false;
    }
    append_chronicle(dynasty, {today(), ChronicleKind::Note, a, b, param});
    return true;
}

std::span<const ChronicleEntry> World::chronicle(DynastyId dynasty) const {
    const auto row = chronicles_.find(dynasty);
    return row == chronicles_.end() ? std::span<const ChronicleEntry>{}
                                    : std::span<const ChronicleEntry>{row->second};
}

std::vector<ChronicleEntry>
World::query_chronicle(DynastyId dynasty, Date from, Date through, std::optional<ChronicleKind> kind) const {
    std::vector<ChronicleEntry> matches;
    for (const ChronicleEntry& entry : chronicle(dynasty)) {
        if (entry.date > through) {
            break;
        }
        if (entry.date >= from && (!kind || entry.kind == *kind)) {
            matches.push_back(entry);
        }
    }
    return matches;
}

std::optional<ArchivedPerson> World::archived_person(CharacterId id) const {
    if (!is_archived(id)) {
        return std::nullopt;
    }
    const CharacterTable& c = characters_;
    const std::size_t i = id.index();
    ArchivedPerson out;
    out.id = id;
    out.dynasty = c.dynasty[i];
    out.branch = c.branch[i];
    out.name = c.name[i];
    out.portrait = c.portrait[i];
    out.sex = c.sex[i];
    out.legitimacy = c.legitimacy[i];
    out.birth_date = c.birth_date[i];
    out.death_date = c.death_date[i];
    out.cause = static_cast<CauseOfDeath>(c.cause_of_death[i]);
    out.father = c.father[i];
    out.mother = c.mother[i];
    out.marriages = c.marriages[i];
    out.ex_spouses = c.ex_spouses[i];
    out.godparent = c.godparent[i];
    out.children = kin::children_of(*this, id);
    return out;
}

bool World::destroy_character(CharacterId id) {
    PAT_ASSERT(!dynasty_mode(), "destroy_character is not available in dynasty mode");
    if (dynasty_mode() || !characters_.ids.is_alive(id)) {
        return false;
    }
    const std::size_t index = id.index();
    const DynastyId dynasty = characters_.dynasty[index];
    if (dynasty.valid()) {
        member_remove(dynasty, id);
        if (dynasties_.head[dynasty.index()] == id) {
            dynasties_.head[dynasty.index()] = CharacterId();
        }
    }
    economy_remove_administrator(id);
    (void)clear_event_scope(events::Scope::make(events::ScopeKind::Character, id.value()), true);
    // Reset the slot so that a dead record never leaks old values into later reuse.
    characters_.dynasty[index] = DynastyId();
    characters_.birth_date[index] = Date();
    characters_.sex[index] = Sex::Male;
    characters_.health[index] = core::Fixed32();
    characters_.father[index] = CharacterId();
    characters_.mother[index] = CharacterId();
    reset_character_extension(index);
    reset_kinship(index);
    living_.erase(std::lower_bound(living_.begin(), living_.end(), id));
    return characters_.ids.destroy(id);
}

void World::set_character_dynasty(CharacterId id, DynastyId dynasty) {
    PAT_ASSERT(is_alive(id), "set_character_dynasty: dead character");
    const bool known_destination = !dynasty.valid() || exists(dynasty);
    PAT_ASSERT(known_destination, "set_character_dynasty: unknown dynasty");
    if (!is_alive(id) || !known_destination) {
        return;
    }
    DynastyId& current = characters_.dynasty[id.index()];
    const bool changing_house = current != dynasty;
    if (changing_house) {
        detail::revoke_heir_designation(*this, id);
        cancel_family_negotiations(id, 83);  // MarriageDenial::HouseChanged (E8-T09).
        erase_feud_pairs_of(id);             // R-3: a feud lives inside one house (E7-T26)
        revoke_family_land_grants(id);
    }
    if (current.valid()) {
        member_remove(current, id);
        // A transfer can empty the old house without a death. Reassigning the same house
        // temporarily removes the last member too, but must preserve its faith and standing.
        if (changing_house && dynasty_extinct(current)) {
            (void)erase_dynasty_faith(current);
        }
        if (dynasties_.head[current.index()] == id) {
            dynasties_.head[current.index()] = CharacterId();
        }
    }
    current = dynasty;
    if (current.valid()) {
        member_add(current, id);
    }
    BranchId& branch = characters_.branch[id.index()];
    if (branch.valid() && branches_.dynasty[branch.index()] != current) {
        branch = BranchId();  // a branch belongs to one dynasty
    }
}

void World::set_character_name(CharacterId id, core::StringId name) {
    if (is_alive(id)) {
        characters_.name[id.index()] = name;
    }
}

void World::set_character_portrait(CharacterId id, std::uint16_t portrait) {
    if (is_alive(id)) {
        characters_.portrait[id.index()] = portrait;
    }
}

void World::set_character_legitimacy(CharacterId id, Legitimacy legitimacy) {
    PAT_ASSERT(static_cast<std::uint8_t>(legitimacy) < kLegitimacyCount,
               "set_character_legitimacy: bad value");
    if (is_alive(id) && static_cast<std::uint8_t>(legitimacy) < kLegitimacyCount) {
        characters_.legitimacy[id.index()] = legitimacy;
    }
}

bool World::set_character_branch(CharacterId id, BranchId branch) {
    if (!is_alive(id)) {
        return false;
    }
    if (branch.valid() &&
        (!exists(branch) || branches_.dynasty[branch.index()] != characters_.dynasty[id.index()])) {
        return false;
    }
    characters_.branch[id.index()] = branch;
    return true;
}

void World::set_character_skill(CharacterId id, Skill skill, core::Fixed32 value) {
    PAT_ASSERT(static_cast<std::size_t>(skill) < kSkillCount, "set_character_skill: bad skill");
    if (is_alive(id) && static_cast<std::size_t>(skill) < kSkillCount) {
        characters_.skills[id.index()][static_cast<std::size_t>(skill)] = clamp_skill(value);
        economy_note_character_change(id);
    }
}

void World::set_character_fertility(CharacterId id, core::Fixed32 value) {
    if (is_alive(id)) {
        characters_.fertility[id.index()] = clamp_scale(value);
    }
}

void World::set_character_health(CharacterId id, core::Fixed32 value) {
    if (is_alive(id)) {
        characters_.health[id.index()] = clamp_scale(value);
    }
}

void World::set_character_stress(CharacterId id, core::Fixed32 value) {
    if (is_alive(id)) {
        characters_.stress[id.index()] = clamp_scale(value);
    }
}

void World::set_character_piety(CharacterId id, core::Fixed32 value) {
    if (is_alive(id)) {
        characters_.piety[id.index()] = clamp_scale(value);
        economy_note_character_change(id);
    }
}

void World::set_character_ambition(CharacterId id, core::Fixed32 value) {
    if (is_alive(id)) {
        characters_.ambition[id.index()] = clamp_signed_scale(value);
    }
}

void World::set_character_loyalty_head(CharacterId id, core::Fixed32 value) {
    if (is_alive(id)) {
        characters_.loyalty_head[id.index()] = clamp_signed_scale(value);
    }
}

void World::set_character_loyalty_emperor(CharacterId id, core::Fixed32 value) {
    if (is_alive(id)) {
        characters_.loyalty_emperor[id.index()] = clamp_signed_scale(value);
    }
}

bool World::set_character_traits(CharacterId id, std::span<const std::uint16_t> traits) {
    if (!is_alive(id)) {
        return false;
    }
    std::array<std::uint16_t, kTraitSlots> sorted{};
    std::size_t n = 0;
    for (const std::uint16_t t : traits) {
        if (t == 0) {
            continue;
        }
        if (n == kTraitSlots) {
            return false;
        }
        sorted[n++] = t;
    }
    for (std::size_t i = 1; i < n; ++i) {  // insertion sort: n <= 8, and GCC mistrusts std::sort on a prefix
        const std::uint16_t key = sorted[i];
        std::size_t j = i;
        for (; j > 0 && sorted[j - 1] > key; --j) {
            sorted[j] = sorted[j - 1];
        }
        sorted[j] = key;
    }
    for (std::size_t i = 1; i < n; ++i) {
        if (sorted[i] == sorted[i - 1]) {
            return false;
        }
    }
    characters_.traits[id.index()] = sorted;  // zeros are at the end: sorted holds the entries first
    economy_note_character_change(id);
    return true;
}

bool World::set_character_education(CharacterId id, const Education& education) {
    if (!is_alive(id) || education.focus > kEducationFocusCount || education.level > kMaxEducationLevel ||
        (education.tutor.valid() && (!is_alive(education.tutor) || education.tutor == id))) {
        return false;
    }
    characters_.education_focus[id.index()] = education.focus;
    characters_.education_tutor[id.index()] = education.tutor;
    characters_.education_level[id.index()] = education.level;
    return true;
}

bool World::set_character_planned_death(CharacterId id, Date date) {
    if (!is_alive(id) || !planned_death_is_valid(characters_.birth_date[id.index()], date)) {
        return false;
    }
    auto& planned = characters_.planned_death[id.index()];
    if (planned == date) {
        return true;
    }
    planned = date;
    if (dynasty_mode() && date != kNoDate) {
        // Older entries for this character stay in the queue; they are recognised as stale (the
        // date no longer matches the column) and dropped when they come due.
        life_queue_.push(date, LifeEvent{LifeEventKind::PlannedDeath, id});
    }
    return true;
}

std::vector<DueLifeEvent> World::take_due_life_events(Date today) {
    std::vector<DueLifeEvent> due_events;
    life_queue_.pop_due(today, [&](Date due, LifeEvent item) {
        if (is_alive(item.character) && (item.kind != LifeEventKind::PlannedDeath ||
                                         due == characters_.planned_death[item.character.index()])) {
            due_events.push_back({due, item});
        }
    });
    std::sort(due_events.begin(), due_events.end(), [](const DueLifeEvent& a, const DueLifeEvent& b) {
        return std::tie(a.due, a.item.kind, a.item.character) <
               std::tie(b.due, b.item.kind, b.item.character);
    });
    // A plan changed from A to B and back to A can leave two copies of the same valid event.
    due_events.erase(std::unique(due_events.begin(), due_events.end()), due_events.end());
    for (const auto& [due, item] : due_events) {
        if (item.kind == LifeEventKind::Birthday) {
            const Date birth = characters_.birth_date[item.character.index()];
            life_queue_.push(next_anniversary_after(birth, today), item);
        } else {
            life_queue_.push(due, item);
        }
    }
    return due_events;
}

// ---- kinship primitives -------------------------------------------------------------------------

bool World::can_marry(CharacterId a, CharacterId b) const {
    if (is_tonsured(a) || is_tonsured(b)) {
        return false;
    }
    if (!dynasty_mode() || a == b || !is_alive(a) || !is_alive(b)) {
        return false;
    }
    const CharacterTable& c = characters_;
    const std::size_t ia = a.index();
    const std::size_t ib = b.index();
    if (c.spouse[ia].valid() || c.spouse[ib].valid() || c.marriages[ia] >= kMaxMarriages ||
        c.marriages[ib] >= kMaxMarriages) {
        return false;
    }
    const auto& ex = c.ex_spouses[ia];
    if (std::find(ex.begin(), ex.end(), b) != ex.end()) {
        return false;  // the same two people do not marry twice
    }
    return true;
}

bool World::marry(CharacterId a, CharacterId b) {
    if (!can_marry(a, b)) {
        return false;
    }
    characters_.spouse[a.index()] = b;
    characters_.spouse[b.index()] = a;
    ++characters_.marriages[a.index()];
    ++characters_.marriages[b.index()];
    family_on_marriage(a, b);
    return true;
}

bool World::can_end_marriage(CharacterId a) const {
    if (!dynasty_mode() || !is_alive(a)) {
        return false;
    }
    const auto b = characters_.spouse[a.index()];
    const auto has_free_slot = [](const auto& ex) {
        return std::ranges::any_of(ex, [](CharacterId id) { return !id.valid(); });
    };
    return is_alive(b) && characters_.spouse[b.index()] == a &&
           has_free_slot(characters_.ex_spouses[a.index()]) &&
           has_free_slot(characters_.ex_spouses[b.index()]);
}

bool World::end_marriage(CharacterId a) {
    if (!can_end_marriage(a)) {
        return false;
    }
    CharacterTable& c = characters_;
    const CharacterId b = c.spouse[a.index()];
    const auto free_slot = [](std::array<CharacterId, kMaxExSpouses>& ex) {
        return std::find_if(ex.begin(), ex.end(), [](CharacterId x) { return !x.valid(); });
    };
    const auto slot_a = free_slot(c.ex_spouses[a.index()]);
    const auto slot_b = free_slot(c.ex_spouses[b.index()]);
    *slot_a = b;
    *slot_b = a;
    c.spouse[a.index()] = CharacterId();
    c.spouse[b.index()] = CharacterId();
    return true;
}

bool World::set_character_godparents(CharacterId id,
                                     const std::array<CharacterId, kGodparentSlots>& godparents) {
    if (!dynasty_mode() || !is_alive(id)) {
        return false;
    }
    for (std::size_t k = 0; k < kGodparentSlots; ++k) {
        const CharacterId g = godparents[k];
        if (g.valid() && (!exists(g) || g == id)) {
            return false;
        }
        for (std::size_t j = 0; j < k; ++j) {
            if (g.valid() && g == godparents[j]) {
                return false;
            }
        }
    }
    characters_.godparent[id.index()] = godparents;
    return true;
}

// ---- indexes ------------------------------------------------------------------------------------

std::span<const CharacterId> World::members_of(DynastyId dynasty) const noexcept {
    return exists(dynasty) ? std::span<const CharacterId>(members_[dynasty.index()])
                           : std::span<const CharacterId>();
}

bool World::dynasty_extinct(DynastyId dynasty) const noexcept {
    return dynasty_mode() && exists(dynasty) && members_of(dynasty).empty();
}

std::span<const ProvinceId> World::provinces_of(DynastyId dynasty) const noexcept {
    return exists(dynasty) ? owned_provinces_[dynasty.index()].values() : std::span<const ProvinceId>();
}

void World::rebuild_derived_indexes() {
    living_.clear();
    living_.reserve(characters_.ids.alive_count());
    characters_.ids.for_each_alive([&](CharacterId id) { living_.push_back(id); });
    archive_sum_ = compute_archive_sum();

    rebuild_child_lists();
    life_queue_.clear();
    labour_queue_.clear();
    adult_queue_.clear();
    for (const Pregnancy& pregnancy : pregnancies_) {
        labour_queue_.push(pregnancy.due, pregnancy.mother);
    }
    if (!dynasty_mode() || !is_sane_date(today())) {
        return;
    }
    for (const CharacterId id : living_) {
        const Date birth = characters_.birth_date[id.index()];
        if (is_sane_date(birth)) {
            const Date birthday = calendar_.tick_count() == 0 ? first_birthday_due(birth, today())
                                                              : rebuilt_birthday_due(birth, today());
            push_life_events(id, birthday);
            const Date adult = adulthood_date(birth);
            if (calendar_.tick_count() == 0 ? adult >= today() : adult > today()) {
                adult_queue_.push(adult, id);
            }
        }
    }
}

std::vector<DueAdulthood> World::take_due_adulthoods(Date today) {
    std::vector<DueAdulthood> due_adulthoods;
    adult_queue_.pop_due(today, [&](Date due, CharacterId id) {
        if (is_alive(id)) {
            due_adulthoods.push_back({due, id});
        }
    });
    std::sort(due_adulthoods.begin(), due_adulthoods.end(), [](const DueAdulthood& a, const DueAdulthood& b) {
        return std::tie(a.due, a.character) < std::tie(b.due, b.character);
    });
    return due_adulthoods;
}

std::uint64_t World::archive_row_hash(std::size_t i) const {
    // Every column of group K of a dead row: identity, facts of the tree and of the death.
    const CharacterTable& c = characters_;
    core::HashStream h;
    h.u32(static_cast<std::uint32_t>(i));
    h.id(c.dynasty[i]);
    h.i32(c.birth_date[i].days());
    h.u8(static_cast<std::uint8_t>(c.sex[i]));
    h.id(c.father[i]);
    h.id(c.mother[i]);
    h.id(c.name[i]);
    h.id(c.branch[i]);
    h.u16(c.portrait[i]);
    h.u8(static_cast<std::uint8_t>(c.legitimacy[i]));
    h.u8(c.cause_of_death[i]);
    h.i32(c.death_date[i].days());
    h.id(c.spouse[i]);
    h.u8(c.marriages[i]);
    for (const CharacterId ex : c.ex_spouses[i]) {
        h.id(ex);
    }
    for (const CharacterId godparent : c.godparent[i]) {
        h.id(godparent);
    }
    return h.value();
}

std::uint64_t World::compute_archive_sum() const {
    std::uint64_t sum = 0;
    for (std::size_t i = 0; i < characters_.ids.capacity(); ++i) {
        if (characters_.ids.alive_flags()[i] == 2) {
            sum += archive_row_hash(i);
        }
    }
    return sum;
}

bool World::living_or_just_dead(CharacterId id) const noexcept {
    return exists(id) && (is_alive(id) || characters_.death_date[id.index()] >= today() - 1);
}

}  // namespace pat::sim
