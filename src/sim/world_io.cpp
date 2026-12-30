#include "pat/sim/state_test_hooks.hpp"
#include "pat/sim/world.hpp"

#include <string>
#include <string_view>
#include <utility>

#include "state_sections.hpp"

// Binary layout of the world state (ADR-0006 D6). All integers are little endian.
//
//   u32 schema                       1..kStateSchema
//   core body                        clock, random streams, dynasties and index lists, provinces,
//                                    character slot table and one E1 record per slot  (schema 1)
//   -- extension block, schema >= 2 --
//   u32 world_flags                  bit 0 = dynasty mode, other bits must be 0
//   u16 section_count                at most kMaxSections
//   section_count x { u16 id | u16 version | u32 byte_length | bytes }   ids strictly ascending
//
// A section is read by its own reader and must be consumed completely. An unknown id, an
// unsupported version, a section newer than the file's schema or a broken order is an error.
// A section whose content equals the defaults is not written at all.
//
//   section 1 "person"   u32 rows | rows x person row (90 bytes), only rows that differ from the
//                        defaults, ascending by id
//   section 2 "dynasty"  u32 rows | rows x { u32 id | i32 unity | u8 law }  (rows that differ from the
//                        defaults) | u32 branches | branches x { u32 name | u32 dynasty }
//   section 3 "kin"      u32 rows | rows x kin row (29 bytes), only rows that differ from the defaults,
//                        ascending by id: u32 id | u32 spouse | u8 marriages | 3 x u32 former spouse |
//                        2 x u32 godparent.  Parents are the father/mother of the core body; the child
//                        lists are derived.  (schema >= 3)
//
// Schema 4 (E7-T04) changes no byte layout: the slot table of the core body may now hold the state 2
// (archived, a dead person in dynasty mode). An archived row keeps its core record (health 0), its
// rows in sections 1 (identity, death date and cause, group S at the defaults) and 3 (marriages that
// ended); it appears in no member list. Older schemas cannot contain the state 2.
//
// Schema 5 (E9-T03) adds the economy as sections 32..39 (world_economy_io.cpp). They are written only
// when the economy is on, so every world that does not use it saves the same bytes as under schema 4.
// A file of an older schema has none and migrates to a world without economy.
//
// Schema 6 (E7-T16) adds section 5 "chronicle": u32 rows, each with u32 dynasty id and u16 entry
// count, followed by entries in chronological order. An entry is i32 date | u8 kind | u32 a |
// u32 b | i32 param. Only nonempty rows are stored, by ascending dynasty id. Absence means empty.
//
// Schema 7 (E7-T17) adds section 6 "opinion": u32 rows, each with u32 holder id and u8 relation
// count, followed by u32 target id | u8 source count | sources. A source is u16 reason | i32
// Fixed32 raw value. Holders, targets, and reasons are stored in ascending order at each level,
// and only nonempty rows, relations, and sources are stored. Absence means empty.
//
// Schema 8 (E7-T14) adds section 7 "standing": u32 rows, each with u32 dynasty id,
// i32 prestige raw value and u8 change count. Changes are i32 date | u8 metric | u16 reason |
// i32 delta raw value. Rows are sorted by dynasty id and omitted when prestige and history both
// have their defaults. Older saves default to initial prestige and empty history.
//
// Schema 11 (E7-T12) adds section 4 "pregnancy": u32 rows | rows x pregnancy row (18 bytes), ascending by
// mother id: u32 mother | u32 father | i32 conceived | i32 due | u8 end (0 at term, 1 miscarriage) |
// u8 legitimacy. Absence means no pregnancies. The labour queue is derived and not stored.
//
// Schema 10 (E9-T15) keeps the byte layout and changes the unit of loan interest carries from
// millionths to twelve-millionths of a kopeck. Older carries are validated and multiplied by 12.
//
// Schema 12 (E8-T03) adds the family sections 16..23 (world_family_io.cpp).
//
// Schema 13 (E11-T03) adds the event tables as sections 48..57 (world_events_io.cpp, event-engine.md
// section 9.1). Empty tables are not written; a file of an older schema has none and migrates to an
// empty event state. Events are referenced by EventKey only.
//
// Schema 14 (E10-T03) adds the court tables as sections 64..71 and the influence as section 10
// (world_court_io.cpp, court-model.md section 13.1, influence-model.md section 17). Empty tables are not
// written; a file of an older schema has none and migrates to an empty court and no influence.
//
// Schema 15 (E7-T26) adds the feud table as section 8 (world_feud_io.cpp, house-relations-model.md
// section 16). An empty table is not written; a file of an older schema has none and migrates to no feuds.
//
// Schema 16 (E12-T03) adds the throne crisis as sections 72..78 (world_crisis_io.cpp, throne-crisis-model.md
// section 13.1). Default sections are not written; a file of an older schema has none and migrates to the
// world without a crisis (Realm disabled, empty tables, counters at 1).
//
// Schema 17 (E30-T03) adds the game as sections 84..87 (world_game_io.cpp, game-start-model.md section 16).
// They are written only with a game (an empty table is not); a file of an older schema has none. The E11
// list of players of section 48 is moved into the GameSetup (the smallest id plays) and written empty.
//
// Schema 18 (E16-T03) adds the armies and the war as sections 96..102 (world_army_io.cpp, army-model.md
// section 14.1). Default sections are not written; a file of an older schema has none and migrates to the
// world without armies (disabled, empty tables, counters at 1). kMaxSections rises 96 -> 128 with it.
//
// Schema 19 (E17-T03) adds the dynasty AI as sections 104..109 (world_ai_io.cpp, ai-model.md section 15).
// Default sections are not written; a file of an older schema has none and migrates to the world without the
// AI (disabled, empty tables, the log counter at 1).
//
// Schema 20 (E15-T03) adds the diplomacy as sections 112..118 (world_diplomacy_io.cpp, diplomacy-model.md
// section 17) and the ledger codes 206..209 of the pledge of peace (section 36 names its lines by code, so
// an older file reads with zero lines for them). Default sections are not written; a file of an older schema
// has none and migrates to the world without diplomacy (disabled, empty tables, counters at 1).
//
// Schema 21 adds the monthly favour quota. Schema 22 adds opt-in religion (sections 120..123).
// Existing saves have no religion tables, no transitions and no hash contribution.
// Schema 23 adds refusal cooldowns. Schema 24 adds marriage search cursors (section 26). An older
// save resumes each house's marriage search with an empty cursor.
//
// Schema 27 keeps section 67 v1 for petitions without paid influence. Version 2 extends the table
// with one paid weight per petition. Loading it does not post an influence expense.
//
// Derived data (the list of the living, the child lists, the life-event queue, the running hash of the
// archive) is never stored; it is rebuilt after loading and checked together with all other invariants.

namespace pat::sim {

namespace {

using R = core::Result<World, core::Error>;

R fail(const char* message, std::uint16_t section_id = 0) {
    const std::string context =
        section_id == 0 ? "" : "world state section " + std::to_string(section_id) + ": ";
    return R::err(core::Error{10, context + message});
}

using detail::kSectionChronicle;
using detail::kSectionDynasty;
using detail::kSectionKin;
using detail::kSectionOpinion;
using detail::kSectionPerson;
using detail::kSectionPregnancy;
using detail::kSectionStanding;

// The limit of the section count of one file: a sanity check of the header, not the size of a
// registry. 128 is the first id that no epic has been given yet (docs/dev/save-format.md section 5.1,
// raised from 32 to 96 in E13-T03 and to 128 in E16-T03, whose sections 96..102 lie above the old limit;
// the layout of existing files is unchanged).
constexpr std::uint16_t kMaxSections = 128;
constexpr std::uint32_t kCourtFavorQuotaSchema = 21;
constexpr std::uint32_t kKeyDecisionDetailsSchema = 25;
constexpr std::uint32_t kFounderNameSchema = 26;
constexpr std::uint32_t kCourtPetitionPushSchema = 27;
constexpr std::uint32_t kCommanderWoundsSchema = 28;
constexpr std::size_t kPersonRowBytes = 90;
constexpr std::size_t kDynastyRowBytes = 9;
constexpr std::size_t kBranchRowBytes = 8;
constexpr std::size_t kKinRowBytes = 4 + 4 + 1 + 4 * kMaxExSpouses + 4 * kGodparentSlots;
constexpr std::size_t kPregnancyRowBytes = 4 + 4 + 4 + 4 + 1 + 1;
constexpr std::size_t kChronicleEntryBytes = 17;
constexpr std::size_t kMinChronicleRowBytes = 6 + kChronicleEntryBytes;
constexpr std::size_t kOpinionSourceBytes = 2 + 4;
constexpr std::size_t kMinOpinionRelationBytes = 4 + 1 + kOpinionSourceBytes;
constexpr std::size_t kMinOpinionRowBytes = 4 + 1 + kMinOpinionRelationBytes;
constexpr std::size_t kMinStandingRowBytes = 4 + 4 + 1;
constexpr std::size_t kStandingChangeBytes = 4 + 1 + 2 + 4;

struct SectionInfo {
    std::uint16_t id;
    std::uint16_t version;     // the one version this build can read
    std::uint32_t min_schema;  // the section cannot appear in older schemas
};
constexpr SectionInfo kSections[] = {
    {kSectionPerson, 1, 2},
    {kSectionDynasty, 1, 2},
    {kSectionKin, 1, 3},
    {kSectionPregnancy, 1, 11},
    {kSectionChronicle, 1, 6},
    {kSectionOpinion, 1, 7},
    {kSectionStanding, 1, 8},
    {detail::kSectionFeudPairs, 1, 15},
    {detail::kSectionInfluence, 1, 14},
    {detail::kSectionFamilyCounters, 1, 12},
    {detail::kSectionNegotiations, 1, 12},
    {detail::kSectionBetrothals, 1, 12},
    {detail::kSectionMarriages, 1, 12},
    {detail::kSectionPersonStatus, 1, 12},
    {detail::kSectionSuccession, 1, 12},
    {detail::kSectionRegency, 1, 12},
    {detail::kSectionDispute, 1, 12},
    {detail::kSectionMarriageRefusals, 1, 23},
    {detail::kSectionMarriageSearch, 1, 24},
    {detail::kSectionEconomy, 1, 5},
    {detail::kSectionEconomyDynasty, 1, 5},
    {detail::kSectionEconomyProvince, 1, 5},
    {detail::kSectionEconomyPopulation, 1, 5},
    {detail::kSectionEconomyAccounts, 1, 5},
    {detail::kSectionEconomyConstruction, 1, 5},
    {detail::kSectionEconomyCredit, 1, 5},
    {detail::kSectionEconomyIncidents, 1, 5},
    {detail::kSectionEconomyPolicy, 1, 9},
    {detail::kSectionEventsMeta, 1, 13},
    {detail::kSectionEventFlags, 1, 13},
    {detail::kSectionEventVars, 1, 13},
    {detail::kSectionEventTimers, 1, 13},
    {detail::kSectionEventCooldowns, 1, 13},
    {detail::kSectionEventChains, 1, 13},
    {detail::kSectionEventModifiers, 1, 13},
    {detail::kSectionEventQueue, 1, 13},
    {detail::kSectionEventHistory, 1, 13},
    {detail::kSectionEventJournal, 1, 13},
    {detail::kSectionCourtMeta, 1, 14},
    {detail::kSectionCourtOffices, 1, 14},
    {detail::kSectionCourtVacancies, 1, 14},
    {detail::kSectionCourtPetitions, 1, 14},
    {detail::kSectionCourtServants, 1, 14},
    {detail::kSectionCourtFavor, 1, 14},
    {detail::kSectionCourtPortfolio, 1, 14},
    {detail::kSectionCourtOrders, 1, 14},
    {detail::kSectionRealm, 1, 16},
    {detail::kSectionSuspicion, 1, 16},
    {detail::kSectionThrone, 1, 16},
    {detail::kSectionPlots, 1, 16},
    {detail::kSectionDenunciations, 1, 16},
    {detail::kSectionStances, 1, 16},
    {detail::kSectionCoupLog, 1, 16},
    {detail::kSectionGameSetup, 1, 17},
    {detail::kSectionGoals, 1, 17},
    {detail::kSectionKeyDecisions, 1, 17},
    {detail::kSectionScoreHistory, 1, 17},
    {detail::kSectionArmyMeta, 1, 18},
    {detail::kSectionArmies, 1, 18},
    {detail::kSectionArmyOrders, 1, 18},
    {detail::kSectionFortresses, 1, 18},
    {detail::kSectionSieges, 1, 18},
    {detail::kSectionFronts, 1, 18},
    {detail::kSectionBattleLog, 1, 18},
    {detail::kSectionAiMeta, 1, 19},
    {detail::kSectionAiAgents, 1, 19},
    {detail::kSectionAiGoals, 1, 19},
    {detail::kSectionAiFrames, 1, 19},
    {detail::kSectionAiCooldowns, 1, 19},
    {detail::kSectionAiLog, 1, 19},
    {detail::kSectionDiplMeta, 1, 20},
    {detail::kSectionDiplRelations, 1, 20},
    {detail::kSectionDiplMods, 1, 20},
    {detail::kSectionDiplTreaties, 1, 20},
    {detail::kSectionDiplOffers, 1, 20},
    {detail::kSectionDiplFavors, 1, 20},
    {detail::kSectionDiplLog, 1, 20},
    {detail::kSectionRelMeta, 1, 22},
    {detail::kSectionRelDynasties, 1, 22},
    {detail::kSectionRelProvinces, 1, 22},
    {detail::kSectionRelLog, 1, 22},
};

constexpr bool section_ids_fit_the_limit() {
    for (const SectionInfo& info : kSections) {
        if (info.id == 0 || info.id >= kMaxSections) {
            return false;
        }
    }
    return true;
}
static_assert(section_ids_fit_the_limit(), "every section id must be in 1..kMaxSections-1");

// The range of the test-only sections (state_test_hooks.hpp); count 0 = none.
testing::TestSections g_test_sections;

bool is_test_section(std::uint16_t id) {
    return g_test_sections.count != 0 && id >= g_test_sections.first_id &&
           id - g_test_sections.first_id < g_test_sections.count;
}

const SectionInfo* find_section(std::uint16_t id) {
    for (const SectionInfo& info : kSections) {
        if (info.id == id) {
            return &info;
        }
    }
    return nullptr;
}

void write_section(core::ByteWriter& out,
                   std::uint16_t id,
                   std::uint16_t version,
                   const core::ByteWriter& body) {
    out.u16(id);
    out.u16(version);
    out.u32(static_cast<std::uint32_t>(body.size()));
    out.bytes(body.data());
}

}  // namespace

namespace testing {

void set_test_sections(TestSections range) noexcept {
    g_test_sections = range;
}

TestSections test_sections() noexcept {
    return g_test_sections;
}

}  // namespace testing

void World::save_state(core::ByteWriter& out) const {
    out.u32(kStateSchema);

    // clock and randomness
    out.i32(calendar_.today().days());
    out.i64(calendar_.tick_count());
    const core::RngSnapshot rng = rng_.save();
    out.u64(rng.master_seed);
    out.u32(static_cast<std::uint32_t>(rng.streams.size()));
    for (const core::RngStreamState& s : rng.streams) {
        out.u64(s.key);
        out.u64(s.state);
        out.u64(s.inc);
    }

    // dynasties and their index lists (dense order matters; members are the living only)
    out.u32(static_cast<std::uint32_t>(dynasties_.size()));
    for (std::size_t i = 0; i < dynasties_.size(); ++i) {
        out.u32(dynasties_.name[i].value());
        out.u32(dynasties_.head[i].value());
        out.i32(dynasties_.honor[i]);
    }
    for (std::size_t i = 0; i < dynasties_.size(); ++i) {
        out.u32(static_cast<std::uint32_t>(members_[i].size()));
        for (const CharacterId c : members_[i]) {
            out.u32(c.value());
        }
        out.u32(static_cast<std::uint32_t>(owned_provinces_[i].size()));
        for (const ProvinceId p : owned_provinces_[i].values()) {
            out.u32(p.value());
        }
    }

    // provinces
    out.u32(static_cast<std::uint32_t>(provinces_.size()));
    for (std::size_t i = 0; i < provinces_.size(); ++i) {
        out.u32(provinces_.name[i].value());
        out.u32(provinces_.owner[i].value());
        out.i32(provinces_.population[i].raw());
        out.u8(provinces_.development[i]);
    }

    // characters: slot table first (0 free, 1 alive, 2 archived), then one record per slot (free slots
    // hold reset values, archived ones their identity and the facts of the tree)
    const std::size_t capacity = characters_.ids.capacity();
    out.u32(static_cast<std::uint32_t>(capacity));
    out.bytes(characters_.ids.alive_flags());
    for (const std::uint32_t g : characters_.ids.generations()) {
        out.u32(g);
    }
    out.u32(static_cast<std::uint32_t>(characters_.ids.free_list().size()));
    for (const std::uint32_t slot : characters_.ids.free_list()) {
        out.u32(slot);
    }
    for (std::size_t i = 0; i < capacity; ++i) {
        out.u32(characters_.dynasty[i].value());
        out.i32(characters_.birth_date[i].days());
        out.u8(static_cast<std::uint8_t>(characters_.sex[i]));
        out.i32(characters_.health[i].raw());
        out.u32(characters_.father[i].value());
        out.u32(characters_.mother[i].value());
    }

    // ---- extension block (schema 2) ----
    out.u32(flags_);

    using Section = StateSection;
    std::vector<Section> sections;

    {  // section 1: the columns of E7-T02, sparse by id
        std::uint32_t rows = 0;
        for (std::size_t i = 0; i < capacity; ++i) {
            rows += character_extension_is_default(i) ? 0U : 1U;
        }
        if (rows != 0) {
            Section section{kSectionPerson, 1, {}};
            core::ByteWriter& w = section.body;
            const CharacterTable& c = characters_;
            w.u32(rows);
            for (std::size_t i = 0; i < capacity; ++i) {
                if (character_extension_is_default(i)) {
                    continue;
                }
                w.u32(static_cast<std::uint32_t>(i));
                w.u32(c.name[i].value());
                w.u32(c.branch[i].value());
                w.u16(c.portrait[i]);
                w.u8(static_cast<std::uint8_t>(c.legitimacy[i]));
                w.u8(c.cause_of_death[i]);
                w.i32(c.death_date[i].days());
                for (const core::Fixed32 skill : c.skills[i]) {
                    w.i32(skill.raw());
                }
                w.i32(c.fertility[i].raw());
                w.i32(c.stress[i].raw());
                w.i32(c.piety[i].raw());
                w.i32(c.ambition[i].raw());
                w.i32(c.loyalty_head[i].raw());
                w.i32(c.loyalty_emperor[i].raw());
                for (const std::uint16_t trait : c.traits[i]) {
                    w.u16(trait);
                }
                w.u8(c.education_focus[i]);
                w.u32(c.education_tutor[i].value());
                w.u8(c.education_level[i]);
                w.i32(c.planned_death[i].days());
            }
            sections.push_back(std::move(section));
        }
    }
    {  // section 2: unity, succession law, branches
        std::uint32_t rows = 0;
        for (std::size_t d = 0; d < dynasties_.size(); ++d) {
            rows += (dynasties_.unity[d] == kDefaultUnity &&
                     dynasties_.succession_law[d] == SuccessionLaw::Majorat)
                        ? 0U
                        : 1U;
        }
        if (rows != 0 || branches_.size() != 0) {
            Section section{kSectionDynasty, 1, {}};
            core::ByteWriter& w = section.body;
            w.u32(rows);
            for (std::size_t d = 0; d < dynasties_.size(); ++d) {
                if (dynasties_.unity[d] == kDefaultUnity &&
                    dynasties_.succession_law[d] == SuccessionLaw::Majorat) {
                    continue;
                }
                w.u32(static_cast<std::uint32_t>(d));
                w.i32(dynasties_.unity[d].raw());
                w.u8(static_cast<std::uint8_t>(dynasties_.succession_law[d]));
            }
            w.u32(static_cast<std::uint32_t>(branches_.size()));
            for (std::size_t b = 0; b < branches_.size(); ++b) {
                w.u32(branches_.name[b].value());
                w.u32(branches_.dynasty[b].value());
            }
            sections.push_back(std::move(section));
        }
    }

    {  // section 3: kinship, sparse by id
        std::uint32_t rows = 0;
        for (std::size_t i = 0; i < capacity; ++i) {
            rows += kin_is_default(i) ? 0U : 1U;
        }
        if (rows != 0) {
            Section section{kSectionKin, 1, {}};
            core::ByteWriter& w = section.body;
            const CharacterTable& c = characters_;
            w.u32(rows);
            for (std::size_t i = 0; i < capacity; ++i) {
                if (kin_is_default(i)) {
                    continue;
                }
                w.u32(static_cast<std::uint32_t>(i));
                w.u32(c.spouse[i].value());
                w.u8(c.marriages[i]);
                for (const CharacterId ex : c.ex_spouses[i]) {
                    w.u32(ex.value());
                }
                for (const CharacterId godparent : c.godparent[i]) {
                    w.u32(godparent.value());
                }
            }
            sections.push_back(std::move(section));
        }
    }

    if (!pregnancies_.empty()) {
        Section section{kSectionPregnancy, 1, {}};
        core::ByteWriter& w = section.body;
        w.u32(static_cast<std::uint32_t>(pregnancies_.size()));
        for (const Pregnancy& p : pregnancies_) {
            w.u32(p.mother.value());
            w.u32(p.father.value());
            w.i32(p.conceived.days());
            w.i32(p.due.days());
            w.u8(static_cast<std::uint8_t>(p.end));
            w.u8(static_cast<std::uint8_t>(p.legitimacy));
        }
        sections.push_back(std::move(section));
    }

    if (!chronicles_.empty()) {
        Section section{kSectionChronicle, 1, {}};
        core::ByteWriter& w = section.body;
        w.u32(static_cast<std::uint32_t>(chronicles_.size()));
        for (const auto& [dynasty, entries] : chronicles_) {
            w.u32(dynasty.value());
            w.u16(static_cast<std::uint16_t>(entries.size()));
            for (const ChronicleEntry& entry : entries) {
                w.i32(entry.date.days());
                w.u8(static_cast<std::uint8_t>(entry.kind));
                w.u32(entry.a.value());
                w.u32(entry.b.value());
                w.i32(entry.param);
            }
        }
        sections.push_back(std::move(section));
    }

    if (!opinions_.empty()) {
        Section section{kSectionOpinion, 1, {}};
        core::ByteWriter& w = section.body;
        w.u32(static_cast<std::uint32_t>(opinions_.size()));
        for (const auto& [holder, entries] : opinions_) {
            w.u32(holder.value());
            w.u8(static_cast<std::uint8_t>(entries.size()));
            for (const OpinionEntry& entry : entries) {
                std::uint8_t source_count = 0;
                while (source_count < entry.sources.size() && entry.sources[source_count].value.raw() != 0) {
                    ++source_count;
                }
                w.u32(entry.target.value());
                w.u8(source_count);
                for (std::uint8_t s = 0; s < source_count; ++s) {
                    const OpinionSource& source = entry.sources[s];
                    w.u16(source.reason);
                    w.i32(source.value.raw());
                }
            }
        }
        sections.push_back(std::move(section));
    }

    if (dynasty_mode()) {
        std::uint32_t rows = 0;
        for (const core::Fixed32 prestige : dynasties_.prestige) {
            rows += prestige != kDefaultPrestige ? 1U : 0U;
        }
        for (const StandingHistory& history : standing_history_) {
            rows += dynasties_.prestige[history.dynasty.index()] == kDefaultPrestige ? 1U : 0U;
        }
        if (rows != 0) {
            Section section{kSectionStanding, 1, {}};
            core::ByteWriter& w = section.body;
            w.u32(rows);
            auto history = standing_history_.begin();
            for (std::size_t d = 0; d < dynasties_.size(); ++d) {
                const bool has_history = history != standing_history_.end() && history->dynasty.index() == d;
                const core::Fixed32 prestige = dynasties_.prestige[d];
                if (!has_history && prestige == kDefaultPrestige) {
                    continue;
                }
                w.u32(static_cast<std::uint32_t>(d));
                w.i32(prestige.raw());
                w.u8(has_history ? static_cast<std::uint8_t>(history->changes.size()) : std::uint8_t{0});
                if (has_history) {
                    for (const StandingChange& change : history->changes) {
                        w.i32(change.date.days());
                        w.u8(static_cast<std::uint8_t>(change.metric));
                        w.u16(change.reason);
                        w.i32(change.delta.raw());
                    }
                    ++history;
                }
            }
            sections.push_back(std::move(section));
        }
    }

    feud_write_section(sections);       // id 8, after the sections of E7 above
    influence_write_section(sections);  // id 10, after the sections of E7
    family_write_sections(sections);    // ids 16..23, 25 and 26, after E7 and before the economy
    economy_write_sections(sections);   // ids 32..40, after the sections above
    events_write_sections(sections);    // ids 48..57, after the economy
    court_write_sections(sections);     // ids 64..71, after the events
    crisis_write_sections(sections);    // ids 72..78, after the court
    game_write_sections(sections);      // ids 84..87, after the crisis
    army_write_sections(sections);      // ids 96..102, after the game
    ai_write_sections(sections);        // ids 104..109, after the armies
    dipl_write_sections(sections);      // ids 112..118, after the AI
    religion_write_sections(sections);  // ids 120..123
    for (std::uint16_t i = 0; i < g_test_sections.count; ++i) {  // test-only, ids above 40
        Section section{static_cast<std::uint16_t>(g_test_sections.first_id + i), 1, {}};
        section.body.u32(section.id);
        sections.push_back(std::move(section));
    }

    out.u16(static_cast<std::uint16_t>(sections.size()));
    for (const Section& section : sections) {
        write_section(out, section.id, section.version, section.body);
    }
}

core::Result<World, core::Error> World::load_state(core::ByteReader& in) {
    return load_state(in, {});
}

core::Result<World, core::Error>
World::load_state(core::ByteReader& in, std::string_view scenario, const religion::ReligionRules* rules) {
    const std::uint32_t schema = in.u32();
    if (!in.ok() || schema == 0) {
        return fail("unsupported or missing world state schema");
    }
    if (schema > kStateSchema) {
        return fail("the world state was written by a newer version of the game");
    }

    const Date today = Date::from_days(in.i32());
    const std::int64_t ticks = in.i64();
    if (!in.ok() || ticks < 0 || !is_sane_date(today)) {
        return fail("invalid clock in world state");
    }

    core::RngSnapshot rng;
    rng.master_seed = in.u64();
    const std::uint32_t stream_count = in.u32();
    if (!in.can_hold(stream_count, 24)) {
        return fail("invalid random stream table");
    }
    rng.streams.reserve(stream_count);
    for (std::uint32_t i = 0; i < stream_count; ++i) {
        core::RngStreamState s;
        s.key = in.u64();
        s.state = in.u64();
        s.inc = in.u64();
        if (!rng.streams.empty() && s.key <= rng.streams.back().key) {
            return fail("random streams are not sorted by key");
        }
        rng.streams.push_back(s);
    }

    World world(today, rng.master_seed);
    world.calendar_ = TickCalendar::restore(today, ticks);
    world.rng_.restore(rng);

    // Dynasty extensions (unity, law, prestige) start at their defaults before sections are read.
    const std::uint32_t dynasty_count = in.u32();
    if (!in.can_hold(dynasty_count, 12 + 8)) {
        return fail("invalid dynasty table");
    }
    for (std::uint32_t i = 0; i < dynasty_count; ++i) {
        world.dynasties_.name.emplace_back(in.u32());
        world.dynasties_.head.emplace_back(in.u32());
        world.dynasties_.honor.push_back(in.i32());
        world.dynasties_.unity.push_back(kDefaultUnity);
        world.dynasties_.prestige.push_back(kDefaultPrestige);
        world.dynasties_.succession_law.push_back(SuccessionLaw::Majorat);
        world.members_.emplace_back();
        world.owned_provinces_.emplace_back();
    }
    std::vector<std::vector<std::uint32_t>> member_lists(dynasty_count);
    std::vector<std::vector<std::uint32_t>> owned_lists(dynasty_count);
    for (std::uint32_t d = 0; d < dynasty_count; ++d) {
        for (auto* list : {&member_lists[d], &owned_lists[d]}) {
            const std::uint32_t n = in.u32();
            if (!in.can_hold(n, 4)) {
                return fail("invalid dynasty index list");
            }
            list->reserve(n);
            for (std::uint32_t k = 0; k < n; ++k) {
                list->push_back(in.u32());
            }
        }
    }

    // provinces
    const std::uint32_t province_count = in.u32();
    if (!in.can_hold(province_count, 13)) {
        return fail("invalid province table");
    }
    for (std::uint32_t i = 0; i < province_count; ++i) {
        world.provinces_.name.emplace_back(in.u32());
        world.provinces_.owner.emplace_back(in.u32());
        world.provinces_.population.push_back(core::Fixed32::from_raw(in.i32()));
        world.provinces_.development.push_back(in.u8());
    }

    // characters
    const std::uint32_t capacity = in.u32();
    if (capacity > kMaxCharacterIds || !in.can_hold(capacity, 1 + 4 + 21)) {
        return fail("invalid character table");
    }
    const auto alive_span = in.bytes(capacity);
    std::vector<std::uint8_t> alive(alive_span.begin(), alive_span.end());
    std::vector<std::uint32_t> generation(capacity);
    for (auto& g : generation) {
        g = in.u32();
    }
    const std::uint32_t free_count = in.u32();
    if (!in.can_hold(free_count, 4)) {
        return fail("invalid free list");
    }
    std::vector<std::uint32_t> free_list(free_count);
    for (auto& slot : free_list) {
        slot = in.u32();
    }
    if (!in.ok() ||
        !world.characters_.ids.restore(std::move(alive), std::move(generation), std::move(free_list))) {
        return fail("inconsistent character slot table");
    }
    // Schema 4 (E7-T04) introduced archived rows (slot state 2); no older file can hold one.
    if (schema < 4 && world.characters_.ids.retired_count() != 0) {
        return fail("archived character rows need state schema 4");
    }
    CharacterTable& chars = world.characters_;
    for (std::uint32_t i = 0; i < capacity; ++i) {
        world.grow_character_columns();  // E7-T02 columns start at their defaults
        chars.dynasty[i] = DynastyId(in.u32());
        chars.birth_date[i] = Date::from_days(in.i32());
        const std::uint8_t sex = in.u8();
        if (sex > 1) {
            return fail("invalid sex value");
        }
        chars.sex[i] = static_cast<Sex>(sex);
        chars.health[i] = core::Fixed32::from_raw(in.i32());
        const CharacterId father(in.u32());
        const CharacterId mother(in.u32());
        if ((father.valid() && father.value() >= capacity) ||
            (mother.valid() && mother.value() >= capacity)) {
            return fail("parent reference out of range");
        }
        chars.father[i] = father;
        chars.mother[i] = mother;
    }
    if (!in.ok()) {
        return fail("world state is truncated");
    }

    // Rebuild the index lists in the saved order.
    for (std::uint32_t d = 0; d < dynasty_count; ++d) {
        for (const std::uint32_t c : member_lists[d]) {
            if (c >= capacity || !world.characters_.ids.is_alive(CharacterId(c)) ||
                chars.dynasty[c].value() != d || world.member_pos_[c] != kNoMember) {
                return fail("inconsistent member index");
            }
            world.member_add(DynastyId(d), CharacterId(c));
        }
        for (const std::uint32_t p : owned_lists[d]) {
            if (p >= province_count || world.provinces_.owner[p].value() != d ||
                !world.owned_provinces_[d].insert(ProvinceId(p))) {
                return fail("inconsistent province ownership index");
            }
        }
    }

    // ---- migration steps ----
    // Schema 1 -> 2: there is no extension block. Flags are 0 (E1 mode), every E7-T02 column keeps
    // its default and the derived data is built below. Schema 2 -> 3 (E7-T03): there is no kin
    // section; every spouse, marriage counter, former spouse and godparent stays at its default and
    // the child lists are derived from the parent columns that schema 1 already had. Parents of a
    // dynasty-mode world are checked by check_invariants(). Schema 5 -> 6 (E7-T16): earlier
    // saves have no chronicle section, so every dynasty starts with an empty chronicle.
    // Schema 6 -> 7 (E7-T17): earlier saves have no opinion section and start with empty opinions.
    // Schema 7 -> 8 (E7-T14): earlier saves keep default prestige and empty standing history.
    if (schema >= 2) {
        const std::uint32_t flags = in.u32();
        if (!in.ok() || (flags & ~kWorldFlagDynastyMode) != 0) {
            return fail("unknown world flags");
        }
        world.flags_ = flags;

        const std::uint16_t section_count = in.u16();
        // Every section has a header of 8 bytes, so a count the rest of the file cannot hold is damage.
        if (!in.ok() || section_count > kMaxSections || !in.can_hold(section_count, 8)) {
            return fail("invalid section count");
        }
        std::uint16_t previous_id = 0;
        for (std::uint16_t s = 0; s < section_count; ++s) {
            const std::uint16_t id = in.u16();
            const std::uint16_t version = in.u16();
            const std::uint32_t length = in.u32();
            const auto fail_section = [id](const char* message) { return fail(message, id); };
            if (!in.ok() || id <= previous_id) {
                return fail_section("world state sections are malformed or out of order");
            }
            previous_id = id;
            const bool test_section = is_test_section(id);
            const SectionInfo* info = test_section ? nullptr : find_section(id);
            const bool petition_push =
                id == detail::kSectionCourtPetitions && version == 2 && schema >= kCourtPetitionPushSchema;
            const bool quota_progress =
                id == detail::kSectionCourtFavor && version == 2 && schema >= kCourtFavorQuotaSchema;
            const bool founder_name =
                id == detail::kSectionGameSetup && version == 2 && schema >= kFounderNameSchema;
            const bool decision_details =
                id == detail::kSectionKeyDecisions && version == 2 && schema >= kKeyDecisionDetailsSchema;
            const bool commander_wounds =
                id == detail::kSectionBattleLog && version == 2 && schema >= kCommanderWoundsSchema;
            if (test_section ? version != 1
                             : (info == nullptr ||
                                (!petition_push && !quota_progress && !decision_details && !founder_name &&
                                 !commander_wounds && info->version != version) ||
                                info->min_schema > schema)) {
                return fail_section("unknown or unsupported world state section");
            }
            const std::span<const std::uint8_t> bytes = in.bytes(length);
            if (!in.ok()) {
                return fail_section("world state section is truncated");
            }
            core::ByteReader sr(bytes);

            if (test_section) {
                if (sr.u32() != id) {
                    return fail_section("invalid test section");
                }
            } else if (id == kSectionPerson) {
                const std::uint32_t rows = sr.u32();
                if (!sr.can_hold(rows, kPersonRowBytes)) {
                    return fail_section("invalid person section");
                }
                bool have_previous = false;
                std::uint32_t previous_row = 0;
                for (std::uint32_t r = 0; r < rows; ++r) {
                    const std::uint32_t row = sr.u32();
                    if (!sr.ok() || row >= capacity || (have_previous && row <= previous_row)) {
                        return fail_section("person rows are out of range or out of order");
                    }
                    have_previous = true;
                    previous_row = row;
                    chars.name[row] = core::StringId(sr.u32());
                    chars.branch[row] = BranchId(sr.u32());
                    chars.portrait[row] = sr.u16();
                    const std::uint8_t legitimacy = sr.u8();
                    if (legitimacy >= kLegitimacyCount) {
                        return fail_section("invalid legitimacy value");
                    }
                    chars.legitimacy[row] = static_cast<Legitimacy>(legitimacy);
                    chars.cause_of_death[row] = sr.u8();
                    chars.death_date[row] = Date::from_days(sr.i32());
                    for (core::Fixed32& skill : chars.skills[row]) {
                        skill = core::Fixed32::from_raw(sr.i32());
                    }
                    chars.fertility[row] = core::Fixed32::from_raw(sr.i32());
                    chars.stress[row] = core::Fixed32::from_raw(sr.i32());
                    chars.piety[row] = core::Fixed32::from_raw(sr.i32());
                    chars.ambition[row] = core::Fixed32::from_raw(sr.i32());
                    chars.loyalty_head[row] = core::Fixed32::from_raw(sr.i32());
                    chars.loyalty_emperor[row] = core::Fixed32::from_raw(sr.i32());
                    for (std::uint16_t& trait : chars.traits[row]) {
                        trait = sr.u16();
                    }
                    chars.education_focus[row] = sr.u8();
                    chars.education_tutor[row] = CharacterId(sr.u32());
                    chars.education_level[row] = sr.u8();
                    chars.planned_death[row] = Date::from_days(sr.i32());
                    // Range checks that depend on the rest of the world (branch exists and belongs
                    // to the dynasty, scales, traits) are done by check_invariants() below.
                }
            } else if (id == kSectionKin) {
                const std::uint32_t rows = sr.u32();
                if (!sr.can_hold(rows, kKinRowBytes)) {
                    return fail_section("invalid kin section");
                }
                // A reference is either "none" or an id inside the table; whether it points to a
                // sensible person (alive, symmetric, packed) is for check_invariants().
                const auto reference = [&](CharacterId& out_id) {
                    out_id = CharacterId(sr.u32());
                    return !out_id.valid() || out_id.value() < capacity;
                };
                bool have_previous = false;
                std::uint32_t previous_row = 0;
                for (std::uint32_t r = 0; r < rows; ++r) {
                    const std::uint32_t row = sr.u32();
                    if (!sr.ok() || row >= capacity || (have_previous && row <= previous_row)) {
                        return fail_section("kin rows are out of range or out of order");
                    }
                    have_previous = true;
                    previous_row = row;
                    bool in_range = reference(chars.spouse[row]);
                    chars.marriages[row] = sr.u8();
                    for (CharacterId& ex : chars.ex_spouses[row]) {
                        in_range = reference(ex) && in_range;
                    }
                    for (CharacterId& godparent : chars.godparent[row]) {
                        in_range = reference(godparent) && in_range;
                    }
                    if (!in_range) {
                        return fail_section("kin row refers to a person outside the table");
                    }
                    if (chars.marriages[row] > kMaxMarriages) {
                        return fail_section("invalid marriage counter");
                    }
                }
            } else if (id == kSectionPregnancy) {
                const std::uint32_t rows = sr.u32();
                if (!world.dynasty_mode() || rows == 0 || rows > capacity ||
                    !sr.can_hold(rows, kPregnancyRowBytes)) {
                    return fail_section("invalid pregnancy section");
                }
                world.pregnancies_.reserve(rows);
                std::uint32_t previous_mother = 0;
                for (std::uint32_t r = 0; r < rows; ++r) {
                    Pregnancy p;
                    const std::uint32_t mother = sr.u32();
                    const std::uint32_t father = sr.u32();
                    p.conceived = Date::from_days(sr.i32());
                    p.due = Date::from_days(sr.i32());
                    const std::uint8_t end = sr.u8();
                    const std::uint8_t legitimacy = sr.u8();
                    if (!sr.ok() || mother >= capacity || father >= capacity ||
                        (r != 0 && mother <= previous_mother)) {
                        return fail_section("pregnancy rows are out of range or out of order");
                    }
                    if (end >= kPregnancyEndCount || legitimacy >= kLegitimacyCount) {
                        return fail_section("invalid pregnancy outcome or legitimacy");
                    }
                    previous_mother = mother;
                    p.mother = CharacterId(mother);
                    p.father = CharacterId(father);
                    p.end = static_cast<PregnancyEnd>(end);
                    p.legitimacy = static_cast<Legitimacy>(legitimacy);
                    world.pregnancies_.push_back(p);
                    // Whether the mother is alive and a woman, and the dates, are for check_invariants().
                }
            } else if (id == kSectionChronicle) {
                const std::uint32_t rows = sr.u32();
                if (!world.dynasty_mode() || rows == 0 || rows > dynasty_count ||
                    !sr.can_hold(rows, kMinChronicleRowBytes)) {
                    return fail_section("invalid chronicle section");
                }
                std::uint32_t previous_row = 0;
                for (std::uint32_t r = 0; r < rows; ++r) {
                    const std::uint32_t row = sr.u32();
                    const std::uint16_t count = sr.u16();
                    if (!sr.ok() || row >= dynasty_count || (r != 0 && row <= previous_row)) {
                        return fail_section("chronicle rows are out of range or out of order");
                    }
                    if (count == 0 || count > kMaxChronicleEntries ||
                        !sr.can_hold(count, kChronicleEntryBytes)) {
                        return fail_section("invalid chronicle entry count");
                    }
                    previous_row = row;
                    auto& entries = world.chronicles_[DynastyId(row)];
                    entries.reserve(count);
                    for (std::uint16_t i = 0; i < count; ++i) {
                        const Date date = Date::from_days(sr.i32());
                        const auto kind = static_cast<ChronicleKind>(sr.u8());
                        if (kind < ChronicleKind::Birth || kind > ChronicleKind::Note) {
                            return fail_section("invalid chronicle entry kind");
                        }
                        const CharacterId a(sr.u32());
                        const CharacterId b(sr.u32());
                        const std::int32_t param = sr.i32();
                        entries.push_back({date, kind, a, b, param});
                    }
                }
            } else if (id == kSectionOpinion) {
                const std::uint32_t rows = sr.u32();
                if (!world.dynasty_mode() || rows == 0 || rows > chars.ids.alive_count() ||
                    !sr.can_hold(rows, kMinOpinionRowBytes)) {
                    return fail_section("invalid opinion section");
                }
                world.opinions_.reserve(rows);
                std::uint32_t previous_holder = 0;
                for (std::uint32_t r = 0; r < rows; ++r) {
                    const std::uint32_t holder = sr.u32();
                    const std::uint8_t count = sr.u8();
                    if (!sr.ok() || holder >= capacity || (r != 0 && holder <= previous_holder)) {
                        return fail_section("opinion holders are out of range or out of order");
                    }
                    if (count == 0 || count > kMaxOpinions || !sr.can_hold(count, kMinOpinionRelationBytes)) {
                        return fail_section("invalid opinion relation count");
                    }
                    previous_holder = holder;
                    world.opinions_.push_back({CharacterId(holder), {}});
                    auto& entries = world.opinions_.back().entries;
                    entries.reserve(count);
                    std::uint32_t previous_target = 0;
                    for (std::uint8_t i = 0; i < count; ++i) {
                        const std::uint32_t target = sr.u32();
                        const std::uint8_t sources = sr.u8();
                        if (!sr.ok() || target >= capacity || (i != 0 && target <= previous_target)) {
                            return fail_section("opinion targets are out of range or out of order");
                        }
                        if (sources == 0 || sources > kMaxOpinionSources ||
                            !sr.can_hold(sources, kOpinionSourceBytes)) {
                            return fail_section("invalid opinion source count");
                        }
                        previous_target = target;
                        OpinionEntry entry{};
                        entry.target = CharacterId(target);
                        OpinionReason previous_reason = 0;
                        for (std::uint8_t source_index = 0; source_index < sources; ++source_index) {
                            const OpinionReason reason = sr.u16();
                            const std::int32_t value = sr.i32();
                            if (value == 0 || (source_index != 0 && reason <= previous_reason)) {
                                return fail_section("opinion sources are empty or out of order");
                            }
                            previous_reason = reason;
                            entry.sources[source_index] = {reason, core::Fixed32::from_raw(value)};
                        }
                        entries.push_back(entry);
                    }
                }
            } else if (id == kSectionStanding) {
                const std::uint32_t rows = sr.u32();
                if (!world.dynasty_mode() || rows == 0 || rows > dynasty_count ||
                    !sr.can_hold(rows, kMinStandingRowBytes)) {
                    return fail_section("invalid standing section");
                }
                std::uint32_t previous_dynasty = 0;
                for (std::uint32_t r = 0; r < rows; ++r) {
                    const std::uint32_t dynasty = sr.u32();
                    const core::Fixed32 prestige = core::Fixed32::from_raw(sr.i32());
                    const std::uint8_t count = sr.u8();
                    if (!sr.ok() || dynasty >= dynasty_count || (r != 0 && dynasty <= previous_dynasty)) {
                        return fail_section("standing dynasties are out of range or out of order");
                    }
                    if (count > kMaxStandingChanges || !sr.can_hold(count, kStandingChangeBytes) ||
                        (count == 0 && prestige == kDefaultPrestige)) {
                        return fail_section("invalid standing change count or default row");
                    }
                    previous_dynasty = dynasty;
                    world.dynasties_.prestige[dynasty] = prestige;
                    if (count == 0) {
                        continue;
                    }
                    world.standing_history_.push_back({DynastyId(dynasty), {}});
                    auto& changes = world.standing_history_.back().changes;
                    changes.reserve(count);
                    for (std::uint8_t change = 0; change < count; ++change) {
                        const Date date = Date::from_days(sr.i32());
                        const auto metric = static_cast<StandingMetric>(sr.u8());
                        if (metric < StandingMetric::Honor || metric > StandingMetric::Prestige) {
                            return fail_section("invalid standing metric");
                        }
                        const StandingReason reason = sr.u16();
                        const core::Fixed32 delta = core::Fixed32::from_raw(sr.i32());
                        changes.push_back({date, metric, reason, delta});
                    }
                }
            } else if ((id >= detail::kSectionFamilyCounters && id <= detail::kSectionDispute) ||
                       id == detail::kSectionMarriageRefusals || id == detail::kSectionMarriageSearch) {
                if (const char* problem = world.family_read_section(id, sr)) {
                    return fail_section(problem);
                }
            } else if (id == detail::kSectionFeudPairs) {
                if (const char* problem = world.feud_read_section(sr)) {
                    return fail_section(problem);
                }
            } else if (id == detail::kSectionInfluence) {
                if (const char* problem = world.influence_read_section(sr)) {
                    return fail_section(problem);
                }
            } else if (id >= detail::kSectionCourtMeta && id <= detail::kSectionCourtOrders) {
                if (const char* problem = world.court_read_section(id, version, sr)) {
                    return fail_section(problem);
                }
            } else if (id >= detail::kSectionGameSetup && id <= detail::kSectionScoreHistory) {
                if (const char* problem = world.game_read_section(id, version, sr)) {
                    return fail_section(problem);
                }
            } else if (id >= detail::kSectionArmyMeta && id <= detail::kSectionBattleLog) {
                if (const char* problem = world.army_read_section(id, sr, version)) {
                    return fail_section(problem);
                }
            } else if (id >= detail::kSectionAiMeta && id <= detail::kSectionAiLog) {
                if (const char* problem = world.ai_read_section(id, sr)) {
                    return fail_section(problem);
                }
            } else if (id >= detail::kSectionDiplMeta && id <= detail::kSectionDiplLog) {
                if (const char* problem = world.dipl_read_section(id, sr)) {
                    return fail_section(problem);
                }
            } else if (id >= detail::kSectionRelMeta && id <= detail::kSectionRelLog) {
                if (const char* problem = world.religion_read_section(id, sr)) {
                    return fail_section(problem);
                }
            } else if (id >= detail::kSectionRealm && id <= detail::kSectionCoupLog) {
                if (const char* problem = world.crisis_read_section(id, sr)) {
                    return fail_section(problem);
                }
            } else if (id >= detail::kSectionEventsMeta && id <= detail::kSectionEventJournal) {
                if (const char* problem = world.events_read_section(id, sr)) {
                    return fail_section(problem);
                }
            } else if (id >= detail::kSectionEconomy) {
                if (const char* problem = world.economy_read_section(id, sr)) {
                    return fail_section(problem);
                }
            } else {  // kSectionDynasty
                const std::uint32_t rows = sr.u32();
                if (!sr.can_hold(rows, kDynastyRowBytes)) {
                    return fail_section("invalid dynasty section");
                }
                bool have_previous = false;
                std::uint32_t previous_row = 0;
                for (std::uint32_t r = 0; r < rows; ++r) {
                    const std::uint32_t row = sr.u32();
                    if (!sr.ok() || row >= dynasty_count || (have_previous && row <= previous_row)) {
                        return fail_section("dynasty rows are out of range or out of order");
                    }
                    have_previous = true;
                    previous_row = row;
                    world.dynasties_.unity[row] = core::Fixed32::from_raw(sr.i32());
                    const std::uint8_t law = sr.u8();
                    if (law >= kSuccessionLawCount) {
                        return fail_section("invalid succession law");
                    }
                    world.dynasties_.succession_law[row] = static_cast<SuccessionLaw>(law);
                }
                const std::uint32_t branch_count = sr.u32();
                if (!sr.can_hold(branch_count, kBranchRowBytes)) {
                    return fail_section("invalid branch table");
                }
                for (std::uint32_t b = 0; b < branch_count; ++b) {
                    const core::StringId name(sr.u32());
                    const DynastyId owner(sr.u32());
                    if (!sr.ok() || !owner.valid() || owner.value() >= dynasty_count) {
                        return fail_section("branch refers to an unknown dynasty");
                    }
                    world.branches_.name.push_back(name);
                    world.branches_.dynasty.push_back(owner);
                }
            }
            if (!sr.ok() || !sr.at_end()) {
                return fail_section("world state section is malformed");
            }
        }
    }

    if (schema < 9) {
        world.economy_migrate_policies();  // 8 -> 9: the policies of the dynasties are all "default"
    }
    if (schema < 10) {
        // 9 -> 10: keep the fractional kopecks while annual ppm use an exact monthly denominator.
        for (std::int32_t& carry : world.economy_.loans.interest_carry) {
            if (carry < 0 || carry > 999'999) {
                return fail("old loan interest carry is out of range");
            }
            carry *= 12;
        }
    }
    if (schema < 12) {
        // 11 -> 12: no family data existed; coded ledger columns absent in old saves are already zero.
        world.family_ = family::State{};
    }
    if (schema < 13) {
        // 12 -> 13 (E11-T03): no event state existed; every table is empty and the meta record is default.
        world.events_ = events::State{};
    }
    if (schema < 14) {
        // 13 -> 14 (E10-T03): no court and no influence existed; every table is empty, the counters
        // start at 1 and there is no servant market yet.
        world.court_ = court::State{};
        world.influence_ = InfluenceState{};
    }
    if (schema < 15) {
        // 14 -> 15 (E7-T26): no feud table existed; it starts empty and the levels are derived from the
        // opinions by the rules of E7-T28.
        world.feuds_.clear();
    }
    if (schema < 16) {
        // 15 -> 16 (E12-T03): the crisis tables were not saved; the world has no crisis (the Realm is
        // disabled, every table is empty and the counters start at 1). Only a scenario enables it.
        world.crisis_ = crisis::State{};
    }
    if (schema < 17) {
        // 16 -> 17 (E30-T03): no game tables existed. A world whose E11 list of players was not empty gets
        // the GameSetup of a running game of the smallest listed house; the list itself is emptied.
        world.game_ = game::State{};
        world.game_migrate_player_list(scenario);
    }
    if (schema < 18) {
        // 17 -> 18 (E16-T03): the army tables were not saved; the world has no armies (disabled, every
        // table empty, counters at 1). Only a scenario enables them.
        world.army_ = army::State{};
    }
    if (schema < 19) {
        // 18 -> 19 (E17-T03): the AI tables were not saved; the world has no AI (disabled, every table
        // empty, the log counter at 1). Only a scenario enables it.
        world.ai_ = ai::State{};
    }
    if (schema < 20) {
        // 19 -> 20 (E15-T03): the diplomacy tables were not saved; the world has no diplomacy (disabled,
        // every table empty, counters at 1). Only a scenario enables it. The lines of the ledger for the
        // codes 206..209 are zero (section 36 reads by code).
        world.diplomacy_ = diplomacy::State{};
    }
    // Only schema 22 and later can supply religion sections. Older saves and disabled worlds
    // retain the default empty state and never need to load rules.
    if (world.religion_enabled()) {
        const auto init = [&](const religion::ReligionRules& active) {
            return world.init_religion_context(active, world.religion_.meta.default_faith);
        };
        if (!(rules ? init(*rules) : init(religion::ReligionRules::defaults()))) {
            return fail("invalid religion metadata or incompatible religion rules");
        }
        world.rebuild_religion_transitions();
    }
    world.rebuild_derived_indexes();
    world.rebuild_event_indexes();
    world.rebuild_court_indexes();
    world.rebuild_crisis_indexes();
    world.rebuild_army_indexes();  // the derived indexes of the armies are never saved
    const std::vector<std::string> problems = world.check_invariants();
    if (!problems.empty()) {
        return R::err(core::Error{10, "world state violates invariants: " + problems.front()});
    }
    return R::ok(std::move(world));
}

}  // namespace pat::sim
