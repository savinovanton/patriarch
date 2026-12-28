#include "pat/content/load_errors.hpp"
#include "pat/content/m1_content.hpp"
#include "pat/content/m1_scenario.hpp"
#include "pat/content/province_bindings.hpp"
#include "pat/content/session_assembly.hpp"
#include "pat/data/content_schemas.hpp"
#include "pat/loc/localizer.hpp"
#include "pat/mapdata/map_format.hpp"
#include "pat/mapdata/map_gen.hpp"
#include "pat/mapdata/map_validate.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <string>
#include <utility>
#include <vector>

TEST_CASE("M1 definitions: shipped data is complete, localized and matches a procedural PMD1 map") {
    const pat::data::DirectorySource root{std::string(PATRIARCH_DATA_DIR)};
    const auto loaded = pat::data::load_content(root, pat::data::content_schemas());
    INFO(pat::content::format_errors(loaded.errors));
    REQUIRE(loaded.ok());
    const auto errors = pat::content::validate_m1_definitions(loaded.registry);
    INFO(pat::content::format_errors(errors));
    CHECK(errors.empty());
    for (const auto& [kind, count] : {std::pair{"province", pat::content::kM1ProvinceCount},
                                      std::pair{"dynasty", 4U},
                                      std::pair{"skill", 5U},
                                      std::pair{"trait", 25U}}) {
        const auto* table = loaded.registry.table(kind);
        REQUIRE(table != nullptr);
        CHECK(table->size() == count);
    }
    auto localized = pat::loc::load_localization(root);
    REQUIRE(localized.ok());
    for (const std::string_view kind : {"province", "dynasty", "skill", "trait"}) {
        for (const auto& object : loaded.registry.table(kind)->objects()) {
            for (const std::string_view name : {"name_key", "desc_key"}) {
                if (const auto* value = object.object.body.find(name)) {
                    const auto* key = value->get_if<std::string>();
                    REQUIRE(key != nullptr);
                    INFO(object.object.kind, ":", object.object.id, " ", *key);
                    CHECK(localized.localizer.contains("ru", *key));
                }
            }
        }
    }
    const auto map = pat::mapdata::generate_map(pat::content::m1_map_params());
    REQUIRE(pat::mapdata::validate_map(map));
    const auto decoded = pat::mapdata::deserialize_map(pat::mapdata::serialize_map(map));
    REQUIRE(decoded.has_value());
    auto bindings = pat::content::bind_scenario_provinces(loaded.registry, decoded.value(), {});
    if (!bindings) {
        INFO(pat::content::format_errors(bindings.error()));
        REQUIRE(bindings.has_value());
    }
    CHECK(bindings.value().size() == pat::content::kM1ProvinceCount);
    const auto again = pat::data::load_content(root, pat::data::content_schemas());
    REQUIRE(again.ok());
    CHECK(loaded.registry.content_hash() == again.registry.content_hash());
}

TEST_CASE("M1 scenario: world ids and Russian labels follow validated map keys") {
    const auto map = pat::mapdata::generate_map(pat::content::m1_map_params());
    const auto loaded = pat::content::load_m1_scenario(PATRIARCH_DATA_DIR, map, 7);
    if (!loaded) {
        INFO(loaded.error().message);
        REQUIRE(loaded.has_value());
    }
    const auto& scenario = loaded.value();
    REQUIRE(scenario.map_to_world.size() == pat::content::kM1ProvinceCount + 1);
    REQUIRE(scenario.province_names.size() == pat::content::kM1ProvinceCount + 1);
    CHECK_FALSE(scenario.map_to_world[0].valid());
    CHECK(scenario.province_names[0].empty());
    CHECK(scenario.world.dynasties().size() == 4);
    CHECK(scenario.world.provinces().size() == pat::content::kM1ProvinceCount);
    REQUIRE(scenario.honor_ranks.size() == 5);
    const auto* rank =
        pat::content::honor_rank(scenario.honor_ranks, scenario.world.dynasties().honor.front());
    REQUIRE(rank != nullptr);
    CHECK(rank->name_key == "honor_rank.service.name");
    CHECK(scenario.world.check_invariants().empty());
    // The generated stand-in binds map id i to the i-th definition in id order (#824).
    const auto* first = scenario.registry.find("province", "ru_achinsk");
    REQUIRE(first != nullptr);
    const auto first_id = scenario.map_to_world[1];
    REQUIRE(scenario.world.exists(first_id));
    CHECK(first_id.index() == 0);
    CHECK(scenario.world.provinces().name[first_id.index()] == first->id);
    CHECK(scenario.province_names[1] == "Ачинский острог");
}

TEST_CASE("M1 scenario: a keyed map binds by key and leaves the rest as background") {
    const auto map = pat::mapdata::generate_map(pat::content::m1_map_params());
    const auto plain = pat::content::load_m1_scenario(PATRIARCH_DATA_DIR, map, 7);
    REQUIRE(plain.has_value());
    // Keys of a real map: the content ids with '-' (the map form), in reverse order, so that map ids
    // do not follow the definitions; the last map province is a foreign piece of land.
    const auto* provinces = plain.value().registry.table("province");
    REQUIRE(provinces != nullptr);
    std::vector<std::string> keys;
    for (std::size_t i = provinces->objects().size(); i-- > 1;) {
        std::string key = provinces->objects()[i].object.id;
        std::ranges::replace(key, '_', '-');
        keys.push_back(std::move(key));
    }
    keys.push_back("sweden-1");
    const auto keyed = pat::content::load_m1_scenario(PATRIARCH_DATA_DIR, map, 7, keys);
    // ru_achinsk (the first definition) is not on this map: an error names it.
    REQUIRE_FALSE(keyed.has_value());
    CHECK(keyed.error().message.find("'ru_achinsk' has no map province") != std::string::npos);

    keys.back() = "ru-achinsk";
    keys.push_back("sweden-1");
    auto bigger = pat::mapdata::generate_map({.width = 512,
                                              .height = 256,
                                              .seed = 7,
                                              .province_count = pat::content::kM1ProvinceCount + 1,
                                              .threads = 1});
    REQUIRE(bigger.province_list.size() == keys.size());
    const auto loaded = pat::content::load_m1_scenario(PATRIARCH_DATA_DIR, bigger, 7, keys);
    if (!loaded) {
        INFO(loaded.error().message);
        REQUIRE(loaded.has_value());
    }
    // Same world as on the generated stand-in: provinces follow the definitions, not the map.
    CHECK(loaded.value().world.compute_hash().total == plain.value().world.compute_hash().total);
    CHECK_FALSE(loaded.value().map_to_world.back().valid());
    CHECK(loaded.value().province_names.back().empty());
    const auto moskva = std::ranges::find(keys, std::string("ru-moskva"));
    REQUIRE(moskva != keys.end());
    const auto map_id = static_cast<std::size_t>(moskva - keys.begin()) + 1;
    CHECK(loaded.value().province_names[map_id] == "Москва");
    const auto world_id = loaded.value().map_to_world[map_id];
    CHECK(loaded.value().world.provinces().name[world_id.index()] ==
          loaded.value().registry.find("province", "ru_moskva")->id);
}

TEST_CASE("M1 scenario: reusable definitions preserve fresh seeds and own session content") {
    const auto map = pat::mapdata::generate_map(pat::content::m1_map_params());
    constexpr std::array<std::uint64_t, 2> seeds{7, 8};
    std::vector<pat::content::M1World> worlds;
    std::vector<pat::content::SessionContent> sessions;
    {
        const pat::data::DirectorySource source{std::string(PATRIARCH_DATA_DIR)};
        auto definitions = pat::content::load_m1_definitions(source, map);
        REQUIRE(definitions.has_value());
        for (const auto seed : seeds) {
            auto built = pat::content::build_m1_world(definitions.value(), map, seed);
            REQUIRE(built.has_value());
            sessions.push_back(
                pat::content::SessionContent::from_m1_world(definitions.value(), built.value()));
            worlds.push_back(std::move(built).value());
        }
        const pat::mapdata::MapData invalid_map;
        CHECK_FALSE(pat::content::build_m1_world(definitions.value(), invalid_map, seeds.front()));
        definitions.value().economy.reset();
        CHECK_FALSE(pat::content::build_m1_world(definitions.value(), map, seeds.front()));
    }
    // Definitions, their registry and localizer are gone. Worlds own their state, and session
    // metadata retains shared ownership of the immutable rules and traits needed by later ticks.
    CHECK(worlds[0].world.compute_hash().total != worlds[1].world.compute_hash().total);
    for (std::size_t i = 0; i < seeds.size(); ++i) {
        auto loaded = pat::content::load_m1_scenario(PATRIARCH_DATA_DIR, map, seeds[i]);
        REQUIRE(loaded.has_value());
        auto& reference = loaded.value();
        auto& reused = worlds[i];
        CHECK(reused.replay_id == reference.replay_id);
        CHECK(reused.content_hash == reference.content_hash);
        CHECK(reused.map_to_world == reference.map_to_world);
        CHECK(reused.world.compute_hash().total == reference.world.compute_hash().total);
        const auto original = pat::content::SessionContent::from_scenario(reference);
        CHECK(sessions[i].replay_id == original.replay_id);
        CHECK(sessions[i].content_hash == original.content_hash);
        REQUIRE(sessions[i].traits);
        REQUIRE(sessions[i].economy_rules);
        auto expected = pat::content::assemble_session(original, std::move(reference.world));
        auto actual = pat::content::assemble_session(sessions[i], std::move(reused.world));
        for (int day = 0; day < 3; ++day) {
            expected.tick();
            actual.tick();
            CHECK(actual.world().compute_hash().total == expected.world().compute_hash().total);
        }
    }
}
