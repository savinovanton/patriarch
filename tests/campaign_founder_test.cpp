#include "pat/content/campaign.hpp"
#include "pat/data/pd_parser.hpp"

#include <doctest/doctest.h>

#include <filesystem>
#include <string>

#include "test_files.hpp"

namespace {

using pat::content::read_campaign_founder;
using pat::data::ErrorCode;

constexpr auto kFounder = R"pd(format_version = 1
founder "main" {
    surname = "Соколин"
    house_genitive = "Соколиных"
    name = given_name:ivan
    father = petr
    province = province:ru_tver
}
)pd";

}  // namespace

TEST_CASE("Campaign founder file reads scenario keys and preserves UTF-8 text") {
    const pat::test::TempDir dir("campaign_founder");
    std::string source = kFounder;
    SUBCASE("optional fields have defaults") {}
    SUBCASE("explicit choices override defaults") {
        source.insert(source.rfind('}'), R"pd(    motto = "Честь превыше всего"
    look = 2
    coat = 3
    family = no
    faith = old_believers
)pd");
    }
    const bool uses_defaults = source == kFounder;
    dir.write("founder.pd", source);
    const auto loaded = read_campaign_founder(dir.path() / "founder.pd");
    REQUIRE(loaded.has_value());
    const auto& founder = loaded.value();
    CHECK(founder.custom.surname == "Соколин");
    CHECK(founder.custom.house_genitive == "Соколиных");
    CHECK(founder.name == "ivan");
    CHECK(founder.father == "petr");
    CHECK(founder.province == "ru_tver");
    CHECK(founder.custom.motto == (uses_defaults ? "" : "Честь превыше всего"));
    CHECK(founder.custom.look == (uses_defaults ? 0 : 2));
    CHECK(founder.custom.coat == (uses_defaults ? 0 : 3));
    CHECK(founder.family == (uses_defaults ? 1 : 0));
    CHECK(founder.faith == (uses_defaults ? 1 : 2));
}

TEST_CASE("Campaign founder file rejects invalid input with its source location") {
    const pat::test::TempDir dir("campaign_founder_error");
    std::string source = kFounder;
    auto code = ErrorCode::WrongType;
    const char* location = "founder.pd:5:";
    SUBCASE("reference kind must match the field") {
        source.replace(source.find("given_name"), std::string("given_name").size(), "province");
    }
    SUBCASE("malformed UTF-8 is reported by the .pd parser") {
        source.insert(source.find("province:ru_tver"), 1, '\xFF');
        code = ErrorCode::BadUtf8;
        location = "founder.pd:7:";
    }
    SUBCASE("unsupported format versions are rejected") {
        source[source.find('1')] = '2';
        code = ErrorCode::UnsupportedVersion;
        location = "founder.pd:1:";
    }
    SUBCASE("a second block is rejected") {
        source += "founder \"other\" { surname = \"A\" house_genitive = \"B\" name = ivan father = petr "
                  "province = ru_tver }\n";
        code = ErrorCode::DuplicateObject;
        location = "founder.pd:9:";
    }
    dir.write("founder.pd", source);
    const auto loaded = read_campaign_founder(dir.path() / "founder.pd");
    REQUIRE_FALSE(loaded.has_value());
    CHECK(loaded.error().code == static_cast<int>(code));
    CHECK(loaded.error().message.find(location) != std::string::npos);
}

TEST_CASE("Campaign founder file rejects input over the .pd byte limit") {
    const pat::test::TempDir dir("campaign_founder_bytes");
    const auto path = dir.path() / "founder.pd";
    dir.write("founder.pd", kFounder);
    std::filesystem::resize_file(path, pat::data::kMaxFileBytes + 1);
    const auto loaded = read_campaign_founder(path);
    REQUIRE_FALSE(loaded.has_value());
    CHECK(loaded.error().code == static_cast<int>(ErrorCode::FileTooLarge));
    CHECK(loaded.error().message.find("founder.pd:1:1:") != std::string::npos);
}
