#include "pat/core/bytes.hpp"
#include "pat/sim/save.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "save_fixture.hpp"
#include "test_files.hpp"

using namespace pat::sim;

namespace {

struct ExpectedFixture {
    std::uint32_t schema = 0;
    std::uint64_t hash = 0;
};

std::map<std::string, ExpectedFixture> read_expected_hashes(const std::filesystem::path& path) {
    std::istringstream manifest(pat::test::read_text(path));
    std::map<std::string, ExpectedFixture> hashes;
    for (std::string line; std::getline(manifest, line);) {
        if (line.empty() || line.starts_with('#')) {
            continue;
        }
        CAPTURE(line);
        std::istringstream entry(line);
        ExpectedFixture expected;
        std::string file;
        REQUIRE(static_cast<bool>(entry >> expected.schema >> std::hex >> expected.hash >> file));
        REQUIRE((entry >> std::ws).eof());
        REQUIRE(hashes.emplace(file, expected).second);
    }
    return hashes;
}

}  // namespace

TEST_CASE("save fixtures: all supported schemas load with their pinned hashes") {
    const auto root = pat::test::save_fixture_directory();
    auto expected_hashes = read_expected_hashes(root / "expected_hashes.txt");
    std::vector<std::filesystem::path> fixtures;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(root)) {
        if (entry.is_regular_file() && entry.path().extension() == ".psv") {
            fixtures.push_back(entry.path());
        }
    }
    std::sort(fixtures.begin(), fixtures.end());

    std::set<std::uint32_t> schemas;
    for (const auto& path : fixtures) {
        const auto relative = path.lexically_relative(root);
        const std::string name = relative.generic_string();
        CAPTURE(name);
        const auto bytes = read_file(path);
        REQUIRE(bytes.has_value());
        const auto loaded = deserialize_save(bytes.value());
        REQUIRE_MESSAGE(loaded.has_value(), (loaded.has_value() ? "" : loaded.error().message));

        const SaveData& save = loaded.value();
        std::uint32_t schema = save.summary.state_schema;
        const auto expected = expected_hashes.find(name);
        if (save.format_version == kSaveFormatVersionLegacy) {
            REQUIRE_MESSAGE(expected != expected_hashes.end(), "legacy save needs an expected hash");
            const auto payload = pat::test::legacy_save_payload(bytes.value());
            pat::core::ByteReader schema_word(payload);
            schema = schema_word.u32();
        }
        if (!relative.parent_path().empty()) {
            CHECK(relative.parent_path().generic_string() == std::to_string(schema));
        }
        schemas.insert(schema);

        std::uint64_t expected_hash = save.summary.world_hash;
        if (expected != expected_hashes.end()) {
            CHECK(schema == expected->second.schema);
            expected_hash = expected->second.hash;
            expected_hashes.erase(expected);
        }
        CHECK(save.world.compute_hash().total == expected_hash);
    }

    for (const auto& [name, expected] : expected_hashes) {
        CHECK_MESSAGE(false, "missing fixture " << name << " for schema " << expected.schema);
    }
    for (std::uint32_t schema = 1; schema < World::kStateSchema; ++schema) {
        CHECK_MESSAGE(schemas.contains(schema), "missing historical fixture for schema " << schema);
    }
}
