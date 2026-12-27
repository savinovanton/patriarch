#include "pat/core/hash_stream.hpp"
#include "pat/sim/kinship.hpp"
#include "pat/sim/succession.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <format>
#include <tuple>
#include <utility>

#include "state_sections.hpp"
#include "world_helpers.hpp"

namespace pat::sim {

namespace {

using detail::born_before;
using detail::rebuilt_birthday_due;

template <class Id>
void hash_table_slots(core::HashStream& h, const EntityTable<Id>& ids) {
    h.u64(ids.capacity());
    h.u64(ids.alive_count());
    for (const std::uint32_t slot : ids.free_list()) {  // free-list order decides future ids
        h.u32(slot);
    }
    h.bytes(ids.alive_flags());
}

using detail::nonzero;

}  // namespace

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
    constexpr auto kZero = core::Fixed32::zero();
    constexpr auto kNegativeScaleMax = -kSignedScaleMax;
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

}  // namespace pat::sim
