// E7-T26: the feud table of the World (docs/dev/house-relations-model.md sections 3.2, 10 and 18.1): the
// writers and readers, the invariants R-1...R-5 and R-8 (death and a change of house), the ceiling with its
// eviction, the structures of the commands 22...24 and the fold of "other" by the weakest magnitude (F1).
// Saving, migration and hash part 38 are pinned by feud_save_test.cpp.

#include "pat/core/bytes.hpp"
#include "pat/core/fixed.hpp"
#include "pat/sim/command.hpp"
#include "pat/sim/command_log.hpp"
#include "pat/sim/economy/breakdown.hpp"
#include "pat/sim/feud.hpp"
#include "pat/sim/relations_rules.hpp"
#include "pat/sim/simulation.hpp"
#include "pat/sim/world.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include "world_fixture.hpp"

using namespace pat::sim;
using pat::core::Fixed32;
using pat::core::StringId;

namespace {

Date today() {
    return Date::from_ymd(1703, 4, 12);
}

struct House {
    World world{today(), 726};
    std::vector<CharacterId> members;  // house 0
    CharacterId outsider;              // house 1

    explicit House(std::size_t count = 4) {
        REQUIRE(world.enable_dynasty_mode());
        REQUIRE(world.create_dynasty(StringId(1)) == DynastyId(0));
        REQUIRE(world.create_dynasty(StringId(2)) == DynastyId(1));
        for (std::size_t i = 0; i < count; ++i) {
            members.push_back(person(DynastyId(0)));
        }
        outsider = person(DynastyId(1));
    }

    CharacterId person(DynastyId house) {
        CharacterInit init;
        init.dynasty = house;
        init.sex = Sex::Male;
        init.birth_date = Date::from_ymd(1670, 1, 1);
        const CharacterId id = world.create_character(init);
        REQUIRE(id.valid());
        return id;
    }
};

std::size_t feud_part() {
    return static_cast<std::size_t>(ExtPart::Feud);
}

Fixed32 points(int value) {
    return Fixed32::from_int(value);
}

OpinionSource source(OpinionReason reason, int value) {
    return {reason, points(value)};
}

std::vector<OpinionSource> sources_of(const World& world, CharacterId from, CharacterId to) {
    const auto span = world.opinion_sources(from, to);
    return {span.begin(), span.end()};
}

}  // namespace

TEST_CASE("feud: a world without feuds has no rows and no part 38") {
    House h;
    CHECK(h.world.feud_rows().empty());
    CHECK(h.world.feud_pair(h.members[0], h.members[1]) == nullptr);
    CHECK(h.world.feud_level(h.members[0], h.members[1]) == FeudLevel::None);
    CHECK(h.world.feud_effective_level(h.members[0], h.members[1]) == FeudLevel::None);
    CHECK(h.world.compute_hash().ext[feud_part()] == 0);
    CHECK(ext_part_name(feud_part()) == "feud");
    CHECK(feud_part() == 38);
    // Lowering a pair without a row and clearing dates that are not set change nothing.
    CHECK(h.world.set_feud_level(h.members[0], h.members[1], FeudLevel::None, today()));
    CHECK(h.world.begin_truce(h.members[0], h.members[1], kNoDate));
    CHECK(h.world.set_mediation_ready(h.members[0], h.members[1], kNoDate));
    CHECK(h.world.clear_feud_dirty(h.members[0], h.members[1]));
    CHECK(h.world.feud_rows().empty());
}

TEST_CASE("feud cooperation: either direction, active truce and additive explanation") {
    House h;
    const auto a = h.members[0];
    const auto b = h.members[1];
    RelationsRules rules;
    rules.rivalry_permille = 635;
    economy::Breakdown explanation;
    const auto office = [&] {
        return cooperation(h.world, rules, a, b, CooperationKind::Office, &explanation);
    };
    CHECK(office().factor_permille == 1000);
    CHECK(explanation.root().code == relations_term::kCooperation);
    CHECK(explanation.root().unit == economy::Unit::Permille);
    CHECK(explanation.is_consistent());

    REQUIRE(h.world.set_feud_level(b, a, FeudLevel::Rivalry, today()));
    CHECK(office().factor_permille == 635);
    CHECK(explanation.total() == 635);
    CHECK(explanation.find(relations_term::kCooperationRivalry) != economy::kNoNode);
    CHECK(explanation.is_consistent());
    REQUIRE(h.world.set_feud_level(a, b, FeudLevel::Feud, today()));
    CHECK(office().denial == FeudDenial::FeudRefusal);
    CHECK(explanation.total() == 0);
    CHECK(explanation.find(relations_term::kCooperationFeud) != economy::kNoNode);
    CHECK(explanation.is_consistent());
    CHECK(cooperation(h.world, b, a, CooperationKind::Order).denial == FeudDenial::FeudRefusal);
    CHECK(cooperation(h.world, a, h.outsider, CooperationKind::Office).factor_permille == 1000);

    REQUIRE(h.world.begin_truce(a, b, today() + 1));
    const auto during = office();
    CHECK(during.factor_permille == 1000);
    CHECK(during.level == FeudLevel::Cooling);
    CHECK(during.denial == FeudDenial::None);
    CHECK(explanation.find(relations_term::kCooperationTruce) != economy::kNoNode);
    CHECK(explanation.is_consistent());
    const auto* row = h.world.feud_pair(a, b);
    REQUIRE(row != nullptr);
    const auto expired = cooperation(rules, *row, today() + 1, CooperationKind::Council);
    CHECK(expired.level == FeudLevel::Feud);
    CHECK(expired.denial == FeudDenial::None);
    CHECK(h.world.feud_level(a, b) == FeudLevel::Feud);
}

TEST_CASE("feud cooperation: snapshots retain session rules and restores rebind the active balance") {
    House h;
    const auto a = h.members[0];
    const auto b = h.members[1];
    REQUIRE(h.world.set_feud_level(a, b, FeudLevel::Rivalry, today()));
    const auto hash = h.world.compute_hash();
    RelationsRules rules;
    rules.rivalry_permille = 610;
    SimulationConfig config;
    config.relations_rules = std::make_shared<const RelationsRules>(rules);
    Simulation simulation(h.world, config);
    const auto snapshot = simulation.snapshot();
    rules.rivalry_permille = 820;
    simulation.set_relations_content(std::make_shared<const RelationsRules>(rules));
    simulation.restore_state(h.world, {});
    CHECK(cooperation(*snapshot, a, b, CooperationKind::Office).factor_permille == 610);
    CHECK(cooperation(simulation.world(), a, b, CooperationKind::Office).factor_permille == 820);
    CHECK(simulation.world().compute_hash() == hash);
    simulation.set_relations_content(nullptr);
    CHECK(cooperation(simulation.world(), a, b, CooperationKind::Office).factor_permille ==
          RelationsRules::defaults().rivalry_permille);
}

TEST_CASE("feud: directed levels, effective level, since and the peak of the episode") {
    House h;
    const CharacterId a = h.members[2];
    const CharacterId b = h.members[1];  // b < a: the row is (b, a)
    REQUIRE(h.world.set_feud_level(a, b, FeudLevel::Rivalry, today()));
    const FeudRow* row = h.world.feud_pair(a, b);
    REQUIRE(row != nullptr);
    CHECK(row == h.world.feud_pair(b, a));
    CHECK(row->lo == b);
    CHECK(row->hi == a);
    CHECK(row->level_hi_lo == FeudLevel::Rivalry);
    CHECK(row->level_lo_hi == FeudLevel::None);
    CHECK(h.world.feud_level(a, b) == FeudLevel::Rivalry);
    CHECK(h.world.feud_level(b, a) == FeudLevel::None);
    CHECK(h.world.feud_effective_level(b, a) == FeudLevel::Rivalry);
    CHECK(row->since == today());
    CHECK(row->peak == FeudLevel::Rivalry);
    pat::test::require_valid(h.world);

    // The other side rises above: since moves, the peak follows.
    const Date later = today() + 30;
    REQUIRE(h.world.set_feud_level(b, a, FeudLevel::Feud, later));
    row = h.world.feud_pair(a, b);
    CHECK(row->since == later);
    CHECK(row->peak == FeudLevel::Feud);
    // Cooling down does not move since and keeps the peak of the episode.
    REQUIRE(h.world.set_feud_level(b, a, FeudLevel::Cooling, later + 10));
    row = h.world.feud_pair(a, b);
    CHECK(row->since == later);
    CHECK(row->peak == FeudLevel::Feud);
    CHECK(h.world.feud_effective_level(a, b) == FeudLevel::Rivalry);
    // Both sides at None: the row has nothing left and goes.
    REQUIRE(h.world.set_feud_level(a, b, FeudLevel::None, later + 20));
    REQUIRE(h.world.set_feud_level(b, a, FeudLevel::None, later + 20));
    CHECK(h.world.feud_rows().empty());
    pat::test::require_valid(h.world);
}

TEST_CASE("feud: invalid pairs, levels and dates change nothing") {
    House h;
    const CharacterId a = h.members[0];
    const CharacterId b = h.members[1];
    CHECK_FALSE(h.world.set_feud_level(a, a, FeudLevel::Feud, today()));
    CHECK_FALSE(h.world.set_feud_level(a, h.outsider, FeudLevel::Feud, today()));
    CHECK_FALSE(h.world.set_feud_level(a, CharacterId(999), FeudLevel::Feud, today()));
    CHECK_FALSE(h.world.set_feud_level(a, b, static_cast<FeudLevel>(4), today()));
    CHECK_FALSE(h.world.set_feud_level(a, b, FeudLevel::Feud, kNoDate));
    CHECK_FALSE(h.world.mark_feud_dirty(a, h.outsider));
    // R-5: a truce or a cooldown lies within 1700-01-01 and today + 5 years.
    CHECK_FALSE(h.world.begin_truce(a, b, Date::from_ymd(1699, 12, 31)));
    CHECK_FALSE(h.world.begin_truce(a, b, Date::from_ymd(1708, 4, 13)));
    CHECK_FALSE(h.world.set_mediation_ready(a, b, Date::from_ymd(1708, 4, 13)));
    CHECK(h.world.feud_rows().empty());
    CHECK(h.world.begin_truce(a, b, Date::from_ymd(1708, 4, 12)));
    CHECK(h.world.set_mediation_ready(a, b, Date::from_ymd(1700, 1, 1)));
    pat::test::require_valid(h.world);

    REQUIRE(h.world.die(h.members[3], CauseOfDeath::Illness));
    CHECK_FALSE(h.world.set_feud_level(a, h.members[3], FeudLevel::Cooling, today()));

    World plain(today(), 1);  // E1 mode: no feuds
    CHECK_FALSE(plain.mark_feud_dirty(CharacterId(0), CharacterId(1)));
}

TEST_CASE("feud: truce, cooldown and the dirty mark keep a row without levels") {
    House h;
    const CharacterId a = h.members[0];
    const CharacterId b = h.members[1];
    const Date until = today() + 720;
    REQUIRE(h.world.begin_truce(a, b, until));
    REQUIRE(h.world.feud_pair(a, b) != nullptr);
    CHECK(h.world.feud_pair(a, b)->truce_until == until);
    CHECK(h.world.feud_effective_level(a, b) == FeudLevel::None);
    REQUIRE(h.world.set_mediation_ready(b, a, today() + 180));
    REQUIRE(h.world.mark_feud_dirty(a, b));
    CHECK((h.world.feud_pair(a, b)->flags & kFeudFlagDirty) != 0);
    pat::test::require_valid(h.world);

    REQUIRE(h.world.begin_truce(a, b, kNoDate));
    REQUIRE(h.world.set_mediation_ready(a, b, kNoDate));
    REQUIRE(h.world.feud_pair(a, b) != nullptr);  // still dirty
    REQUIRE(h.world.clear_feud_dirty(a, b));
    CHECK(h.world.feud_rows().empty());

    // An expired truce keeps its row until the pass that clears it (E7-T28): time alone breaks nothing.
    REQUIRE(h.world.begin_truce(a, b, today() + 1));
    h.world.advance_day();
    h.world.advance_day();
    REQUIRE(h.world.feud_pair(a, b) != nullptr);
    pat::test::require_valid(h.world);
}

TEST_CASE("feud: death and a change of house erase the rows of the person (R-3, R-8)") {
    House h(5);
    const auto& m = h.members;
    REQUIRE(h.world.set_feud_level(m[0], m[1], FeudLevel::Feud, today()));
    REQUIRE(h.world.set_feud_level(m[2], m[1], FeudLevel::Cooling, today()));
    REQUIRE(h.world.begin_truce(m[3], m[4], today() + 100));
    REQUIRE(h.world.mark_feud_dirty(m[0], m[4]));
    CHECK(h.world.feud_rows().size() == 4);

    REQUIRE(h.world.die(m[1], CauseOfDeath::Illness));
    CHECK(h.world.feud_rows().size() == 2);
    for (const FeudRow& row : h.world.feud_rows()) {
        CHECK(row.lo != m[1]);
        CHECK(row.hi != m[1]);
    }
    pat::test::require_valid(h.world);

    h.world.set_character_dynasty(m[4], DynastyId(1));
    CHECK(h.world.feud_rows().empty());
    pat::test::require_valid(h.world);
}

TEST_CASE("feud: a full table evicts the weakest row unless the new row is weaker still") {
    House h(92);  // 92 members: 4,186 pairs
    const auto& m = h.members;
    std::size_t added = 0;
    for (std::size_t i = 0; i < m.size() && added < kMaxFeudRows; ++i) {
        for (std::size_t j = i + 1; j < m.size() && added < kMaxFeudRows; ++j) {
            // The first row stays the weakest Cooling; every other row is a Rivalry.
            const FeudLevel level = added == 0 ? FeudLevel::Cooling : FeudLevel::Rivalry;
            REQUIRE(h.world.set_feud_level(m[i], m[j], level, today()));
            ++added;
        }
    }
    REQUIRE(h.world.feud_rows().size() == kMaxFeudRows);
    const auto first = h.world.feud_rows().front().key();
    const CharacterId a = m[90];
    const CharacterId b = m[91];
    REQUIRE(h.world.feud_pair(a, b) == nullptr);

    // A new row with only a dirty mark (level None) would be the weakest: it is refused.
    CHECK_FALSE(h.world.mark_feud_dirty(a, b));
    CHECK_FALSE(h.world.begin_truce(a, b, today() + 10));
    CHECK(h.world.feud_rows().size() == kMaxFeudRows);
    // A Rivalry evicts the single Cooling row.
    REQUIRE(h.world.set_feud_level(a, b, FeudLevel::Rivalry, today()));
    CHECK(h.world.feud_rows().size() == kMaxFeudRows);
    CHECK(h.world.feud_pair(first.first, first.second) == nullptr);
    CHECK(h.world.feud_effective_level(a, b) == FeudLevel::Rivalry);
    // Ties among Rivalries: the smallest pair leaves for a Feud; another Rivalry would be weaker.
    const auto smallest = h.world.feud_rows().front().key();
    CHECK_FALSE(h.world.set_feud_level(m[89], m[91], FeudLevel::Cooling, today()));
    REQUIRE(h.world.set_feud_level(m[89], m[91], FeudLevel::Feud, today()));
    CHECK(h.world.feud_pair(smallest.first, smallest.second) == nullptr);
    CHECK(h.world.feud_rows().size() == kMaxFeudRows);
    pat::test::require_valid(h.world);
}

TEST_CASE("feud commands: tags 22..24, bytes, applied levels and reserved mediation rules") {
    House h;
    const Command set{
        DynastyId(), cmd::SetFeudLevel{h.members[0], h.members[1], FeudLevel::Feud, FeudChange::TruceBroken}};
    const Command mediate{
        DynastyId(0),
        cmd::MediateFeud{h.members[0], h.members[1], FeudMediationMode::Reconcile, FeudPayment::Influence}};
    const Command gift{DynastyId(0), cmd::GiftToMember{h.members[2], FeudPayment::Money, 600000}};
    CHECK(type_of(set) == CommandType::SetFeudLevel);
    CHECK(type_of(mediate) == CommandType::MediateFeud);
    CHECK(type_of(gift) == CommandType::GiftToMember);
    CHECK(static_cast<int>(CommandType::SetFeudLevel) == 22);
    CHECK(static_cast<int>(CommandType::MediateFeud) == 23);
    CHECK(static_cast<int>(CommandType::GiftToMember) == 24);
    CHECK(to_string(CommandType::SetFeudLevel) == "SetFeudLevel");
    CHECK(to_string(CommandType::MediateFeud) == "MediateFeud");
    CHECK(to_string(CommandType::GiftToMember) == "GiftToMember");
    for (const Command& c : {set, mediate, gift}) {
        pat::core::ByteWriter out;
        write_command(out, c);
        pat::core::ByteReader in(out.data());
        Command back;
        REQUIRE(read_command(in, back));
        CHECK(back == c);
        CHECK(in.remaining() == 0);
    }
    // SetFeudLevel is implemented by E7-T28; mediation and gifts await E7-T31.
    REQUIRE(h.world.add_opinion(h.members[0], h.members[1], points(-65), 203));
    REQUIRE(h.world.begin_truce(h.members[0], h.members[1], today() + 60));
    REQUIRE(validate(h.world, set).has_value());
    apply(h.world, set);
    CHECK(h.world.feud_level(h.members[0], h.members[1]) == FeudLevel::Feud);
    REQUIRE(h.world.feud_pair(h.members[0], h.members[1]) != nullptr);
    CHECK(h.world.feud_pair(h.members[0], h.members[1])->truce_until == kNoDate);
    for (const Command& c : {mediate, gift}) {
        const auto checked = validate(h.world, c);
        REQUIRE_FALSE(checked.has_value());
        CHECK(checked.error().reason == Rejection::InvalidState);
    }
    // Unknown enumerations in the bytes are refused: level 4, change 0 and 6, mode 0 and 3, payment 2.
    const auto damaged = [](const Command& c, std::size_t at, std::uint8_t value) {
        pat::core::ByteWriter out;
        write_command(out, c);
        auto bytes = out.take();
        bytes.at(at) = value;
        pat::core::ByteReader in(bytes);
        Command back;
        return read_command(in, back);
    };
    // One tag byte (22..24 < 128) and the u32 actor, then the fields.
    constexpr std::size_t kFields = 1 + 4;
    CHECK_FALSE(damaged(set, kFields + 8, 4));
    CHECK_FALSE(damaged(set, kFields + 9, 0));
    CHECK_FALSE(damaged(set, kFields + 9, 6));
    CHECK_FALSE(damaged(mediate, kFields + 8, 0));
    CHECK_FALSE(damaged(mediate, kFields + 8, 3));
    CHECK_FALSE(damaged(mediate, kFields + 9, 2));
    CHECK_FALSE(damaged(gift, kFields + 4, 2));
    CHECK(damaged(set, kFields + 8, 3));  // the control: a known level still reads
}

TEST_CASE("opinion F1: a full entry folds its weakest sources into other, the smaller code on a tie") {
    House h;
    World& w = h.world;
    const CharacterId a = h.members[0];
    const CharacterId b = h.members[1];
    // The main cause (41, -30) has the smallest code: before F1 it was the one folded into "other".
    REQUIRE(w.add_opinion(a, b, points(-30), 41));
    REQUIRE(w.add_opinion(a, b, points(-5), 42));
    REQUIRE(w.add_opinion(a, b, points(-6), 43));
    REQUIRE(w.add_opinion(a, b, points(-4), 44));
    CHECK(sources_of(w, a, b) ==
          std::vector<OpinionSource>{source(kOtherOpinionReason, -9), source(41, -30), source(43, -6)});
    CHECK(w.get_opinion(a, b) == points(-45));
    pat::test::require_valid(w);

    // With "other" present, the new source competes with the two named ones (43 is now the weakest).
    REQUIRE(w.add_opinion(a, b, points(-7), 45));
    CHECK(sources_of(w, a, b) ==
          std::vector<OpinionSource>{source(kOtherOpinionReason, -15), source(41, -30), source(45, -7)});
    pat::test::require_valid(w);

    // A strong new cause keeps its name; equal magnitudes fold the smaller code first.
    const CharacterId c = h.members[2];
    REQUIRE(w.add_opinion(a, c, points(10), 52));
    REQUIRE(w.add_opinion(a, c, points(10), 51));
    REQUIRE(w.add_opinion(a, c, points(12), 53));
    REQUIRE(w.add_opinion(a, c, points(40), 60));
    CHECK(sources_of(w, a, c) ==
          std::vector<OpinionSource>{source(kOtherOpinionReason, 20), source(53, 12), source(60, 40)});
    CHECK(w.get_opinion(a, c) == points(72));

    // An "other" change on a full entry without "other" folds the weakest named source into it.
    const CharacterId d = h.members[3];
    REQUIRE(w.add_opinion(a, d, points(-8), 41));
    REQUIRE(w.add_opinion(a, d, points(-9), 42));
    REQUIRE(w.add_opinion(a, d, points(-10), 43));
    REQUIRE(w.add_opinion(a, d, points(-1), kOtherOpinionReason));
    CHECK(sources_of(w, a, d) ==
          std::vector<OpinionSource>{source(kOtherOpinionReason, -9), source(42, -9), source(43, -10)});
    pat::test::require_valid(w);

    // An entry with at most three causes is not touched by F1.
    const CharacterId e = h.outsider;
    REQUIRE(w.add_opinion(a, e, points(5), 41));
    REQUIRE(w.add_opinion(a, e, points(6), 42));
    CHECK(sources_of(w, a, e) == std::vector<OpinionSource>{source(41, 5), source(42, 6)});
}
