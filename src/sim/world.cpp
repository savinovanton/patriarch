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
#include "state_sections.hpp"
#include "throne_vacancy.hpp"

namespace pat::sim {

namespace {

constexpr core::Fixed32 kZero = core::Fixed32::zero();
constexpr core::Fixed32 kNegativeScaleMax = core::Fixed32::from_int(-100);

template <class Id>
void hash_table_slots(core::HashStream& h, const EntityTable<Id>& ids) {
    h.u64(ids.capacity());
    h.u64(ids.alive_count());
    for (const std::uint32_t slot : ids.free_list()) {  // free-list order decides future ids
        h.u32(slot);
    }
    h.bytes(ids.alive_flags());
}

[[nodiscard]] core::Fixed32 clamp_skill(core::Fixed32 v) noexcept {
    return std::clamp(v, kZero, kSkillMax);
}
[[nodiscard]] core::Fixed32 clamp_scale(core::Fixed32 v) noexcept {
    return std::clamp(v, kZero, kScaleMax);
}
[[nodiscard]] core::Fixed32 clamp_signed_scale(core::Fixed32 v) noexcept {
    return std::clamp(v, kNegativeScaleMax, kSignedScaleMax);
}
/// Due date of the first birthday entry of a character created now: a newborn gets its "year 0"
/// roll on the birth date, everyone else on the next anniversary (ADR-0006 D4).
[[nodiscard]] Date first_birthday_due(Date birth, Date today) noexcept {
    return birth >= today ? birth : next_anniversary_on_or_after(birth, today);
}

/// Due date of the birthday entry in a state at a tick boundary: everything up to today has been
/// processed, so the next entry is the first anniversary after today.
[[nodiscard]] Date rebuilt_birthday_due(Date birth, Date today) noexcept {
    return next_anniversary_after(birth, today);
}

using detail::nonzero;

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

namespace {

/// Order of the child lists: eldest first, ties by id.
[[nodiscard]] bool born_before(const CharacterTable& c, CharacterId a, CharacterId b) noexcept {
    const Date da = c.birth_date[a.index()];
    const Date db = c.birth_date[b.index()];
    return da < db || (da == db && a < b);
}

}  // namespace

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
    PAT_ASSERT(!dynasty.valid() || exists(dynasty), "set_character_dynasty: unknown dynasty");
    if (!is_alive(id)) {
        return;
    }
    DynastyId& current = characters_.dynasty[id.index()];
    const auto destination = exists(dynasty) ? dynasty : DynastyId();
    if (current != destination) {
        cancel_family_negotiations(id, 83);  // MarriageDenial::HouseChanged (E8-T09).
        erase_feud_pairs_of(id);             // R-3: a feud lives inside one house (E7-T26)
        revoke_family_land_grants(id);
    }
    if (current.valid()) {
        member_remove(current, id);
        // A transfer can empty the old house without a death. Reassigning the same house
        // temporarily removes the last member too, but must preserve its faith and standing.
        if (current != destination && dynasty_extinct(current)) {
            (void)erase_dynasty_faith(current);
        }
        if (dynasties_.head[current.index()] == id) {
            dynasties_.head[current.index()] = CharacterId();
        }
    }
    current = destination;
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

// ---- hashing ------------------------------------------------------------------------------------

WorldHash World::compute_hash() const {
    WorldHash out;

    {
        core::HashStream h;
        h.i32(calendar_.today().days());
        h.i64(calendar_.tick_count());
        out.calendar = h.value();
    }
    {
        core::HashStream h;
        const core::RngSnapshot snap = rng_.save();
        h.u64(snap.master_seed);
        for (const core::RngStreamState& s : snap.streams) {
            h.u64(s.key);
            h.u64(s.state);
            h.u64(s.inc);
        }
        out.rng = h.value();
    }
    {
        core::HashStream h;
        h.u64(dynasties_.size());
        for (std::size_t i = 0; i < dynasties_.size(); ++i) {
            h.id(dynasties_.name[i]);
            h.id(dynasties_.head[i]);
            h.i32(dynasties_.honor[i]);
            // index contents in their (deterministic) order
            h.u64(members_[i].size());
            for (const CharacterId c : members_[i]) {
                h.id(c);
            }
            h.u64(owned_provinces_[i].size());
            for (const ProvinceId p : owned_provinces_[i].values()) {
                h.id(p);
            }
        }
        out.dynasties = h.value();
    }
    {
        core::HashStream h;
        h.u64(provinces_.size());
        for (std::size_t i = 0; i < provinces_.size(); ++i) {
            h.id(provinces_.name[i]);
            h.id(provinces_.owner[i]);
            h.fixed(provinces_.population[i]);
            h.u8(provinces_.development[i]);
        }
        out.provinces = h.value();
    }
    {
        core::HashStream h;
        hash_table_slots(h, characters_.ids);
        const std::size_t capacity = characters_.ids.capacity();
        for (std::size_t i = 0; i < capacity; ++i) {
            if (characters_.ids.alive_flags()[i] != 1) {
                continue;
            }
            h.id(characters_.dynasty[i]);
            h.i32(characters_.birth_date[i].days());
            h.u8(static_cast<std::uint8_t>(characters_.sex[i]));
            h.fixed(characters_.health[i]);
            h.id(characters_.father[i]);
            h.id(characters_.mother[i]);
        }
        out.characters = h.value();
    }

    // ---- extended parts: 0 = nothing to hash (ADR-0006 D7) ----
    if (flags_ != 0) {
        core::HashStream h;
        h.u32(flags_);
        out.ext[static_cast<std::size_t>(ExtPart::Mode)] = nonzero(h.value());
    }
    {
        // Living rows that differ from the defaults, by ascending id. A row with default values
        // and no row are the same state (the existence of the row is covered by `characters`).
        core::HashStream h;
        bool any = false;
        for (const CharacterId id : living_) {
            const std::size_t i = id.index();
            if (character_extension_is_default(i)) {
                continue;
            }
            any = true;
            h.u32(id.value());
            h.id(characters_.name[i]);
            h.id(characters_.branch[i]);
            h.u16(characters_.portrait[i]);
            h.u8(static_cast<std::uint8_t>(characters_.legitimacy[i]));
            h.u8(characters_.cause_of_death[i]);
            h.i32(characters_.death_date[i].days());
            for (const core::Fixed32 skill : characters_.skills[i]) {
                h.fixed(skill);
            }
            h.fixed(characters_.fertility[i]);
            h.fixed(characters_.stress[i]);
            h.fixed(characters_.piety[i]);
            h.fixed(characters_.ambition[i]);
            h.fixed(characters_.loyalty_head[i]);
            h.fixed(characters_.loyalty_emperor[i]);
            for (const std::uint16_t trait : characters_.traits[i]) {
                h.u16(trait);
            }
            h.u8(characters_.education_focus[i]);
            h.id(characters_.education_tutor[i]);
            h.u8(characters_.education_level[i]);
            h.i32(characters_.planned_death[i].days());
        }
        if (any) {
            out.ext[static_cast<std::size_t>(ExtPart::CharacterExt)] = nonzero(h.value());
        }
    }
    {
        core::HashStream h;
        bool any = false;
        for (std::size_t d = 0; d < dynasties_.size(); ++d) {
            if (dynasties_.unity[d] == kDefaultUnity &&
                dynasties_.succession_law[d] == SuccessionLaw::Majorat) {
                continue;
            }
            any = true;
            h.u32(static_cast<std::uint32_t>(d));
            h.fixed(dynasties_.unity[d]);
            h.u8(static_cast<std::uint8_t>(dynasties_.succession_law[d]));
        }
        h.u64(branches_.size());
        for (std::size_t b = 0; b < branches_.size(); ++b) {
            any = true;
            h.id(branches_.name[b]);
            h.id(branches_.dynasty[b]);
        }
        if (dynasty_mode()) {
            if (const auto standing = standing_hash(); standing != 0) {
                any = true;
                h.u64(standing);
            }
        }
        if (any) {
            out.ext[static_cast<std::size_t>(ExtPart::DynastyExt)] = nonzero(h.value());
        }
    }

    {
        // Kinship of the living rows that differ from the defaults. Parents are in `characters`
        // already and the child lists are derived from them.
        core::HashStream h;
        bool any = false;
        for (const CharacterId id : living_) {
            const std::size_t i = id.index();
            if (kin_is_default(i)) {
                continue;
            }
            any = true;
            h.u32(id.value());
            h.id(characters_.spouse[i]);
            h.u8(characters_.marriages[i]);
            for (const CharacterId ex : characters_.ex_spouses[i]) {
                h.id(ex);
            }
            for (const CharacterId godparent : characters_.godparent[i]) {
                h.id(godparent);
            }
        }
        if (any) {
            out.ext[static_cast<std::size_t>(ExtPart::Kinship)] = nonzero(h.value());
        }
    }

    if (characters_.ids.retired_count() != 0) {
        // The dead: the sum of the hashes of their rows (order of death does not matter) and their
        // number. Rows are frozen, so the sum is kept up to date by die() and rebuilt on load.
        core::HashStream h;
        h.u64(archive_sum_);
        h.u64(characters_.ids.retired_count());
        out.ext[static_cast<std::size_t>(ExtPart::Archive)] = nonzero(h.value());
    }

    if (!chronicles_.empty()) {
        core::HashStream h;
        h.u64(chronicles_.size());
        for (const auto& [dynasty, entries] : chronicles_) {
            h.u32(dynasty.value());
            h.u64(entries.size());
            for (const auto& entry : entries) {
                h.i32(entry.date.days());
                h.u8(static_cast<std::uint8_t>(entry.kind));
                h.u32(entry.a.value());
                h.u32(entry.b.value());
                h.i32(entry.param);
            }
        }
        out.ext[static_cast<std::size_t>(ExtPart::Chronicle)] = nonzero(h.value());
    }

    if (!opinions_.empty()) {
        out.ext[static_cast<std::size_t>(ExtPart::Opinion)] = nonzero(opinion_hash());
    }

    if (!pregnancies_.empty()) {
        out.ext[static_cast<std::size_t>(ExtPart::Pregnancy)] = nonzero(pregnancy_hash());
    }

    if (economy_.meta.present != 0) {
        // The economy: the nine sub-hashes of its tables (economy_hash_parts). Off = part 0.
        core::HashStream h;
        for (const std::uint64_t part : economy_hash_parts()) {
            h.u64(part);
        }
        out.ext[static_cast<std::size_t>(ExtPart::Economy)] = nonzero(h.value());
    }

    const auto family_parts = family_hash_parts();
    for (std::size_t part = 0; part < family_parts.size(); ++part) {
        out.ext[static_cast<std::size_t>(ExtPart::Negotiation) + part] = family_parts[part];
    }

    const auto event_parts = events_hash_parts();
    for (std::size_t part = 0; part < event_parts.size(); ++part) {
        out.ext[static_cast<std::size_t>(ExtPart::EventFlagsVars) + part] = event_parts[part];
    }

    // E10-T03: parts 32..39 of the court (38 is E7-T26's, set below) and part 40 of the influence.
    const auto court_parts = court_hash_parts();
    for (std::size_t part = 0; part < court_parts.size(); ++part) {
        if (court_parts[part] != 0) {
            out.ext[static_cast<std::size_t>(ExtPart::CourtMeta) + part] = court_parts[part];
        }
    }
    out.ext[static_cast<std::size_t>(ExtPart::Influence)] = influence_hash_part();
    out.ext[static_cast<std::size_t>(ExtPart::Feud)] = feud_hash_part();  // E7-T26

    const auto crisis_parts = crisis_hash_parts();  // E12-T03: parts 42..48
    for (std::size_t part = 0; part < crisis_parts.size(); ++part) {
        out.ext[static_cast<std::size_t>(ExtPart::Realm) + part] = crisis_parts[part];
    }
    out.ext[static_cast<std::size_t>(ExtPart::Game)] = game_hash_part();  // E30-T03: sections 84..87
    const auto army_parts = army_hash_parts();                            // E16-T03: parts 50..56
    for (std::size_t part = 0; part < army_parts.size(); ++part) {
        out.ext[static_cast<std::size_t>(ExtPart::ArmyMeta) + part] = army_parts[part];
    }
    const auto ai_parts = ai_hash_parts();  // E17-T03: parts 58..61
    for (std::size_t part = 0; part < ai_parts.size(); ++part) {
        out.ext[static_cast<std::size_t>(ExtPart::AiAgents) + part] = ai_parts[part];
    }
    out.ext[static_cast<std::size_t>(ExtPart::Diplomacy)] = dipl_hash_part();  // E15-T03: sections 112..118
    out.ext[static_cast<std::size_t>(ExtPart::Religion)] = religion_hash_part();
    out.ext[static_cast<std::size_t>(ExtPart::MarriageSearch)] = marriage_search_hash_part();

    core::HashStream total;
    total.u64(out.calendar);
    total.u64(out.rng);
    total.u64(out.dynasties);
    total.u64(out.provinces);
    total.u64(out.characters);
    for (std::size_t part = 0; part < kExtPartCount; ++part) {
        if (out.ext[part] != 0) {  // empty parts do not exist as far as `total` is concerned
            total.u8(static_cast<std::uint8_t>(part));
            total.u64(out.ext[part]);
        }
    }
    out.total = total.value();
    return out;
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

// ---- invariants ---------------------------------------------------------------------------------

/// The archive (ADR-0006 D3): a dead row has its group S at the defaults, a death date and cause, no
/// place in any member list, and the running sum behind the hash of the archive is right.
void World::check_archive_invariants(std::vector<std::string>& bad) const {
    const CharacterTable& ch = characters_;
    const std::size_t capacity = ch.ids.capacity();
    std::size_t archived = 0;
    for (std::size_t i = 0; i < capacity; ++i) {
        if (ch.ids.alive_flags()[i] != 2) {
            continue;
        }
        ++archived;
        if (!is_sane_date(ch.birth_date[i])) {
            bad.push_back(std::format("archived character {} has an implausible birth date", i));
        }
        for (const CharacterId parent : {ch.father[i], ch.mother[i]}) {
            if (parent.valid() && parent.index() >= capacity) {
                bad.push_back(std::format("archived character {} has a parent outside the id table", i));
            }
        }
        if (!is_sane_date(ch.death_date[i]) || ch.death_date[i] == kNoDate ||
            ch.death_date[i] < ch.birth_date[i]) {
            bad.push_back(std::format("archived character {} has no plausible death date", i));
        }
        if (ch.cause_of_death[i] == 0 || ch.cause_of_death[i] >= kCauseOfDeathCount) {
            bad.push_back(std::format("archived character {} has no known cause of death", i));
        }
        if (!living_state_is_default(i)) {
            bad.push_back(std::format("archived character {} still holds the state of a living person", i));
        }
        if (member_pos_[i] != kNoMember) {
            bad.push_back(std::format("archived character {} is still in a member list", i));
        }
        if (static_cast<std::uint8_t>(ch.legitimacy[i]) >= kLegitimacyCount) {
            bad.push_back(std::format("archived character {} has an unknown legitimacy", i));
        }
        const DynastyId dynasty = ch.dynasty[i];
        if (dynasty.valid() && !exists(dynasty)) {
            bad.push_back(std::format("archived character {} belongs to an unknown dynasty", i));
        }
        const BranchId branch = ch.branch[i];
        if (branch.valid() && (!exists(branch) || branches_.dynasty[branch.index()] != dynasty)) {
            bad.push_back(std::format(
                "archived character {} is in a branch of another dynasty or an unknown branch", i));
        }
    }
    if (archived != ch.ids.retired_count()) {
        bad.push_back("the archive count differs from the id table");
    }
    if (archive_sum_ != compute_archive_sum()) {
        bad.push_back("the running hash of the archive differs from its rows");
    }
}

/// GDD 01 section 13.3: no cycles in the family, at most two parents (one father, one mother),
/// symmetric spouses, a child is younger than its parents; plus the consistency of the derived
/// child lists. Expects the column sizes to be checked already.
void World::check_kinship_invariants(std::vector<std::string>& bad) const {
    const CharacterTable& ch = characters_;
    const std::size_t capacity = ch.ids.capacity();
    const bool dynasty = dynasty_mode();
    std::size_t expected_links = 0;

    for (std::size_t i = 0; i < capacity; ++i) {
        const std::uint8_t state = ch.ids.alive_flags()[i];
        if (state == 0) {
            if (!kin_is_default(i) || ch.first_child[i].valid() || ch.next_by_father[i].valid() ||
                ch.next_by_mother[i].valid()) {
                bad.push_back(std::format("free character slot {} holds kinship data", i));
            }
            continue;
        }
        const CharacterId id(static_cast<std::uint32_t>(i));
        if (!dynasty) {
            // E1 mode: ids of the dead are reused, so no reference to a person would stay true.
            // (Archived rows do not exist there; they were reported by check_invariants.)
            if (state == 1 && !kin_is_default(i)) {
                bad.push_back(std::format("character {} has kinship data outside dynasty mode", i));
            }
            continue;
        }

        // parents
        for (const Sex role : {Sex::Male, Sex::Female}) {
            const CharacterId parent = role == Sex::Male ? ch.father[i] : ch.mother[i];
            if (!parent.valid() || parent.index() >= capacity) {
                continue;  // out-of-table parents were reported with the other columns
            }
            if (parent == id) {
                bad.push_back(std::format("character {} is its own parent", i));
            } else if (!exists(parent)) {
                bad.push_back(std::format("character {} has a parent that does not exist", i));
            } else if (ch.sex[parent.index()] != role) {
                bad.push_back(std::format(
                    "character {} has a {} of the wrong sex", i, role == Sex::Male ? "father" : "mother"));
            } else if (ch.birth_date[parent.index()] >= ch.birth_date[i]) {
                bad.push_back(
                    std::format("character {} is not younger than its parent {}", i, parent.value()));
            } else {
                ++expected_links;
            }
        }

        // spouse and former spouses
        const CharacterId spouse = ch.spouse[i];
        if (spouse.valid()) {
            if (state == 2) {
                bad.push_back(std::format("archived character {} is still married", i));
            } else if (spouse == id) {
                bad.push_back(std::format("character {} is married to itself", i));
            } else if (spouse.index() >= capacity || !is_alive(spouse)) {
                bad.push_back(std::format("the spouse of character {} is not alive", i));
            } else if (ch.spouse[spouse.index()] != id) {
                bad.push_back(std::format("the marriage of character {} is not symmetric", i));
            }
        }
        if (ch.marriages[i] > kMaxMarriages) {
            bad.push_back(std::format("character {} has more than {} marriages", i, kMaxMarriages));
        }
        std::size_t partners = spouse.valid() ? 1 : 0;
        bool ended = false;  // an empty slot was seen: nothing may follow it
        for (std::size_t k = 0; k < kMaxExSpouses; ++k) {
            const CharacterId ex = ch.ex_spouses[i][k];
            if (!ex.valid()) {
                ended = true;
                continue;
            }
            ++partners;
            if (ended) {
                bad.push_back(std::format("the former spouses of character {} are not packed", i));
            }
            if (ex == id || ex == spouse || !exists(ex)) {
                bad.push_back(std::format("character {} has an invalid former spouse", i));
                continue;
            }
            for (std::size_t j = 0; j < k; ++j) {
                if (ch.ex_spouses[i][j] == ex) {
                    bad.push_back(std::format("character {} lists a former spouse twice", i));
                }
            }
            const auto& back = ch.ex_spouses[ex.index()];
            if (std::find(back.begin(), back.end(), id) == back.end()) {
                bad.push_back(std::format("the former marriage of character {} is not symmetric", i));
            }
        }
        if (ch.marriages[i] < partners) {
            bad.push_back(std::format("character {} has fewer marriages than partners", i));
        }

        // Godparent facts survive the death of either participant.
        for (std::size_t k = 0; k < kGodparentSlots; ++k) {
            const CharacterId g = ch.godparent[i][k];
            if (g.valid() && (g == id || !exists(g) || (k > 0 && ch.godparent[i][0] == g))) {
                bad.push_back(std::format("character {} has an invalid godparent", i));
            }
        }
    }

    // The family has no cycles. Depth-first over the parent links of every row (iterative: a
    // damaged file must not overflow the stack). A self link was reported above.
    {
        std::vector<std::uint8_t> color(capacity, 0);  // 0 unvisited, 1 on the path, 2 done
        std::vector<std::pair<std::uint32_t, std::uint8_t>> path;
        bool cycle = false;
        for (std::size_t start = 0; start < capacity && !cycle; ++start) {
            if (color[start] != 0) {
                continue;
            }
            color[start] = 1;
            path.emplace_back(static_cast<std::uint32_t>(start), 0);
            while (!path.empty() && !cycle) {
                const std::uint32_t node = path.back().first;
                const std::uint8_t edge = path.back().second;
                if (edge == 2) {
                    color[node] = 2;
                    path.pop_back();
                    continue;
                }
                ++path.back().second;
                const CharacterId parent = edge == 0 ? ch.father[node] : ch.mother[node];
                if (!parent.valid() || parent.index() >= capacity || parent.value() == node) {
                    continue;
                }
                if (color[parent.index()] == 1) {
                    cycle = true;
                } else if (color[parent.index()] == 0) {
                    color[parent.index()] = 1;
                    path.emplace_back(parent.value(), 0);
                }
            }
        }
        if (cycle) {
            bad.push_back("the family tree contains a cycle");
        }
    }

    // Child lists: exactly the valid parent links, each list eldest first, no loops.
    if (!dynasty) {
        for (std::size_t i = 0; i < capacity; ++i) {
            if (ch.first_child[i].valid() || ch.next_by_father[i].valid() || ch.next_by_mother[i].valid()) {
                bad.push_back("child lists are not empty outside dynasty mode");
                break;
            }
        }
        return;
    }
    std::size_t listed = 0;
    for (std::size_t p = 0; p < capacity; ++p) {
        if (!ch.first_child[p].valid()) {
            continue;
        }
        if (ch.ids.alive_flags()[p] == 0) {
            bad.push_back(std::format("the child list of the free slot {} is not empty", p));
            continue;
        }
        const CharacterId parent(static_cast<std::uint32_t>(p));
        const Sex role = ch.sex[p];
        const std::vector<CharacterId>& next = role == Sex::Male ? ch.next_by_father : ch.next_by_mother;
        CharacterId previous;
        std::size_t steps = 0;
        for (CharacterId c = ch.first_child[p]; c.valid(); c = next[c.index()]) {
            if (++steps > capacity || c.index() >= capacity || !parent_link_is_valid(c, parent, role) ||
                (role == Sex::Male ? ch.father[c.index()] : ch.mother[c.index()]) != parent ||
                (previous.valid() && !born_before(ch, previous, c))) {
                bad.push_back(std::format("the child list of character {} is damaged", p));
                break;
            }
            ++listed;
            previous = c;
        }
    }
    if (listed != expected_links) {
        bad.push_back(
            std::format("child lists hold {} links but the parent columns have {}", listed, expected_links));
    }
}

std::vector<std::string> World::check_invariants() const {
    std::vector<std::string> bad;
    auto fail = [&](std::string message) { bad.push_back(std::move(message)); };
    check_opinion_invariants(bad);
    check_standing_invariants(bad);

    for (const auto& [dynasty, entries] : chronicles_) {
        if (!dynasty_mode() || !exists(dynasty) || entries.empty() || entries.size() > kMaxChronicleEntries) {
            fail("invalid chronicle row");
            continue;
        }
        if (!std::ranges::is_sorted(entries, {}, &ChronicleEntry::date)) {
            fail("chronicle dates are out of order");
        }
        for (const auto& entry : entries) {
            if (!is_sane_date(entry.date) || entry.date > today() || (entry.a.valid() && !exists(entry.a)) ||
                (entry.b.valid() && !exists(entry.b))) {
                fail("chronicle entry has an invalid date or participant");
                continue;
            }
            switch (entry.kind) {
                case ChronicleKind::Birth:
                case ChronicleKind::Extinction:
                    if (!entry.a.valid() || entry.b.valid() || entry.param != 0) {
                        fail("invalid birth or extinction chronicle entry");
                    }
                    break;
                case ChronicleKind::Death:
                    if (!is_archived(entry.a) || entry.b.valid() || entry.param <= 0 ||
                        entry.param >= kCauseOfDeathCount) {
                        fail("invalid death chronicle entry");
                    }
                    break;
                case ChronicleKind::HeadChanged:
                    if (entry.a == entry.b || entry.param < 0 ||
                        entry.param > static_cast<std::int32_t>(HeirReason::Kin) ||
                        (entry.param != 0 && !entry.b.valid())) {
                        fail("invalid head change chronicle entry");
                    }
                    break;
                case ChronicleKind::Note:
                    break;
                default:
                    fail("unknown chronicle entry kind");
                    break;
            }
        }
    }

    const std::size_t capacity = characters_.ids.capacity();
    const CharacterTable& ch = characters_;
    if (ch.dynasty.size() != capacity || ch.birth_date.size() != capacity || ch.sex.size() != capacity ||
        ch.health.size() != capacity || ch.father.size() != capacity || ch.mother.size() != capacity ||
        ch.name.size() != capacity || ch.branch.size() != capacity || ch.portrait.size() != capacity ||
        ch.legitimacy.size() != capacity || ch.cause_of_death.size() != capacity ||
        ch.death_date.size() != capacity || ch.skills.size() != capacity || ch.fertility.size() != capacity ||
        ch.stress.size() != capacity || ch.piety.size() != capacity || ch.ambition.size() != capacity ||
        ch.loyalty_head.size() != capacity || ch.loyalty_emperor.size() != capacity ||
        ch.traits.size() != capacity || ch.education_focus.size() != capacity ||
        ch.education_tutor.size() != capacity || ch.education_level.size() != capacity ||
        ch.planned_death.size() != capacity || ch.spouse.size() != capacity ||
        ch.marriages.size() != capacity || ch.ex_spouses.size() != capacity ||
        ch.godparent.size() != capacity || ch.first_child.size() != capacity ||
        ch.next_by_father.size() != capacity || ch.next_by_mother.size() != capacity ||
        member_pos_.size() != capacity) {
        fail("character columns differ in size from the id table");
        return bad;  // everything below indexes the columns
    }
    if (dynasties_.head.size() != dynasties_.size() || dynasties_.honor.size() != dynasties_.size() ||
        dynasties_.unity.size() != dynasties_.size() || dynasties_.prestige.size() != dynasties_.size() ||
        dynasties_.succession_law.size() != dynasties_.size() || members_.size() != dynasties_.size() ||
        owned_provinces_.size() != dynasties_.size()) {
        fail("dynasty columns or indexes differ in size");
        return bad;
    }
    if (branches_.dynasty.size() != branches_.size()) {
        fail("branch columns differ in size");
        return bad;
    }
    if (provinces_.owner.size() != provinces_.size() || provinces_.population.size() != provinces_.size() ||
        provinces_.development.size() != provinces_.size()) {
        fail("province columns differ in size");
        return bad;
    }
    check_pregnancy_invariants(bad);  // reads the sex column, so after the size checks

    if ((flags_ & ~kWorldFlagDynastyMode) != 0) {
        fail("unknown world flags are set");
    }
    if (capacity > kMaxCharacterIds) {
        fail("the character table exceeds kMaxCharacterIds");
    }
    if (characters_.ids.retired_count() != 0 && !dynasty_mode()) {
        fail("archived character rows need dynasty mode");
    }

    // free list: unique, dead slots only
    std::vector<std::uint32_t> free_sorted(characters_.ids.free_list().begin(),
                                           characters_.ids.free_list().end());
    std::sort(free_sorted.begin(), free_sorted.end());
    if (std::adjacent_find(free_sorted.begin(), free_sorted.end()) != free_sorted.end()) {
        fail("free list contains duplicates");
    }
    for (const std::uint32_t slot : free_sorted) {
        if (slot >= capacity || characters_.ids.alive_flags()[slot] != 0) {
            fail(std::format("free list entry {} is out of range or alive", slot));
        }
    }
    if (characters_.ids.alive_count() + characters_.ids.retired_count() + free_sorted.size() != capacity) {
        fail("alive count + retired count + free list size != capacity");
    }
    if (dynasty_mode() && !free_sorted.empty()) {
        fail("dynasty mode requires an empty free list of character ids");
    }

    // characters vs member index
    std::size_t indexed = 0;
    for (std::size_t d = 0; d < dynasties_.size(); ++d) {
        for (std::size_t k = 0; k < members_[d].size(); ++k) {
            const CharacterId c = members_[d][k];
            ++indexed;
            if (!c.valid() || c.index() >= capacity || !is_alive(c)) {
                fail(std::format("dynasty {} indexes dead character {}", d, c.value()));
            } else if (characters_.dynasty[c.index()].value() != d) {
                fail(std::format(
                    "character {} is indexed under dynasty {} but belongs elsewhere", c.value(), d));
            } else if (member_pos_[c.index()] != k) {
                fail(std::format(
                    "character {} has a wrong position in the member list of dynasty {}", c.value(), d));
            }
        }
    }
    std::size_t expected_indexed = 0;
    characters_.ids.for_each_alive([&](CharacterId c) {
        const DynastyId d = characters_.dynasty[c.index()];
        if (d.valid()) {
            ++expected_indexed;
            if (!exists(d)) {
                fail(std::format("character {} has unknown dynasty {}", c.value(), d.value()));
            } else if (!member_contains(d, c)) {
                fail(std::format(
                    "character {} missing from the member index of dynasty {}", c.value(), d.value()));
            }
        }
    });
    if (indexed != expected_indexed) {
        fail(std::format(
            "member index holds {} entries but {} characters have a dynasty", indexed, expected_indexed));
    }

    // dynasty heads, honor, unity, succession law
    for (std::size_t d = 0; d < dynasties_.size(); ++d) {
        const CharacterId head = dynasties_.head[d];
        if (head.valid() && (!is_alive(head) || characters_.dynasty[head.index()].value() != d)) {
            fail(std::format("dynasty {} head {} is dead or not a member", d, head.value()));
        }
        if (dynasties_.honor[d] < kMinHonor || dynasties_.honor[d] > kMaxHonor) {
            fail(std::format("dynasty {} honor {} out of range", d, dynasties_.honor[d]));
        }
        if (!in_range(dynasties_.unity[d], kZero, kScaleMax)) {
            fail(std::format("dynasty {} unity {} out of range", d, dynasties_.unity[d].raw()));
        }
        if (!in_range(dynasties_.prestige[d], kZero, kScaleMax) ||
            (!dynasty_mode() && dynasties_.prestige[d] != kDefaultPrestige)) {
            fail(std::format("dynasty {} prestige {} is invalid", d, dynasties_.prestige[d].raw()));
        }
        if (static_cast<std::uint8_t>(dynasties_.succession_law[d]) >= kSuccessionLawCount) {
            fail(std::format("dynasty {} has an unknown succession law", d));
        }
    }
    for (std::size_t b = 0; b < branches_.size(); ++b) {
        if (!exists(branches_.dynasty[b])) {
            fail(std::format("branch {} belongs to an unknown dynasty", b));
        }
    }

    // character columns: living rows within bounds, free rows entirely at their defaults
    for (std::size_t i = 0; i < capacity; ++i) {
        const std::uint8_t state = characters_.ids.alive_flags()[i];
        if (state == 0) {
            if (!character_extension_is_default(i)) {
                fail(std::format("free character slot {} holds data", i));
            }
            continue;
        }
        if (state != 1) {
            continue;  // archived rows: check_archive_invariants()
        }
        const std::size_t who = i;
        if (!is_sane_date(ch.birth_date[i])) {
            fail(std::format("character {} has an implausible birth date", who));
        }
        for (const CharacterId parent : {ch.father[i], ch.mother[i]}) {
            if (parent.valid() && parent.index() >= capacity) {
                fail(std::format("character {} has a parent outside the id table", who));
            }
        }
        if (static_cast<std::uint8_t>(ch.legitimacy[i]) >= kLegitimacyCount) {
            fail(std::format("character {} has an unknown legitimacy", who));
        }
        for (const core::Fixed32 skill : ch.skills[i]) {
            if (!in_range(skill, kZero, kSkillMax)) {
                fail(std::format("character {} has a skill out of 0..20", who));
                break;
            }
        }
        if (!in_range(ch.fertility[i], kZero, kScaleMax) || !in_range(ch.stress[i], kZero, kScaleMax) ||
            !in_range(ch.piety[i], kZero, kScaleMax)) {
            fail(std::format("character {} has fertility, stress or piety out of 0..100", who));
        }
        if (!in_range(ch.ambition[i], kNegativeScaleMax, kSignedScaleMax) ||
            !in_range(ch.loyalty_head[i], kNegativeScaleMax, kSignedScaleMax) ||
            !in_range(ch.loyalty_emperor[i], kNegativeScaleMax, kSignedScaleMax)) {
            fail(std::format("character {} has ambition or a loyalty out of -100..100", who));
        }
        if (!traits_are_canonical(ch.traits[i])) {
            fail(std::format("character {} has traits that are not sorted, unique and packed", who));
        }
        if (ch.education_focus[i] > kEducationFocusCount || ch.education_level[i] > kMaxEducationLevel ||
            (ch.education_tutor[i].valid() && ch.education_tutor[i].index() >= capacity)) {
            fail(std::format("character {} has invalid education", who));
        }
        const BranchId branch = ch.branch[i];
        if (branch.valid() && (!exists(branch) || branches_.dynasty[branch.index()] != ch.dynasty[i])) {
            fail(std::format("character {} is in a branch of another dynasty or an unknown branch", who));
        }
        if (ch.death_date[i] != kNoDate || ch.cause_of_death[i] != 0) {
            fail(std::format("living character {} has a death date or cause", who));
        }
        if (!planned_death_is_valid(ch.birth_date[i], ch.planned_death[i])) {
            fail(std::format("character {} has an invalid planned death", who));
        }
    }

    check_kinship_invariants(bad);
    check_archive_invariants(bad);

    // derived list of the living
    {
        std::size_t position = 0;
        bool same = true;
        characters_.ids.for_each_alive([&](CharacterId c) {
            if (position >= living_.size() || living_[position] != c) {
                same = false;
            }
            ++position;
        });
        if (!same || position != living_.size()) {
            fail("the list of living characters differs from the id table");
        }
    }

    // derived life-event queue. At a tick boundary every living character in dynasty mode has
    // exactly one birthday entry at an anniversary that is not later than the next one after
    // today (earlier is allowed in worlds without a life-event consumer), and its planned death is queued.
    // Planned-death entries whose date was changed are stale and tolerated; the entries of a
    // character who died are dropped by die().
    {
        std::vector<std::uint8_t> birthdays(capacity, 0);
        std::vector<std::uint8_t> death_queued(capacity, 0);
        for (const auto& entry : life_queue_.snapshot()) {
            const CharacterId c = entry.item.character;
            if (!c.valid() || c.index() >= capacity) {
                fail("the life-event queue refers to a character outside the id table");
                continue;
            }
            const std::size_t i = c.index();
            if (!dynasty_mode()) {
                fail("the life-event queue is not empty outside dynasty mode");
                break;
            }
            if (!is_alive(c)) {
                fail(std::format("the life-event queue holds an entry of character {}, who is not alive",
                                 c.value()));
                continue;
            }
            const Date birth = ch.birth_date[i];
            if (!is_sane_date(birth) || !is_sane_date(entry.due)) {
                continue;  // reported above
            }
            switch (entry.item.kind) {
                case LifeEventKind::Birthday: {
                    ++birthdays[i];
                    const bool anniversary =
                        entry.due == birth ||
                        (entry.due > birth && entry.due == anniversary_in_year(birth, entry.due.year()));
                    if (!anniversary || entry.due > rebuilt_birthday_due(birth, today())) {
                        fail(std::format("character {} has a misplaced birthday entry", c.value()));
                    }
                    break;
                }
                case LifeEventKind::PlannedDeath:
                    if (entry.due == ch.planned_death[i]) {
                        death_queued[i] = 1;
                    }
                    break;
                default:
                    fail("the life-event queue holds an unknown kind of entry");
                    break;
            }
        }
        if (dynasty_mode()) {
            for (const CharacterId c : living_) {
                if (c.index() >= capacity) {
                    continue;
                }
                if (birthdays[c.index()] != 1) {
                    fail(std::format("character {} has {} birthday entries in the life-event queue",
                                     c.value(),
                                     birthdays[c.index()]));
                }
                if (ch.planned_death[c.index()] != kNoDate && death_queued[c.index()] == 0) {
                    fail(std::format("the planned death of character {} is not queued", c.value()));
                }
            }
        }
    }

    // provinces vs ownership index
    std::size_t owned_indexed = 0;
    for (std::size_t d = 0; d < dynasties_.size(); ++d) {
        for (const ProvinceId p : owned_provinces_[d].values()) {
            ++owned_indexed;
            if (!exists(p) || provinces_.owner[p.index()].value() != d) {
                fail(std::format("dynasty {} indexes province {} it does not own", d, p.value()));
            }
        }
    }
    std::size_t expected_owned = 0;
    for (std::size_t p = 0; p < provinces_.size(); ++p) {
        const DynastyId owner = provinces_.owner[p];
        if (owner.valid()) {
            ++expected_owned;
            if (!exists(owner) ||
                !owned_provinces_[owner.index()].contains(ProvinceId(static_cast<std::uint32_t>(p)))) {
                fail(std::format("province {} owner {} index mismatch", p, owner.value()));
            }
        }
        if (provinces_.population[p].is_negative()) {
            fail(std::format("province {} has negative population", p));
        }
    }
    if (owned_indexed != expected_owned) {
        fail("ownership index size differs from the number of owned provinces");
    }

    check_economy_invariants(bad);
    check_family_invariants(bad);
    check_event_invariants(bad);
    check_court_tables(bad);
    check_influence_invariants(bad);
    check_feud_invariants(bad);
    check_crisis_tables(bad);
    check_game_tables(bad);
    check_army_tables(bad);
    check_ai_tables(bad);
    check_diplomacy_tables(bad);
    check_religion_tables(bad);
    return bad;
}

bool World::living_or_just_dead(CharacterId id) const noexcept {
    return exists(id) && (is_alive(id) || characters_.death_date[id.index()] >= today() - 1);
}

}  // namespace pat::sim
