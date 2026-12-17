#include "pat/sim/command_log.hpp"
#include "pat/sim/court_rules.hpp"

#include <doctest/doctest.h>

#include <span>
#include <vector>

using namespace pat::sim;

namespace {

struct PartyScene {
    World world{Date::from_ymd(1703, 5, 1), 395};
    CourtRules rules = CourtRules::defaults();
    DynastyId house;
    CommandLog log;

    PartyScene() {
        REQUIRE(world.enable_dynasty_mode());
        house = world.create_dynasty(pat::core::StringId(1));
        REQUIRE(house.valid());
    }

    CommandContent content() const { return {.court = &rules}; }

    void submit(const Command& command, CommandSource source, Rejection expected = Rejection::None) {
        const auto stats = process_commands(world, std::span(&command, 1), source, log, content());
        CHECK(stats.applied == (expected == Rejection::None ? 1U : 0U));
        CHECK(stats.rejected == (expected == Rejection::None ? 0U : 1U));
        REQUIRE_FALSE(log.entries().empty());
        CHECK(log.entries().back().outcome == expected);
    }
};

}  // namespace

TEST_CASE("court party assignment updates sparse favor rows and hashes") {
    PartyScene s;
    const auto unassigned = s.world.compute_hash();
    s.submit({{}, cmd::AssignParty{s.house, court::Party::None}}, CommandSource::Internal);
    CHECK(s.world.court_favor_row(s.house) == nullptr);
    s.submit({{}, cmd::AssignParty{s.house, court::Party::OldNobility}}, CommandSource::Internal);
    REQUIRE(s.world.court_favor_row(s.house) != nullptr);
    CHECK(s.world.court_favor_row(s.house)->party == court::Party::OldNobility);
    const auto assigned = s.world.compute_hash();
    CHECK(assigned != unassigned);
    s.submit({{}, cmd::AssignParty{s.house, court::Party::Church}}, CommandSource::Internal);
    REQUIRE(s.world.court_favor_row(s.house) != nullptr);
    CHECK(s.world.court_favor_row(s.house)->party == court::Party::Church);
    CHECK(s.world.compute_hash() != assigned);
    s.submit({{}, cmd::AssignParty{s.house, court::Party::None}}, CommandSource::Internal);
    CHECK(s.world.court_favor_row(s.house) == nullptr);
    CHECK(s.world.compute_hash() == unassigned);
    CHECK(s.log.external_commands_on(s.world.today()).empty());

    court::Favor expected{.dynasty = s.house,
                          .favor_x100 = 6200,
                          .services = 2,
                          .party_support_on = s.world.today(),
                          .gift_month = 1,
                          .gift_points_x100 = 500,
                          .pressure_band = 1,
                          .last_quota_month = 1,
                          .quota_met_streak = 1};
    REQUIRE(s.world.set_court_favor(expected));
    s.submit({{}, cmd::AssignParty{s.house, court::Party::NewService}}, CommandSource::Internal);
    expected.party = court::Party::NewService;
    REQUIRE(s.world.court_favor_row(s.house) != nullptr);
    CHECK(*s.world.court_favor_row(s.house) == expected);
    s.submit({{}, cmd::AssignParty{s.house, court::Party::None}}, CommandSource::Internal);
    expected.party = court::Party::None;
    REQUIRE(s.world.court_favor_row(s.house) != nullptr);
    CHECK(*s.world.court_favor_row(s.house) == expected);
}

TEST_CASE("court party assignment rejects unauthorized and invalid requests") {
    PartyScene s;
    const cmd::AssignParty assignment{s.house, court::Party::Church};
    const auto before = s.world.compute_hash();
    s.submit({{}, assignment}, CommandSource::External, Rejection::NotAuthorized);
    s.submit({s.house, assignment}, CommandSource::Internal, Rejection::NotAuthorized);
    s.submit({DynastyId(7), assignment}, CommandSource::Internal, Rejection::NotAuthorized);
    s.submit({{}, cmd::AssignParty{DynastyId(7), court::Party::Church}},
             CommandSource::Internal,
             Rejection::UnknownEntity);
    s.submit({{}, cmd::AssignParty{s.house, static_cast<court::Party>(4)}},
             CommandSource::Internal,
             Rejection::InvalidArgument);
    const auto disabled = validate(s.world, Command{{}, assignment}, CommandContent{});
    REQUIRE_FALSE(disabled.has_value());
    CHECK(disabled.error().reason == Rejection::InvalidState);
    CHECK(s.world.compute_hash() == before);
}

TEST_CASE("court party assignment command serializes with tag 140 and a one-byte party") {
    const Command original{DynastyId{}, cmd::AssignParty{DynastyId(0x04030201), court::Party::Church}};
    pat::core::ByteWriter writer;
    write_command(writer, original);
    const auto& bytes = writer.data();
    REQUIRE(bytes.size() == 11);
    CHECK(bytes[0] == 0x8c);
    CHECK(bytes[1] == 0x01);
    CHECK(bytes[6] == 0x01);
    CHECK(bytes[7] == 0x02);
    CHECK(bytes[8] == 0x03);
    CHECK(bytes[9] == 0x04);
    CHECK(bytes[10] == 3);

    pat::core::ByteReader reader(bytes);
    Command decoded;
    REQUIRE(read_command(reader, decoded));
    CHECK(reader.at_end());
    CHECK(decoded == original);
}

TEST_CASE("court party assignment: a mixed log preserves founding, succession and replay input") {
    const auto today = Date::from_ymd(1703, 5, 20);
    const DynastyId house{2};
    const CharacterId claimant{7};
    cmd::FoundDynasty founding;
    founding.custom.surname = "Orlov";
    founding.custom.house_genitive = "Orlovs";
    const Command found{{}, founding};
    const Command support{house, cmd::SupportClaim{claimant, 1}};
    CommandLog log;
    log.append({today,
                CommandSource::Internal,
                Rejection::None,
                {{}, cmd::AssignParty{house, court::Party::NewService}}});
    log.append({today, CommandSource::External, Rejection::None, found});
    log.append({today, CommandSource::External, Rejection::InvalidState, {{}, cmd::SetPlayerDynasty{house}}});
    log.append({today, CommandSource::External, Rejection::None, support});
    log.append({today, CommandSource::Internal, Rejection::None, {{}, cmd::TransferThrone{claimant, 1}}});
    const auto decoded = CommandLog::deserialize(log.serialize());
    REQUIRE(decoded.has_value());
    CHECK(decoded.value() == log);
    const std::vector<Command> replay_input{found, support};
    CHECK(decoded.value().external_commands_on(today) == replay_input);
}
