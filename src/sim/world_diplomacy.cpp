// World-owned tables of the diplomacy between houses (E15-T02, docs/dev/diplomacy-model.md sections 4 and
// 16): the storage API, the clean-up of the references at a death and an extinction, and the structural
// invariants. No rules here: the limits of the balance, the cooldowns, the answers, the opinion and the money
// belong to the systems and commands of E15-T05 and later. Persistence and hashing are E15-T03.
//
// The relation rows that a treaty (both directions), an offer (from -> to) or a favour (debtor -> creditor)
// needs are "pinned": they are never driven out and never dropped as idle.

#include "pat/core/assert.hpp"
#include "pat/sim/calendar.hpp"
#include "pat/sim/diplomacy/tables.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "sorted_rows.hpp"

namespace pat::sim {
namespace {

using detail::append_ring;
using detail::enum_in;
using detail::erase_row;
using detail::find_row;
using detail::kMaxCounter;
using detail::ordered_unique;
using detail::replace_row;
using Pair = std::pair<DynastyId, DynastyId>;

Pair unordered(DynastyId x, DynastyId y) {
    return y < x ? Pair{y, x} : Pair{x, y};
}

bool is_treaty_offer(diplomacy::OfferKind kind) {
    return enum_in(kind, 1, diplomacy::kLastTreatyKind);
}

bool amount_ok(std::int64_t kop) {
    return kop >= 0 && kop <= diplomacy::kMaxAmountKop;
}

/// The pairs (a, b) of relation rows that something needs, ascending and without repeats.
std::vector<Pair> pinned_pairs(const diplomacy::State& s) {
    std::vector<Pair> out;
    out.reserve(s.treaties.size() * 2 + s.offers.size() + s.favors.size());
    for (const diplomacy::TreatyRow& t : s.treaties) {
        out.emplace_back(t.a, t.b);
        out.emplace_back(t.b, t.a);
    }
    for (const diplomacy::OfferRow& o : s.offers) {
        out.emplace_back(o.from, o.to);
    }
    for (const diplomacy::FavorRow& f : s.favors) {
        out.emplace_back(f.debtor, f.creditor);
    }
    std::ranges::sort(out);
    out.erase(std::ranges::unique(out).begin(), out.end());
    return out;
}

bool is_pinned(const std::vector<Pair>& pinned, DynastyId a, DynastyId b) {
    return std::ranges::binary_search(pinned, Pair{a, b});
}

/// The rows of a house a in a table sorted by (a, ...): a contiguous range.
auto rows_with_a(const std::vector<diplomacy::RelationRow>& rows, DynastyId a) {
    return std::ranges::equal_range(rows, a, {}, &diplomacy::RelationRow::a);
}

auto mods_of_pair(std::vector<diplomacy::RelationMod>& mods, DynastyId a, DynastyId b) {
    return std::ranges::equal_range(mods, Pair{a, b}, {}, &diplomacy::RelationMod::pair);
}

auto mods_of_pair(const std::vector<diplomacy::RelationMod>& mods, DynastyId a, DynastyId b) {
    return std::ranges::equal_range(mods, Pair{a, b}, {}, &diplomacy::RelationMod::pair);
}

/// Numbers the slots of a pair 0, 1, 2... in the order they stand.
void renumber(std::vector<diplomacy::RelationMod>& mods, DynastyId a, DynastyId b) {
    std::uint8_t slot = 0;
    for (diplomacy::RelationMod& m : mods_of_pair(mods, a, b)) {
        m.slot = slot++;
    }
}

/// The weight that decides which unpinned row leaves a full house: |sum of the modifiers| + |trust - 50|.
std::int32_t significance(const diplomacy::State& s, const diplomacy::RelationRow& row) {
    std::int32_t sum = 0;
    for (const diplomacy::RelationMod& m : mods_of_pair(s.mods, row.a, row.b)) {
        sum += diplomacy::mod_value(m);
    }
    const std::int32_t trust = static_cast<std::int32_t>(row.trust) - diplomacy::kDefaultTrust;
    return (sum < 0 ? -sum : sum) + (trust < 0 ? -trust : trust);
}

/// The open treaty offers that AI houses made to the player: the total and those of one house.
struct Inbox {
    std::size_t total = 0;
    std::size_t from_house = 0;
};

Inbox inbox_of(const World& world, DynastyId from) {
    Inbox box;
    for (const diplomacy::OfferRow& o : world.diplomacy().offers) {
        if (o.round == 0 && is_treaty_offer(o.kind) && game::is_player(world, o.to) &&
            !game::is_player(world, o.from)) {
            ++box.total;
            if (o.from == from) {
                ++box.from_house;
            }
        }
    }
    return box;
}

}  // namespace

// ---- shapes shared by the writers and the invariants -----------------------------------------------------

bool World::dipl_writable() const noexcept {
    return dynasty_mode() && diplomacy_.meta.enabled == 1 && is_sane_date(today());
}

namespace {

bool house_ok(const World& world, DynastyId house, bool writing) {
    return world.exists(house) && (!writing || !world.dynasty_extinct(house));
}

bool living_or_empty(const World& world, CharacterId person) {
    return !person.valid() || world.is_alive(person);
}

}  // namespace

const char* World::dipl_relation_problem(const diplomacy::RelationRow& r, bool writing) const {
    if (r.a == r.b || !house_ok(*this, r.a, writing) || !house_ok(*this, r.b, writing)) {
        return "D-1: a relation between unknown, extinct or equal houses";
    }
    if (r.trust > diplomacy::kMaxTrust) {
        return "D-2: trust over 100";
    }
    if ((r.flags & ~diplomacy::kRelationFlagMask) != 0 || !is_sane_date_or_none(r.gift_ready) ||
        !is_sane_date_or_none(r.propose_ready)) {
        return "D-2: bad flags or dates of a relation";
    }
    if (!is_sane_date(r.created) || r.created > today()) {
        return "D-2: bad creation date of a relation";
    }
    return nullptr;
}

const char* World::dipl_mod_problem(const diplomacy::RelationMod& r) const {
    if (r.a == r.b || !exists(r.a) || !exists(r.b)) {
        return "D-3: a modifier between unknown or equal houses";
    }
    if (r.slot >= diplomacy::kMaxModsPerRelation) {
        return "D-3: a slot out of range";
    }
    if (r.reason < diplomacy::kFirstRelationReason || r.reason > diplomacy::kLastRelationReason) {
        return "D-3: unknown reason of a modifier";
    }
    if (r.initial < -diplomacy::kMaxOpinion || r.initial > diplomacy::kMaxOpinion || r.months_total < 1 ||
        r.months_total > diplomacy::kMaxMonths || r.months_left < 1 || r.months_left > r.months_total) {
        return "D-3: bad value or term of a modifier";
    }
    if (!is_sane_date(r.since) || r.since > today()) {
        return "D-3: bad date of a modifier";
    }
    return nullptr;
}

const char* World::dipl_treaty_problem(const diplomacy::TreatyRow& r, bool writing) const {
    if (!enum_in(r.kind, 1, diplomacy::kLastTreatyKind)) {
        return "D-4: unknown kind of a treaty";
    }
    if (r.a == r.b || !house_ok(*this, r.a, writing) || !house_ok(*this, r.b, writing)) {
        return "D-4: a treaty between unknown, extinct or equal houses";
    }
    const bool claim = r.kind == diplomacy::TreatyKind::ClaimSupport;
    if ((r.flags & diplomacy::kTreatyPublic) == 0 || (r.flags & ~diplomacy::kTreatyFlagMask) != 0 ||
        (!claim && (r.flags & diplomacy::kTreatySupportPut) != 0)) {
        return "D-4: bad flags of a treaty";
    }
    if (!is_sane_date(r.start) || r.start > today()) {
        return "D-4: bad start of a treaty";
    }
    if (r.kind == diplomacy::TreatyKind::MarriagePact ? r.end != kNoDate
                                                      : (!is_sane_date(r.end) || r.end < r.start)) {
        return "D-4: bad end of a treaty";
    }
    const bool pledge = r.kind == diplomacy::TreatyKind::Pledge;
    if (!amount_ok(r.amount_kop) || (pledge != (r.amount_kop > 0))) {
        return "D-4: the amount of a treaty is for a pledge only";
    }
    if (claim ? !(r.claimant.valid() && is_alive(r.claimant)) : r.claimant.valid()) {
        return "D-4: the claimant of a treaty";
    }
    const bool pact = r.kind == diplomacy::TreatyKind::MarriagePact;
    if ((!pact && (r.person_a.valid() || r.person_b.valid())) || !living_or_empty(*this, r.person_a) ||
        !living_or_empty(*this, r.person_b)) {
        return "D-4: the persons of a treaty";
    }
    return nullptr;
}

const char* World::dipl_offer_problem(const diplomacy::OfferRow& r, bool writing) const {
    using diplomacy::OfferKind;
    const bool known = is_treaty_offer(r.kind) || r.kind == OfferKind::Favor || r.kind == OfferKind::Dissolve;
    if (!known) {
        return "D-5: unknown kind of an offer";
    }
    if (r.from == r.to || !house_ok(*this, r.from, writing) || !house_ok(*this, r.to, writing)) {
        return "D-5: an offer between unknown, extinct or equal houses";
    }
    const bool termed =
        r.kind == OfferKind::Alliance || r.kind == OfferKind::Pledge || r.kind == OfferKind::ClaimSupport;
    if (termed ? (r.months < 1 || r.months > diplomacy::kMaxMonths) : r.months != 0) {
        return "D-5: bad term of an offer";
    }
    const bool paid = r.kind == OfferKind::Pledge || r.kind == OfferKind::Favor;
    if (!amount_ok(r.amount_kop) || paid != (r.amount_kop > 0)) {
        return "D-5: the amount of an offer is for a pledge or a favour only";
    }
    if (r.depositor > (r.kind == OfferKind::Pledge ? 1 : 0)) {
        return "D-5: bad depositor of an offer";
    }
    if (r.kind == OfferKind::ClaimSupport ? !(r.claimant.valid() && is_alive(r.claimant))
                                          : r.claimant.valid()) {
        return "D-5: the claimant of an offer";
    }
    if (r.kind == OfferKind::Dissolve) {
        const diplomacy::TreatyRow* t = find_treaty(r.treaty);
        if (t == nullptr || unordered(t->a, t->b) != unordered(r.from, r.to)) {
            return "D-5: a dissolve offer without its treaty";
        }
    } else if (r.treaty != 0) {
        return "D-5: a treaty in an offer that does not end one";
    }
    if (r.kind == OfferKind::Favor ? !enum_in(r.favor_kind, 1, diplomacy::kLastFavorKind)
                                   : r.favor_kind != diplomacy::FavorKind::None) {
        return "D-5: bad favour kind of an offer";
    }
    if (!is_sane_date(r.created) || r.created > today() || !is_sane_date(r.answer_on) ||
        r.answer_on < r.created || r.round > 1) {
        return "D-5: bad dates or round of an offer";
    }
    return nullptr;
}

const char* World::dipl_favor_problem(const diplomacy::FavorRow& r, bool writing) const {
    if (r.debtor == r.creditor || !house_ok(*this, r.debtor, writing) ||
        !house_ok(*this, r.creditor, writing)) {
        return "D-6: a favour between unknown, extinct or equal houses";
    }
    if (r.count < 1 || r.count > diplomacy::kMaxFavorsOwed || !is_sane_date(r.since) || r.since > today()) {
        return "D-6: bad count or date of a favour";
    }
    return nullptr;
}

const char* World::dipl_log_problem(const diplomacy::LogEntry& r) const {
    if (r.seq == 0) {
        return "D-7: bad sequence of a record";
    }
    if (!is_sane_date(r.date) || r.date > today() || !enum_in(r.kind, 1, diplomacy::kLastLogKind) ||
        r.a == r.b || !exists(r.a) || !exists(r.b)) {
        return "D-7: bad record of the journal";
    }
    return nullptr;
}

// ---- meta ------------------------------------------------------------------------------------------------

bool World::enable_diplomacy(std::uint8_t flags) {
    if (!dynasty_mode() || diplomacy_.meta.enabled != 0 || !is_sane_date(today()) ||
        (flags & ~diplomacy::kMetaFlagMask) != 0) {
        return false;
    }
    diplomacy_.meta.enabled = 1;
    diplomacy_.meta.flags = flags;
    return true;
}

bool World::set_diplomacy_flags(std::uint8_t flags) {
    if (!dipl_writable() || (flags & ~diplomacy::kMetaFlagMask) != 0) {
        return false;
    }
    diplomacy_.meta.flags = flags;
    return true;
}

bool World::bump_diplomacy_counter(diplomacy::Counter counter) {
    if (!dipl_writable()) {
        return false;
    }
    diplomacy::Meta& meta = diplomacy_.meta;
    std::uint32_t* target = nullptr;
    switch (counter) {
        case diplomacy::Counter::Signed:
            target = &meta.signed_count;
            break;
        case diplomacy::Counter::Broken:
            target = &meta.broken;
            break;
        case diplomacy::Counter::Refused:
            target = &meta.refused;
            break;
        case diplomacy::Counter::Expired:
            target = &meta.expired;
            break;
    }
    if (target == nullptr || *target == kMaxCounter) {
        return false;
    }
    ++*target;
    return true;
}

// ---- relations -------------------------------------------------------------------------------------------

bool World::dipl_room_for(std::span<const Pair> pairs, std::size_t per_house_limit) const {
    const diplomacy::State& s = diplomacy_;
    std::vector<Pair> pinned;  // built on the first full house
    bool pinned_ready = false;
    std::size_t extra = 0;
    for (const Pair& p : pairs) {
        if (find_relation(p.first, p.second) != nullptr) {
            continue;
        }
        const auto range = rows_with_a(s.relations, p.first);
        if (static_cast<std::size_t>(range.size()) >= per_house_limit) {
            if (!pinned_ready) {
                pinned = pinned_pairs(s);
                pinned_ready = true;
            }
            const bool can_drive_out = std::ranges::any_of(
                range, [&](const diplomacy::RelationRow& r) { return !is_pinned(pinned, r.a, r.b); });
            if (!can_drive_out) {
                return false;
            }
        } else {
            ++extra;
        }
    }
    return s.relations.size() + extra <= diplomacy::kMaxRelationRows;
}

void World::dipl_create_relation(DynastyId a, DynastyId b, std::size_t per_house_limit) {
    diplomacy::State& s = diplomacy_;
    if (find_relation(a, b) != nullptr) {
        return;
    }
    const auto range = rows_with_a(s.relations, a);
    if (static_cast<std::size_t>(range.size()) >= per_house_limit) {
        const std::vector<Pair> pinned = pinned_pairs(s);
        const diplomacy::RelationRow* victim = nullptr;
        std::int32_t victim_weight = 0;
        for (const diplomacy::RelationRow& r : range) {
            if (is_pinned(pinned, r.a, r.b)) {
                continue;
            }
            const std::int32_t weight = significance(s, r);
            // The least significant leaves; on a tie the greater `b` (the rows ascend, so `>=` takes it).
            if (victim == nullptr || weight <= victim_weight) {
                victim = &r;
                victim_weight = weight;
            }
        }
        PAT_ASSERT(victim != nullptr, "dipl_create_relation: dipl_room_for promised a row to drive out");
        const DynastyId gone = victim->b;
        const auto mods = mods_of_pair(s.mods, a, gone);
        s.mods.erase(mods.begin(), mods.end());
        (void)erase_row(s.relations, Pair{a, gone}, &diplomacy::RelationRow::key);
    }
    diplomacy::RelationRow row;
    row.a = a;
    row.b = b;
    row.created = today();
    replace_row(s.relations, row, &diplomacy::RelationRow::key);
}

bool World::can_set_relation(const diplomacy::RelationRow& row, std::size_t per_house_limit) const {
    if (per_house_limit == 0 || per_house_limit > diplomacy::kMaxRelationsPerHouse || !dipl_writable() ||
        dipl_relation_problem(row, true) != nullptr) {
        return false;
    }
    const Pair pair{row.a, row.b};
    return dipl_room_for({&pair, 1}, per_house_limit);
}

bool World::set_relation(const diplomacy::RelationRow& row, std::size_t per_house_limit) {
    if (!can_set_relation(row, per_house_limit)) {
        return false;
    }
    dipl_create_relation(row.a, row.b, per_house_limit);
    replace_row(diplomacy_.relations, row, &diplomacy::RelationRow::key);
    return true;
}

bool World::ensure_relation(DynastyId a, DynastyId b) {
    if (find_relation(a, b) != nullptr) {
        return true;
    }
    diplomacy::RelationRow probe;
    probe.a = a;
    probe.b = b;
    probe.created = today();
    if (!dipl_writable() || dipl_relation_problem(probe, true) != nullptr) {
        return false;
    }
    const Pair pair{a, b};
    if (!dipl_room_for({&pair, 1})) {
        return false;
    }
    dipl_create_relation(a, b);
    return true;
}

bool World::relation_pinned(DynastyId a, DynastyId b) const {
    return is_pinned(pinned_pairs(diplomacy_), a, b);
}

bool World::remove_relation(DynastyId a, DynastyId b) {
    if (!dipl_writable() || find_relation(a, b) == nullptr || relation_pinned(a, b)) {
        return false;
    }
    const auto mods = mods_of_pair(diplomacy_.mods, a, b);
    diplomacy_.mods.erase(mods.begin(), mods.end());
    return erase_row(diplomacy_.relations, Pair{a, b}, &diplomacy::RelationRow::key);
}

std::size_t World::drop_idle_relations(std::optional<Date> monthly_slot, std::uint8_t default_trust) {
    if (!dipl_writable()) {
        return 0;
    }
    diplomacy::State& s = diplomacy_;
    const std::vector<Pair> pinned = pinned_pairs(s);
    const Date t = today();
    return std::erase_if(s.relations, [&](const diplomacy::RelationRow& r) {
        return (!monthly_slot || is_monthly_slot(r.a.value(), *monthly_slot)) && r.trust == default_trust &&
               r.flags == 0 && (r.gift_ready == kNoDate || r.gift_ready <= t) &&
               (r.propose_ready == kNoDate || r.propose_ready <= t) && !is_pinned(pinned, r.a, r.b) &&
               mods_of_pair(s.mods, r.a, r.b).empty();
    });
}

const diplomacy::RelationRow* World::find_relation(DynastyId a, DynastyId b) const {
    return find_row(diplomacy_.relations, Pair{a, b}, &diplomacy::RelationRow::key);
}

std::span<const diplomacy::RelationRow> World::relations_of(DynastyId a) const {
    const auto range = rows_with_a(diplomacy_.relations, a);
    return {range.begin(), range.end()};
}

// ---- modifiers -------------------------------------------------------------------------------------------

bool World::set_relation_mod(const diplomacy::RelationMod& input, std::size_t per_relation_limit) {
    diplomacy::RelationMod row = input;
    row.slot = 0;  // the slot is chosen below
    if (per_relation_limit == 0 || per_relation_limit > diplomacy::kMaxModsPerRelation || !dipl_writable() ||
        dipl_mod_problem(row) != nullptr || dynasty_extinct(row.a) || dynasty_extinct(row.b)) {
        return false;
    }
    diplomacy::State& s = diplomacy_;
    if (find_relation(row.a, row.b) == nullptr) {
        const Pair pair{row.a, row.b};
        if (!dipl_room_for({&pair, 1})) {
            return false;
        }
        dipl_create_relation(row.a, row.b);
    }
    const auto range = mods_of_pair(s.mods, row.a, row.b);
    for (diplomacy::RelationMod& m : range) {
        if (m.reason == row.reason) {
            row.slot = m.slot;
            m = row;
            return true;
        }
    }
    if (static_cast<std::size_t>(range.size()) >= per_relation_limit) {
        // The one with the least |value now| leaves (the lower slot on a tie); the slots close up.
        auto victim = range.begin();
        for (auto it = range.begin(); it != range.end(); ++it) {
            const std::int32_t value = diplomacy::mod_value(*it);
            const std::int32_t best = diplomacy::mod_value(*victim);
            if ((value < 0 ? -value : value) < (best < 0 ? -best : best)) {
                victim = it;
            }
        }
        s.mods.erase(s.mods.begin() + (victim - s.mods.begin()));
        renumber(s.mods, row.a, row.b);
    }
    const auto after = mods_of_pair(s.mods, row.a, row.b);
    row.slot = static_cast<std::uint8_t>(after.size());
    s.mods.insert(s.mods.begin() + (after.end() - s.mods.begin()), row);
    return true;
}

bool World::remove_relation_mod(DynastyId a, DynastyId b, std::uint16_t reason) {
    if (!dipl_writable()) {
        return false;
    }
    diplomacy::State& s = diplomacy_;
    const auto range = mods_of_pair(s.mods, a, b);
    const auto it = std::ranges::find(range, reason, &diplomacy::RelationMod::reason);
    if (it == range.end()) {
        return false;
    }
    s.mods.erase(s.mods.begin() + (it - s.mods.begin()));
    renumber(s.mods, a, b);
    return true;
}

const diplomacy::RelationMod* World::find_relation_mod(DynastyId a, DynastyId b, std::uint16_t reason) const {
    const auto range = mods_of_pair(diplomacy_.mods, a, b);
    const auto it = std::ranges::find(range, reason, &diplomacy::RelationMod::reason);
    return it == range.end() ? nullptr : &*it;
}

std::span<const diplomacy::RelationMod> World::relation_mods(DynastyId a, DynastyId b) const {
    const auto range = mods_of_pair(diplomacy_.mods, a, b);
    return {range.begin(), range.end()};
}

// ---- treaties --------------------------------------------------------------------------------------------

std::optional<std::uint32_t> World::add_treaty(diplomacy::TreatyRow row) {
    diplomacy::State& s = diplomacy_;
    if (!dipl_writable() || s.meta.next_treaty_id == kMaxCounter) {
        return std::nullopt;
    }
    row.id = s.meta.next_treaty_id;
    if (dipl_treaty_problem(row, true) != nullptr || s.treaties.size() >= diplomacy::kMaxTreaties ||
        treaty_count_of(row.a) >= diplomacy::kMaxTreatiesPerHouse ||
        treaty_count_of(row.b) >= diplomacy::kMaxTreatiesPerHouse ||
        find_treaty_between(row.a, row.b, row.kind) != nullptr) {
        return std::nullopt;
    }
    if (row.kind == diplomacy::TreatyKind::ClaimSupport &&
        std::ranges::any_of(
            s.treaties, [&](const diplomacy::TreatyRow& t) { return t.kind == row.kind && t.a == row.a; })) {
        return std::nullopt;
    }
    const std::array<Pair, 2> pairs{Pair{row.a, row.b}, Pair{row.b, row.a}};
    if (!dipl_room_for(pairs)) {
        return std::nullopt;
    }
    dipl_create_relation(row.a, row.b);
    dipl_create_relation(row.b, row.a);
    replace_row(s.treaties, row, [](const diplomacy::TreatyRow& t) { return t.id; });
    ++s.meta.next_treaty_id;
    return row.id;
}

bool World::replace_treaty(const diplomacy::TreatyRow& row) {
    const diplomacy::TreatyRow* old = find_treaty(row.id);
    if (!dipl_writable() || old == nullptr || old->kind != row.kind || old->a != row.a || old->b != row.b ||
        dipl_treaty_problem(row, false) != nullptr) {
        return false;
    }
    replace_row(diplomacy_.treaties, row, [](const diplomacy::TreatyRow& t) { return t.id; });
    return true;
}

bool World::remove_treaty(std::uint32_t id) {
    if (!dipl_writable() ||
        !erase_row(diplomacy_.treaties, id, [](const diplomacy::TreatyRow& t) { return t.id; })) {
        return false;
    }
    // An offer to end it has nothing left to end: it goes empty (Void, section 7.1).
    std::vector<std::uint32_t> empty;
    for (const diplomacy::OfferRow& o : diplomacy_.offers) {
        if (o.kind == diplomacy::OfferKind::Dissolve && o.treaty == id) {
            empty.push_back(o.id);
        }
    }
    for (const std::uint32_t offer : empty) {
        const diplomacy::OfferRow* o = find_offer(offer);
        diplomacy::LogEntry entry;
        entry.date = today();
        entry.kind = diplomacy::LogKind::Void;
        entry.a = o->from;
        entry.b = o->to;
        entry.ref = offer;
        entry.param = static_cast<std::uint16_t>(o->kind);
        (void)remove_offer(offer);
        (void)append_diplomacy_log(entry);
    }
    return true;
}

const diplomacy::TreatyRow* World::find_treaty(std::uint32_t id) const {
    return find_row(diplomacy_.treaties, id, [](const diplomacy::TreatyRow& t) { return t.id; });
}

const diplomacy::TreatyRow*
World::find_treaty_between(DynastyId x, DynastyId y, diplomacy::TreatyKind kind) const {
    const Pair pair = unordered(x, y);
    for (const diplomacy::TreatyRow& t : diplomacy_.treaties) {
        if (t.kind == kind && unordered(t.a, t.b) == pair) {
            return &t;
        }
    }
    return nullptr;
}

std::size_t World::treaty_count_of(DynastyId house) const {
    return static_cast<std::size_t>(
        std::ranges::count_if(diplomacy_.treaties, [house](const diplomacy::TreatyRow& t) {
            return t.a == house || t.b == house;
        }));
}

// ---- offers ----------------------------------------------------------------------------------------------

std::optional<std::uint32_t> World::add_offer(diplomacy::OfferRow row) {
    diplomacy::State& s = diplomacy_;
    if (!dipl_writable() || s.meta.next_offer_id == kMaxCounter) {
        return std::nullopt;
    }
    row.id = s.meta.next_offer_id;
    if (dipl_offer_problem(row, true) != nullptr || s.offers.size() >= diplomacy::kMaxOffers ||
        offer_count_between(row.from, row.to) >= diplomacy::kMaxOffersPerPair) {
        return std::nullopt;
    }
    if (row.round == 0 && is_treaty_offer(row.kind) && game::is_player(*this, row.to) &&
        !game::is_player(*this, row.from)) {
        const Inbox box = inbox_of(*this, row.from);
        if (box.total >= diplomacy::kMaxPlayerInbox || box.from_house >= diplomacy::kMaxOffersPerAiHouse) {
            return std::nullopt;
        }
    }
    const Pair pair{row.from, row.to};
    if (!dipl_room_for({&pair, 1})) {
        return std::nullopt;
    }
    dipl_create_relation(row.from, row.to);
    replace_row(s.offers, row, [](const diplomacy::OfferRow& o) { return o.id; });
    ++s.meta.next_offer_id;
    return row.id;
}

bool World::remove_offer(std::uint32_t id) {
    return dipl_writable() &&
           erase_row(diplomacy_.offers, id, [](const diplomacy::OfferRow& o) { return o.id; });
}

const diplomacy::OfferRow* World::find_offer(std::uint32_t id) const {
    return find_row(diplomacy_.offers, id, [](const diplomacy::OfferRow& o) { return o.id; });
}

std::size_t World::offer_count_between(DynastyId x, DynastyId y) const {
    const Pair pair = unordered(x, y);
    return static_cast<std::size_t>(std::ranges::count_if(
        diplomacy_.offers, [&](const diplomacy::OfferRow& o) { return unordered(o.from, o.to) == pair; }));
}

// ---- favours ---------------------------------------------------------------------------------------------

bool World::set_favor(const diplomacy::FavorRow& row) {
    diplomacy::State& s = diplomacy_;
    if (!dipl_writable() || dipl_favor_problem(row, true) != nullptr) {
        return false;
    }
    if (find_favor(row.debtor, row.creditor) == nullptr && s.favors.size() >= diplomacy::kMaxFavorRows) {
        return false;
    }
    const Pair pair{row.debtor, row.creditor};
    if (!dipl_room_for({&pair, 1})) {
        return false;
    }
    dipl_create_relation(row.debtor, row.creditor);
    replace_row(s.favors, row, &diplomacy::FavorRow::key);
    return true;
}

bool World::remove_favor(DynastyId debtor, DynastyId creditor) {
    return dipl_writable() && erase_row(diplomacy_.favors, Pair{debtor, creditor}, &diplomacy::FavorRow::key);
}

const diplomacy::FavorRow* World::find_favor(DynastyId debtor, DynastyId creditor) const {
    return find_row(diplomacy_.favors, Pair{debtor, creditor}, &diplomacy::FavorRow::key);
}

// ---- journal ---------------------------------------------------------------------------------------------

std::optional<std::uint32_t> World::append_diplomacy_log(diplomacy::LogEntry row) {
    diplomacy::Meta& meta = diplomacy_.meta;
    row.seq = 1;  // a placeholder for the check of the rest of the row; the real one is issued below
    if (!dipl_writable() || meta.log_seq >= kMaxCounter - 1 || dipl_log_problem(row) != nullptr) {
        return std::nullopt;
    }
    std::uint32_t next = meta.log_seq + 1;
    const std::optional<std::uint32_t> seq = append_ring(diplomacy_.log, diplomacy::kLogRing, next, row);
    if (seq) {
        meta.log_seq = *seq;
    }
    return seq;
}

// ---- clean-up --------------------------------------------------------------------------------------------

void World::diplomacy_on_death(CharacterId person) {
    if (diplomacy_.meta.enabled == 0 || !dipl_writable()) {
        return;
    }
    diplomacy::State& s = diplomacy_;
    // A claim_support of a dead claimant ends without penalty (ClaimGone); no money is involved.
    std::vector<std::uint32_t> gone;
    for (const diplomacy::TreatyRow& t : s.treaties) {
        if (t.kind == diplomacy::TreatyKind::ClaimSupport && t.claimant == person) {
            gone.push_back(t.id);
        }
    }
    for (const std::uint32_t id : gone) {
        const diplomacy::TreatyRow t = *find_treaty(id);
        diplomacy::LogEntry entry;
        entry.date = today();
        entry.kind = diplomacy::LogKind::Ended;
        entry.a = t.a;
        entry.b = t.b;
        entry.ref = id;
        entry.param = static_cast<std::uint16_t>(diplomacy::TreatyEnd::ClaimGone);
        (void)remove_treaty(id);
        (void)append_diplomacy_log(entry);
    }
    for (diplomacy::TreatyRow& t : s.treaties) {
        if (t.person_a == person) {
            t.person_a = CharacterId{};
        }
        if (t.person_b == person) {
            t.person_b = CharacterId{};
        }
    }
    // An offer for a dead claimant goes empty (Void).
    std::vector<std::uint32_t> empty;
    for (const diplomacy::OfferRow& o : s.offers) {
        if (o.claimant == person) {
            empty.push_back(o.id);
        }
    }
    for (const std::uint32_t id : empty) {
        const diplomacy::OfferRow o = *find_offer(id);
        diplomacy::LogEntry entry;
        entry.date = today();
        entry.kind = diplomacy::LogKind::Void;
        entry.a = o.from;
        entry.b = o.to;
        entry.ref = id;
        entry.param = static_cast<std::uint16_t>(o.kind);
        (void)remove_offer(id);
        (void)append_diplomacy_log(entry);
    }
}

void World::diplomacy_on_extinction(DynastyId house) {
    if (diplomacy_.meta.enabled == 0 || !dipl_writable()) {
        return;
    }
    diplomacy::State& s = diplomacy_;
    std::vector<diplomacy::OfferRow> empty;
    for (const diplomacy::OfferRow& o : s.offers) {
        if (o.from == house || o.to == house) {
            empty.push_back(o);
        }
    }
    for (const diplomacy::OfferRow& o : empty) {
        diplomacy::LogEntry entry;
        entry.date = today();
        entry.kind = diplomacy::LogKind::Void;
        entry.a = o.from;
        entry.b = o.to;
        entry.ref = o.id;
        entry.param = static_cast<std::uint16_t>(o.kind);
        (void)remove_offer(o.id);
        (void)append_diplomacy_log(entry);
    }
    std::erase_if(s.favors,
                  [house](const diplomacy::FavorRow& f) { return f.debtor == house || f.creditor == house; });
    // The treaties stay: their end (HouseExtinct, the money of a pledge) belongs to the system of
    // E15-T07/T08.
    const std::vector<Pair> pinned = pinned_pairs(s);
    std::erase_if(s.relations, [&](const diplomacy::RelationRow& r) {
        return (r.a == house || r.b == house) && !is_pinned(pinned, r.a, r.b);
    });
    std::erase_if(s.mods, [&](const diplomacy::RelationMod& m) {
        return (m.a == house || m.b == house) && find_relation(m.a, m.b) == nullptr;
    });
}

// ---- structural invariants -------------------------------------------------------------------------------

void World::check_diplomacy_tables(std::vector<std::string>& bad) const {
    const auto fail = [&bad](std::string message) { bad.push_back(std::move(message)); };
    const diplomacy::State& s = diplomacy_;
    const diplomacy::Meta& meta = s.meta;

    // D-0: a disabled diplomacy is the default state (nothing saved or hashed).
    if (s == diplomacy::State{}) {
        return;
    }
    if (!dynasty_mode()) {
        fail("D-0: diplomacy tables outside dynasty mode");
    }
    if (meta.enabled != 1) {
        fail("D-0: a disabled diplomacy has state");
    }
    if ((meta.flags & ~diplomacy::kMetaFlagMask) != 0 || meta.next_treaty_id == 0 ||
        meta.next_offer_id == 0) {
        fail("D-0: bad DiplomacyMeta");
    }

    // The bounds of the tables; the order of the keys.
    if (s.relations.size() > diplomacy::kMaxRelationRows ||
        s.mods.size() > s.relations.size() * diplomacy::kMaxModsPerRelation ||
        s.treaties.size() > diplomacy::kMaxTreaties || s.offers.size() > diplomacy::kMaxOffers ||
        s.favors.size() > diplomacy::kMaxFavorRows || s.log.size() > diplomacy::kLogRing) {
        fail("D-1: a diplomacy table exceeds its bound");
    }
    const auto id_of_treaty = [](const diplomacy::TreatyRow& t) { return t.id; };
    const auto id_of_offer = [](const diplomacy::OfferRow& o) { return o.id; };
    const auto seq_of = [](const diplomacy::LogEntry& e) { return e.seq; };
    if (!ordered_unique(s.relations, &diplomacy::RelationRow::key) ||
        !ordered_unique(s.mods, &diplomacy::RelationMod::key) || !ordered_unique(s.treaties, id_of_treaty) ||
        !ordered_unique(s.offers, id_of_offer) || !ordered_unique(s.favors, &diplomacy::FavorRow::key) ||
        !ordered_unique(s.log, seq_of)) {
        fail("D-1: diplomacy table keys are not unique and ordered");
        return;  // the lookups below require ordered tables
    }

    // D-2: relations, at most 40 per house.
    for (const diplomacy::RelationRow& r : s.relations) {
        if (const char* problem = dipl_relation_problem(r, false)) {
            fail(problem);
        }
    }
    for (auto it = s.relations.begin(); it != s.relations.end();) {
        const auto end =
            std::ranges::find_if(it, s.relations.end(), [&](const auto& r) { return r.a != it->a; });
        if (static_cast<std::size_t>(end - it) > diplomacy::kMaxRelationsPerHouse) {
            fail("D-2: more than 40 relation rows of a house");
        }
        it = end;
    }

    // D-3: modifiers: their row exists, the slots of a pair are 0...n-1, at most 6, one per reason.
    for (auto it = s.mods.begin(); it != s.mods.end();) {
        const auto end =
            std::ranges::find_if(it, s.mods.end(), [&](const auto& m) { return m.pair() != it->pair(); });
        if (find_relation(it->a, it->b) == nullptr) {
            fail("D-3: modifiers of a pair without a relation row");
        }
        if (static_cast<std::size_t>(end - it) > diplomacy::kMaxModsPerRelation) {
            fail("D-3: more than 6 modifiers of a relation");
        }
        std::vector<std::uint16_t> reasons;
        std::uint8_t slot = 0;
        for (auto m = it; m != end; ++m, ++slot) {
            if (const char* problem = dipl_mod_problem(*m)) {
                fail(problem);
            }
            if (m->slot != slot) {
                fail("D-3: the slots of a pair do not run 0...n-1");
            }
            reasons.push_back(m->reason);
        }
        std::ranges::sort(reasons);
        if (std::ranges::adjacent_find(reasons) != reasons.end()) {
            fail("D-3: a reason of modifiers repeats on a pair");
        }
        it = end;
    }

    // D-4: treaties: shape, at most 8 per house, one kind per pair, one claim_support per supporter, the
    // rows.
    std::vector<DynastyId> parties;
    std::vector<std::pair<Pair, std::uint8_t>> kinds;
    std::vector<DynastyId> supporters;
    for (const diplomacy::TreatyRow& t : s.treaties) {
        if (const char* problem = dipl_treaty_problem(t, false)) {
            fail(problem);
        }
        if (t.id >= meta.next_treaty_id) {
            fail("D-4: a treaty id is not below the counter");
        }
        parties.push_back(t.a);
        parties.push_back(t.b);
        kinds.emplace_back(unordered(t.a, t.b), static_cast<std::uint8_t>(t.kind));
        if (t.kind == diplomacy::TreatyKind::ClaimSupport) {
            supporters.push_back(t.a);
        }
        if (find_relation(t.a, t.b) == nullptr || find_relation(t.b, t.a) == nullptr) {
            fail("D-4: a treaty without the relation rows of both houses");
        }
    }
    std::ranges::sort(parties);
    for (auto it = parties.begin(); it != parties.end();) {
        const auto end = std::ranges::find_if(it, parties.end(), [&](DynastyId h) { return h != *it; });
        if (static_cast<std::size_t>(end - it) > diplomacy::kMaxTreatiesPerHouse) {
            fail("D-4: more than 8 treaties of a house");
        }
        it = end;
    }
    std::ranges::sort(kinds);
    if (std::ranges::adjacent_find(kinds) != kinds.end()) {
        fail("D-4: two treaties of one kind on a pair");
    }
    std::ranges::sort(supporters);
    if (std::ranges::adjacent_find(supporters) != supporters.end()) {
        fail("D-4: a supporter with two claim_support treaties");
    }

    // D-5: offers: shape, at most 3 per pair, the row from -> to, the inbox of the player, no extinct house.
    std::vector<Pair> pairs;
    for (const diplomacy::OfferRow& o : s.offers) {
        if (const char* problem = dipl_offer_problem(o, false)) {
            fail(problem);
        }
        if (o.id >= meta.next_offer_id) {
            fail("D-5: an offer id is not below the counter");
        }
        pairs.push_back(unordered(o.from, o.to));
        if (find_relation(o.from, o.to) == nullptr) {
            fail("D-5: an offer without the relation row from -> to");
        }
        if (dynasty_extinct(o.from) || dynasty_extinct(o.to)) {
            fail("D-5: an offer of an extinct house");
        }
        const Inbox box = inbox_of(*this, o.from);
        if (box.total > diplomacy::kMaxPlayerInbox || box.from_house > diplomacy::kMaxOffersPerAiHouse) {
            fail("D-5: the inbox of the player exceeds its bound");
        }
    }
    std::ranges::sort(pairs);
    for (auto it = pairs.begin(); it != pairs.end();) {
        const auto end = std::ranges::find_if(it, pairs.end(), [&](const Pair& p) { return p != *it; });
        if (static_cast<std::size_t>(end - it) > diplomacy::kMaxOffersPerPair) {
            fail("D-5: more than 3 open offers on a pair");
        }
        it = end;
    }

    // D-6: favours: shape, the row debtor -> creditor, no extinct house.
    for (const diplomacy::FavorRow& f : s.favors) {
        if (const char* problem = dipl_favor_problem(f, false)) {
            fail(problem);
        }
        if (find_relation(f.debtor, f.creditor) == nullptr) {
            fail("D-6: a favour without the relation row debtor -> creditor");
        }
        if (dynasty_extinct(f.debtor) || dynasty_extinct(f.creditor)) {
            fail("D-6: a favour of an extinct house");
        }
    }

    // D-7: the ring of the journal: consecutive numbers, the last one is the counter.
    for (std::size_t i = 0; i < s.log.size(); ++i) {
        if (const char* problem = dipl_log_problem(s.log[i])) {
            fail(problem);
        }
        if (i > 0 && s.log[i].seq != s.log[i - 1].seq + 1) {
            fail("D-7: the numbers of the journal are not consecutive");
        }
    }
    if (s.log.empty() ? meta.log_seq != 0 : s.log.back().seq != meta.log_seq) {
        fail("D-7: the counter of the journal is not the last number");
    }
}

}  // namespace pat::sim
