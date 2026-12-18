#include "pat/sim/religion/tables.hpp"
#include "pat/sim/world.hpp"

#include <doctest/doctest.h>

#include "world_fixture.hpp"

using namespace pat::sim;
namespace rel = pat::sim::religion;
using pat::core::StringId;

namespace {
std::vector<std::uint8_t> saved(const World& world) {
    pat::core::ByteWriter out;
    world.save_state(out);
    return out.take();
}
World religion_world(bool enabled = true) {
    World world(Date::from_ymd(1703, 1, 1), 7);
    REQUIRE(world.enable_dynasty_mode());
    for (std::uint32_t i = 0; i < 3; ++i) {
        const auto house = world.create_dynasty(StringId(10 + i));
        CharacterInit init;
        init.dynasty = house;
        init.sex = Sex::Male;
        init.birth_date = Date::from_ymd(1670, 1, 1);
        REQUIRE(world.create_character(init).valid());
        REQUIRE(world.create_province(StringId(20 + i), house, pat::core::Fixed32::from_int(100)).valid());
    }
    if (enabled)
        REQUIRE(world.enable_religion(rel::ReligionRules::defaults()));
    return world;
}
}  // namespace

TEST_CASE("religion state: opt-in and sparse defaults do not touch the disabled world") {
    auto world = religion_world(false);
    const auto hash = world.compute_hash();
    const auto before = saved(world);
    CHECK_FALSE(world.religion_enabled());
    CHECK(world.religion() == rel::State{});
    const auto disabled_province = world.province_faith(ProvinceId(0));
    CHECK(disabled_province.faith[0] == rel::kEmptyFaith);
    CHECK(disabled_province.share_pm[0] == 0);
    CHECK(world.dynasty_faith(DynastyId(0)).faith == 0);
    CHECK_FALSE(world.set_church_state({}));
    CHECK_FALSE(world.set_dynasty_faith({}));
    CHECK_FALSE(world.set_province_faith({}));
    CHECK_FALSE(world.append_religion_log({}).has_value());
    auto invalid = rel::ReligionRules::defaults();
    invalid.faiths[1].id = 1;
    CHECK_FALSE(world.enable_religion(invalid));
    CHECK_FALSE(world.enable_religion(rel::ReligionRules::defaults(), 99));
    CHECK(world.compute_hash() == hash);
    CHECK(saved(world) == before);
    CHECK(world.rng().size() == 0);
    pat::test::require_valid(world);

    REQUIRE(world.enable_religion(rel::ReligionRules::defaults()));
    CHECK_FALSE(world.enable_religion(rel::ReligionRules::defaults()));
    CHECK(world.religion().dynasties.empty());
    CHECK(world.religion().provinces.empty());
    CHECK(world.province_faith(ProvinceId(99)).faith[0] == rel::kEmptyFaith);
    CHECK(world.province_faith(ProvinceId(99)).share_pm[0] == 0);
    CHECK(world.dynasty_faith(DynastyId(99)).faith == 0);
    const auto house = world.dynasty_faith(DynastyId(1));
    CHECK(house.faith == 1);
    CHECK(house.stance == rel::FaithStance::Support);
    CHECK(house.favor_x100 == 5000);
    CHECK(house.pending_due == kNoDate);
    const auto province = world.province_faith(ProvinceId(1));
    CHECK(province.faith[0] == 1);
    CHECK(province.share_pm[0] == 1000);
    CHECK(world.find_dynasty_faith(DynastyId(1)) == nullptr);
    REQUIRE(world.set_dynasty_faith(house));
    CHECK(world.find_dynasty_faith(DynastyId(1)) == nullptr);
    pat::test::require_valid(world);

    World legacy(Date::from_ymd(1703, 1, 1), 7);
    CHECK_FALSE(legacy.enable_religion(rel::ReligionRules::defaults()));
}

TEST_CASE("religion state: keyed rows and snapshots are deterministic") {
    auto a = religion_world();
    auto b = a;
    for (const auto key : {2U, 0U, 1U}) {
        auto r = a.dynasty_faith(DynastyId(key));
        r.favor_x100 = 6000;
        REQUIRE(a.set_dynasty_faith(r));
        auto p = a.province_faith(ProvinceId(key));
        p.faith[1] = 2;
        p.share_pm = {600, 400, 0, 0};
        REQUIRE(a.set_province_faith(p));
    }
    for (const auto key : {0U, 1U, 2U}) {
        auto r = b.dynasty_faith(DynastyId(key));
        r.favor_x100 = 6000;
        REQUIRE(b.set_dynasty_faith(r));
        auto p = b.province_faith(ProvinceId(key));
        p.faith[1] = 2;
        p.share_pm = {600, 400, 0, 0};
        REQUIRE(b.set_province_faith(p));
    }
    CHECK(a.religion() == b.religion());
    for (std::uint32_t i = 0; i < 3; ++i) {
        CHECK(a.religion().dynasties[i].dynasty == DynastyId(i));
        CHECK(a.religion().provinces[i].province == ProvinceId(i));
    }
    auto copy = a;
    REQUIRE(copy.erase_dynasty_faith(DynastyId(1)));
    CHECK_FALSE(copy.erase_dynasty_faith(DynastyId(1)));
    REQUIRE(copy.erase_province_faith(ProvinceId(1)));
    CHECK(a.religion().dynasties.size() == 3);
    CHECK(a.religion().provinces.size() == 3);
    auto reset = copy.province_faith(ProvinceId(0));
    reset.faith = {1, rel::kEmptyFaith, rel::kEmptyFaith, rel::kEmptyFaith};
    reset.share_pm = {1000, 0, 0, 0};
    REQUIRE(copy.set_province_faith(reset));
    CHECK(copy.find_province_faith(ProvinceId(0)) == nullptr);
    reset.faith[1] = 2;
    REQUIRE(copy.set_province_faith(reset));
    CHECK(copy.find_province_faith(ProvinceId(0)) == nullptr);
    auto house_reset = a.dynasty_faith(DynastyId(1));
    house_reset.favor_x100 = 5000;
    REQUIRE(a.set_dynasty_faith(house_reset));
    CHECK(a.find_dynasty_faith(DynastyId(1)) != nullptr);
    pat::test::require_valid(a);
    pat::test::require_valid(copy);
}

TEST_CASE("religion state: bad house writes fail atomically and one transition replaces another") {
    auto world = religion_world();
    auto good = world.dynasty_faith(DynastyId(0));
    good.favor_x100 = 6000;
    REQUIRE(world.set_dynasty_faith(good));
    const auto before = world.religion();
    auto reject = [&](rel::DynastyFaithRow row) {
        CHECK_FALSE(world.set_dynasty_faith(row));
        CHECK(world.religion() == before);
    };
    auto row = good;
    row.faith = 16;
    reject(row);
    row = good;
    row.faith = 2;
    reject(row);
    row = good;
    row.stance = rel::FaithStance::Schism;
    reject(row);
    row = good;
    row.favor_x100 = -1;
    reject(row);
    row = good;
    row.favor_x100 = 10001;
    reject(row);
    row = good;
    row.sub = 1;
    reject(row);
    row = good;
    row.hidden = 1;
    reject(row);
    row = good;
    row.locked_until = world.today();
    reject(row);
    row = good;
    row.dynasty = DynastyId(99);
    reject(row);
    row = good;
    row.pending_target = 2;
    reject(row);
    row = good;
    row.pending_since = world.today();
    reject(row);
    row.pending_target = 2;
    row.pending_due = world.today();
    reject(row);
    row.pending_due = Date::from_ymd(1703, 7, 1);
    REQUIRE(world.set_dynasty_faith(row));
    row.pending_due = Date::from_ymd(1703, 8, 1);
    REQUIRE(world.set_dynasty_faith(row));
    CHECK(world.religion().dynasties.size() == 1);
    CHECK(world.dynasty_faith(DynastyId(0)).pending_due == row.pending_due);
    row = good;
    row.faith = 2;
    row.stance = rel::FaithStance::Schism;
    row.favor_x100 = 3000;
    REQUIRE(world.set_dynasty_faith(row));
    row.favor_x100 = 3001;
    CHECK_FALSE(world.set_dynasty_faith(row));
    pat::test::require_valid(world);
}

TEST_CASE("religion state: province slots, carries and nondefault faith registry") {
    auto world = religion_world();
    const auto good = world.province_faith(ProvinceId(0));
    const auto before = world.religion();
    auto reject = [&](rel::ProvinceFaithRow row) {
        CHECK_FALSE(world.set_province_faith(row));
        CHECK(world.religion() == before);
    };
    auto row = good;
    row.share_pm[0] = 999;
    reject(row);
    row = good;
    row.faith[1] = 1;
    reject(row);
    row = good;
    row.faith[0] = 2;
    row.faith[1] = 1;
    reject(row);
    row = good;
    row.faith[1] = 99;
    reject(row);
    row = good;
    row.faith[2] = 2;
    reject(row);
    row = good;
    row.carry[1] = 1;
    reject(row);
    row = good;
    row.carry[0] = 1000;
    reject(row);
    row = good;
    row.carry[0] = -1000;
    reject(row);
    row = good;
    row.flags = 1;
    reject(row);
    row = good;
    row.province = ProvinceId(99);
    reject(row);
    row = good;
    row.carry[0] = 999;
    REQUIRE(world.set_province_faith(row));
    CHECK(world.find_province_faith(row.province) != nullptr);  // Never lose a fractional carry.
    row.carry[0] = -999;
    REQUIRE(world.set_province_faith(row));
    row.carry[0] = 0;
    REQUIRE(world.set_province_faith(row));
    CHECK(world.find_province_faith(row.province) == nullptr);
    pat::test::require_valid(world);

    auto custom = religion_world(false);
    auto rules = rel::ReligionRules::defaults();
    const auto base = rules.faiths.front();
    rules.faiths.clear();
    for (std::uint8_t id = 1; id <= 16; ++id) {
        auto faith = base;
        faith.id = id;
        faith.key = "faith_" + std::to_string(id);
        faith.status = id == 15   ? rel::FaithStatus::Official
                       : id == 16 ? rel::FaithStatus::Persecuted
                                  : rel::FaithStatus::Tolerated;
        rules.faiths.push_back(faith);
    }
    rules.stance_costs[0].faith = 16;
    rules.stance_costs[1].faith = 15;
    rules.favor_baseline_support = 62;
    REQUIRE(custom.enable_religion(rules, 16));
    CHECK(custom.dynasty_faith(DynastyId(0)).faith == 15);
    CHECK(custom.dynasty_faith(DynastyId(0)).favor_x100 == 6200);
    CHECK(custom.province_faith(ProvinceId(0)).faith[0] == 16);
    auto schism = custom.dynasty_faith(DynastyId(0));
    schism.faith = 16;
    schism.stance = rel::FaithStance::Schism;
    schism.favor_x100 = 0;
    REQUIRE(custom.set_dynasty_faith(schism));
    CHECK(custom.province_faith(ProvinceId(0)).band == 0x0F);
    auto high = custom.province_faith(ProvinceId(0));
    high.faith = {15, 16, rel::kEmptyFaith, rel::kEmptyFaith};
    high.share_pm = {400, 600, 0, 0};
    REQUIRE(custom.set_province_faith(high));
    CHECK(custom.province_faith(ProvinceId(0)).faith[1] == 16);
    CHECK(custom.province_faith(ProvinceId(0)).share_pm[1] == 600);
    CHECK(custom.province_faith(ProvinceId(0)).band == 0x0F);
    pat::test::require_valid(custom);
}

TEST_CASE("religion state: Church Council and metadata invariants reject invalid writes") {
    auto world = religion_world();
    auto church = world.religion().church;
    auto reject = [&](rel::ChurchState row) {
        const auto before = world.religion();
        CHECK_FALSE(world.set_church_state(row));
        CHECK(world.religion() == before);
    };
    auto row = church;
    row.authority_x100 = -1;
    reject(row);
    row = church;
    row.unity_x100 = 10001;
    reject(row);
    row = church;
    row.dependence_x100 = 10001;
    reject(row);
    row = church;
    row.conflict_sent_x100 = 10001;
    reject(row);
    row = church;
    row.policy = static_cast<rel::ChurchPolicy>(3);
    reject(row);
    row = church;
    row.agenda = static_cast<rel::ChurchAgenda>(0);
    reject(row);
    row = church;
    row.head_form = static_cast<rel::HeadForm>(0);
    reject(row);
    row = church;
    row.council_stage = rel::CouncilStage::Convened;
    reject(row);
    row.council_opened = world.today();
    row.council_due = world.today();
    reject(row);
    row.council_due = Date::from_ymd(1703, 4, 1);
    REQUIRE(world.set_church_state(row));
    row.head_form = rel::HeadForm::Synod;
    reject(row);
    row.head_form = rel::HeadForm::Patriarch;
    reject(row);
    row.council_stage = rel::CouncilStage::None;
    row.council_opened = kNoDate;
    row.council_due = kNoDate;
    REQUIRE(world.set_church_state(row));
    auto meta = world.religion().meta;
    meta.ob_avg_pm = 1001;
    CHECK_FALSE(world.set_religion_meta(meta));
    meta.ob_avg_pm = 500;
    meta.councils = 1;
    REQUIRE(world.set_religion_meta(meta));
    meta.councils = 0;
    CHECK_FALSE(world.set_religion_meta(meta));
    meta.councils = 1;
    meta.log_seq = 7;
    CHECK_FALSE(world.set_religion_meta(meta));
    pat::test::require_valid(world);
}

TEST_CASE("religion state: changing houses drops only the last member's former house") {
    auto world = religion_world();
    const DynastyId original(0);
    const DynastyId recipient(1);
    auto row = world.dynasty_faith(original);
    row.favor_x100 = 6200;
    REQUIRE(world.set_dynasty_faith(row));
    auto other = world.dynasty_faith(recipient);
    other.favor_x100 = 7100;
    REQUIRE(world.set_dynasty_faith(other));
    const CharacterId person(0);
    world.set_character_dynasty(person, original);
    CHECK(world.dynasty_faith(original) == row);
    SUBCASE("last member joins another house") {
        world.set_character_dynasty(person, recipient);
        CHECK(world.dynasty_extinct(original));
        CHECK(world.find_dynasty_faith(original) == nullptr);
    }
    SUBCASE("last member leaves the house") {
        world.set_character_dynasty(person, {});
        CHECK(world.dynasty_extinct(original));
        CHECK(world.find_dynasty_faith(original) == nullptr);
    }
    SUBCASE("another member remains") {
        world.set_character_dynasty(CharacterId(2), original);
        world.set_character_dynasty(person, recipient);
        CHECK_FALSE(world.dynasty_extinct(original));
        CHECK(world.dynasty_faith(original) == row);
    }
    CHECK(world.dynasty_faith(recipient) == other);
    pat::test::require_valid(world);
}

TEST_CASE("religion state: bounded monotone journal and extinction cleanup") {
    auto world = religion_world();
    auto row = world.dynasty_faith(DynastyId(0));
    row.favor_x100 = 6000;
    REQUIRE(world.set_dynasty_faith(row));
    for (std::uint32_t i = 1; i <= 70; ++i) {
        rel::LogEntry entry;
        entry.kind = rel::LogKind::Donation;
        entry.a = static_cast<std::int32_t>(i);
        entry.seq = 999;  // Ignored: World assigns.
        CHECK(world.append_religion_log(entry) == i);
    }
    REQUIRE(world.religion().log.size() == 64);
    CHECK(world.religion().log.front().seq == 7);
    CHECK(world.religion().log.back().seq == 70);
    CHECK(world.religion().meta.log_seq == 70);
    auto before = world.religion();
    rel::LogEntry bad;
    bad.kind = static_cast<rel::LogKind>(99);
    CHECK_FALSE(world.append_religion_log(bad));
    bad.kind = rel::LogKind::Donation;
    bad.subject = 99;
    CHECK_FALSE(world.append_religion_log(bad));
    bad.subject = 0;
    bad.date = Date::from_ymd(1704, 1, 1);
    CHECK_FALSE(world.append_religion_log(bad));
    CHECK(world.religion() == before);
    CHECK(world.die(CharacterId(0), CauseOfDeath::OldAge));
    CHECK(world.dynasty_extinct(DynastyId(0)));
    CHECK(world.find_dynasty_faith(DynastyId(0)) == nullptr);
    CHECK_FALSE(world.set_dynasty_faith(row));
    CHECK(world.religion().log.size() == 64);  // History remains after extinction.
    pat::test::require_valid(world);
}
