#include "pat/content/campaign.hpp"
#include "pat/core/path_utf8.hpp"
#include "pat/data/names_schemas.hpp"
#include "pat/data/pd_parser.hpp"
#include "pat/data/schema.hpp"

#include <cstdint>
#include <fstream>
#include <limits>
#include <string>
#include <utility>

#include "typed_accessors.hpp"

namespace pat::content {
namespace {

using FounderResult = core::Result<CampaignFounder>;

FounderResult fail(const std::filesystem::path& path, const data::Diagnostic& diagnostic) {
    return FounderResult::err(
        {static_cast<int>(diagnostic.code), data::format_diagnostic(core::path_to_utf8(path), diagnostic)});
}

data::SchemaSet founder_schema() {
    using data::Type;
    using data::TypedValue;
    constexpr auto kMaxByte = std::numeric_limits<std::uint8_t>::max();
    data::ObjectSchema founder{"founder"};
    founder.required("surname", Type::string())
        .required("house_genitive", Type::string())
        .required("name", Type::reference(std::string(data::kGivenNameKind)))
        .required("father", Type::reference(std::string(data::kGivenNameKind)))
        .required("province", Type::reference("province"))
        .optional("motto", Type::string(), TypedValue::of(std::string{}))
        .optional("look", Type::integer(0, kMaxByte), TypedValue::of(std::int64_t{0}))
        .optional("coat", Type::integer(0, kMaxByte), TypedValue::of(std::int64_t{0}))
        .optional("family", Type::boolean(), TypedValue::of(true))
        .optional("faith",
                  Type::enumeration({"orthodox", "old_believers"}),
                  TypedValue::of(data::EnumValue{"orthodox", 0}));
    data::SchemaSet schemas;
    schemas.add(std::move(founder));
    return schemas;
}

}  // namespace

core::Result<CampaignFounder> read_campaign_founder(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    if (!input) {
        return fail(path, {{1, 1}, data::ErrorCode::UnreadableSource, "cannot open the founder file"});
    }
    const std::streamsize size = input.tellg();
    if (size < 0) {
        return fail(path,
                    {{1, 1}, data::ErrorCode::UnreadableSource, "cannot determine the founder file size"});
    }
    if (size > static_cast<std::streamsize>(data::kMaxFileBytes)) {
        return fail(path, {{1, 1}, data::ErrorCode::FileTooLarge, "file is larger than 16 MiB"});
    }
    std::string text(static_cast<std::size_t>(size), '\0');
    input.seekg(0);
    if (!input.read(text.data(), size)) {
        return fail(path, {{1, 1}, data::ErrorCode::UnreadableSource, "cannot read the founder file"});
    }

    const auto parsed = data::parse_pd(text);
    if (!parsed.ok()) {
        return fail(path, parsed.errors.front());
    }
    if (parsed.file.format_version != data::kCurrentFormatVersion) {
        return fail(path,
                    {parsed.file.entries.front().value.pos,
                     data::ErrorCode::UnsupportedVersion,
                     "unsupported founder file format_version"});
    }
    static const auto schemas = founder_schema();
    const auto typed = data::validate_file(schemas, parsed.file);
    if (!typed.ok()) {
        return fail(path, typed.errors.front());
    }
    if (typed.objects.empty()) {
        return fail(path, {{1, 1}, data::ErrorCode::MissingField, "expected one founder block"});
    }
    if (parsed.file.entries.size() > 2) {
        return fail(path,
                    {parsed.file.entries[2].pos,
                     data::ErrorCode::DuplicateObject,
                     "a founder file may contain only one header and one founder block"});
    }

    const auto& fields = typed.objects.front().body;
    CampaignFounder founder;
    founder.custom.surname = *detail::value_of<std::string>(fields, "surname");
    founder.custom.house_genitive = *detail::value_of<std::string>(fields, "house_genitive");
    founder.custom.motto = *detail::value_of<std::string>(fields, "motto");
    founder.custom.look = static_cast<std::uint8_t>(detail::int_of(fields, "look"));
    founder.custom.coat = static_cast<std::uint8_t>(detail::int_of(fields, "coat"));
    founder.name = detail::value_of<data::RefValue>(fields, "name")->id;
    founder.father = detail::value_of<data::RefValue>(fields, "father")->id;
    founder.province = detail::value_of<data::RefValue>(fields, "province")->id;
    founder.family = *detail::value_of<bool>(fields, "family") ? 1 : 0;
    founder.faith = static_cast<std::uint8_t>(detail::value_of<data::EnumValue>(fields, "faith")->index + 1);
    return FounderResult::ok(std::move(founder));
}

}  // namespace pat::content
