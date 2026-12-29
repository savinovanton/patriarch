#include "pat/core/log.hpp"
#include "pat/data/content_loader.hpp"
#include "pat/data/content_schemas.hpp"
#include "pat/data/content_source.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "army_fixture.hpp"
#include "court_fixture.hpp"
#include "lint.hpp"

// contentlint (E4-T08, docs/dev/contentlint.md): the library API with in-memory corpora, the command
// line front end on the corpora in tests/data/contentlint and on the real data/, garbage input.

namespace {

using pat::contentlint::Finding;
using pat::contentlint::Format;
using pat::contentlint::Options;
using pat::contentlint::Report;
using pat::contentlint::Severity;
using pat::data::MemorySource;

struct CliRun {
    int code = -1;
    std::string out;
    std::string err;
};

CliRun run(std::vector<std::string> args) {
    std::vector<std::string_view> views(args.begin(), args.end());
    std::ostringstream out;
    std::ostringstream err;
    CliRun result;
    result.code = pat::contentlint::run_cli(views, out, err);
    result.out = out.str();
    result.err = err.str();
    return result;
}

std::string corpus(const std::string& name) {
    return std::string(PATRIARCH_TEST_DATA_DIR) + "/contentlint/" + name;
}

bool has_code(const Report& report, std::string_view code) {
    return std::ranges::any_of(report.findings, [&](const Finding& f) { return f.code == code; });
}

std::size_t count_code(const Report& report, std::string_view code) {
    return static_cast<std::size_t>(
        std::ranges::count_if(report.findings, [&](const Finding& f) { return f.code == code; }));
}

Report lint_memory(const MemorySource& root, const Options& options, const MemorySource* scan = nullptr) {
    const pat::data::ContentSource* roots[] = {&root};
    if (scan != nullptr) {
        const pat::data::ContentSource* scans[] = {scan};
        return pat::contentlint::lint(roots, scans, options);
    }
    return pat::contentlint::lint(roots, {}, options);
}

/// A string literal with embedded NUL bytes, taken whole.
template <std::size_t N>
std::string raw(const char (&text)[N]) {
    return std::string(text, N - 1);
}

Options plain_options() {
    Options options;
    options.run_rules = false;
    options.check_unused = false;
    return options;
}

MemorySource event_source(std::string events, std::string texts = {}) {
    MemorySource source("events");
    source.add("events/test.pd", "format_version = 1\n" + events);
    if (!texts.empty())
        source.add("loc/ru/test.pd", "format_version = 1\n" + texts);
    return source;
}

std::string hidden_event(std::string_view id, std::string_view body) {
    return "event \"" + std::string(id) +
           "\" { scope = character type = hidden category = general review = reviewed " + std::string(body) +
           " }\n";
}

std::string modal_event(std::string_view fields, std::string_view options) {
    return "event \"test.modal\" { scope = character type = personal category = general "
           "review = reviewed on = monthly_pulse " +
           std::string(fields) + " " + std::string(options) + " }\n";
}

constexpr std::string_view kEventTexts = R"(
evt.test.modal.title = "An event"
evt.test.modal.desc = "The event description."
evt.test.modal.opt.a = "Choose A"
evt.test.modal.opt.b = "Choose B"
evt.test.modal.opt.c = "Choose C"
evt.test.modal.opt.d = "Choose D"
)";

}  // namespace

TEST_CASE("contentlint: events compile against the standard catalog with positioned errors") {
    for (const auto& [body, code] : std::vector<std::pair<std::string, std::string>>{
             {"immediate { add_trait = missing_trait }", "EV104"},
             {"immediate { trigger_event = missing_event }", "EV104"},
             {"trigger { has_office = missing_office }", "EV104"},
             {"trigger { unknown_condition = yes }", "EV101"},
             {"immediate { change_honor = 1 }", "EV102"}}) {
        INFO(body);
        const auto report = lint_memory(
            event_source(hidden_event("test.error", "on = monthly_pulse " + body)), plain_options());
        CHECK(has_code(report, code));
        for (const auto& finding : report.findings) {
            CHECK(finding.file == "events/events/test.pd");
            CHECK(finding.line > 0);
            CHECK(finding.column > 0);
        }
    }
}

TEST_CASE("contentlint: office conditions accept registered types and boolean forms") {
    auto source = pat::court_fixture::shipped_source();
    source.add("events/test.pd",
               "format_version = 1\n" +
                   hidden_event("test.office", "on = monthly_pulse trigger { has_office = governor }") +
                   hidden_event("test.no_office", "on = monthly_pulse trigger { has_office = no }") +
                   hidden_event("test.any_office", "on = monthly_pulse trigger { has_office = yes }"));
    const auto report = lint_memory(source, plain_options());
    CHECK_FALSE(has_code(report, "EV104"));
    CHECK_FALSE(has_code(report, "EV103"));
}

TEST_CASE("contentlint: events require localization and an M1 image category") {
    auto source = event_source(modal_event("image = missing_pool", "option \"a\" { neutral = yes }"));
    const auto report = lint_memory(source, plain_options());
    CHECK(has_code(report, "EV104"));
    CHECK(has_code(report, "EV111"));
}

TEST_CASE("contentlint: house conflict producers supply their typed scopes") {
    const auto source = event_source(
        hidden_event("test.level",
                     "on = on_feud_level_changed.holder "
                     "trigger { feud_level = { target = scope:target value = 2 } }") +
        hidden_event("test.settled", "on = on_reconciled.b trigger { in_truce = scope:mediator }") +
        R"(event "test.peace" {
            scope = dynasty type = hidden category = general review = reviewed
            on = on_reconciled.house
            trigger {
                scope.a = { in_truce = scope:b }
                scope.b = { same_dynasty = root }
                scope.mediator = { is_alive = yes }
            }
        }
        event "test.crossed" {
            scope = dynasty type = hidden category = general review = reviewed
            on = on_house_conflict_threshold.dynasty
            trigger { house_conflicts >= 1 }
        })");
    const auto report = lint_memory(source, plain_options());
    for (const auto& finding : report.findings) {
        INFO(finding.code << " " << finding.message);
        CHECK(finding.severity != Severity::Error);
    }
    CHECK(count_code(report, "EL201") == 0);
}

TEST_CASE("contentlint: AI hooks bind the house and head and reject unknown goals") {
    const auto source = event_source(R"(
        event "test.new_goal" {
            scope = dynasty type = hidden category = general review = reviewed
            on = on_ai_goal_changed.dynasty
            trigger { is_ai_agent = yes has_ai_goal = gain_office }
            immediate { add_ai_goal_bias = { goal = gain_office value = 200 days = 180 } }
        }
        event "test.new_tier" {
            scope = dynasty type = hidden category = general review = reviewed
            on = on_ai_tier_changed.dynasty
            trigger { ai_tier = 1 }
        }
        event "test.new_archetype" {
            scope = dynasty type = hidden category = general review = reviewed
            on = on_ai_archetype_changed.dynasty
            trigger { scope.head = { is_alive = yes } has_ai_archetype = steward }
        })");
    const auto report = lint_memory(source, plain_options());
    for (const auto& finding : report.findings) {
        INFO(finding.code << " " << finding.message);
        CHECK(finding.severity != Severity::Error);
    }
    CHECK(count_code(report, "EL201") == 0);
    const auto bad = lint_memory(event_source(R"(
        event "test.bad_goal" {
            scope = dynasty type = hidden category = general review = reviewed
            on = on_ai_goal_changed.dynasty
            trigger { has_ai_goal = invented_goal }
        })"),
                                 plain_options());
    CHECK(std::ranges::any_of(bad.findings, [](const Finding& f) { return f.severity == Severity::Error; }));
}

TEST_CASE("contentlint: events need a producer reachable from an on-action") {
    const auto source = event_source(
        hidden_event("test.root", "on = monthly_pulse immediate { trigger_event = test.child }") +
        hidden_event("test.child", "on = on_widowed") + hidden_event("test.dead", "") +
        hidden_event("test.dormant", "on = on_widowed") +
        hidden_event("test.isolated_a", "immediate { trigger_event = test.isolated_b }") +
        hidden_event("test.isolated_b", "immediate { trigger_event = test.isolated_a }"));
    const auto report = lint_memory(source, plain_options());
    CHECK(count_code(report, "EL201") == 4);
    CHECK(std::ranges::any_of(report.findings, [](const Finding& f) {
        return f.code == "EL201" && f.message.find("test.dormant") != std::string::npos;
    }));
    CHECK(count_code(report, "EL203") == 2);
}

TEST_CASE("contentlint: events detect immediate and closed delayed cycles") {
    SUBCASE("an immediate self-loop is rejected even with once") {
        const auto source = event_source(hidden_event("test.loop",
                                                      "on = monthly_pulse once = scope "
                                                      "immediate { trigger_event = test.loop }"));
        CHECK(has_code(lint_memory(source, plain_options()), "EL203"));
    }
    SUBCASE("a fractional day truncates to an immediate start") {
        const auto source = event_source(hidden_event(
            "test.loop",
            "on = monthly_pulse once = scope immediate { trigger_event = { id = test.loop days = 0.5 } }"));
        CHECK(has_code(lint_memory(source, plain_options()), "EL203"));
    }
    SUBCASE("delayed strongly connected component without an exit") {
        const auto source = event_source(
            hidden_event("test.a",
                         "on = monthly_pulse immediate { trigger_event = { id = test.b days = 1 } }") +
            hidden_event("test.b", "immediate { trigger_event = { id = test.a days = 1 } }"));
        CHECK(count_code(lint_memory(source, plain_options()), "EL203") == 2);
    }
    SUBCASE("an additional terminating target does not stop a mandatory delayed loop") {
        const auto source = event_source(
            hidden_event("test.a",
                         "on = monthly_pulse immediate { trigger_event = { id = test.a days = 1 } "
                         "trigger_event = test.end }") +
            hidden_event("test.end", ""));
        CHECK(count_code(lint_memory(source, plain_options()), "EL203") == 1);
    }
    SUBCASE("a choice can end a delayed loop through another event") {
        const auto source = event_source(modal_event("", R"(
            option "a" { effect { trigger_event = { id = test.modal days = 1 } } }
            option "b" { effect { trigger_event = test.end } }
        )") + hidden_event("test.end", ""),
                                         std::string(kEventTexts));
        CHECK(lint_memory(source, plain_options()).exit_code() == 0);
    }
    SUBCASE("documented cooldown and consumed flag authoring exits") {
        for (const auto body :
             {"cooldown = { days = 3 } immediate { trigger_event = { id = test.a days = 1 } }",
              "trigger { has_flag = active } immediate { remove_flag = active "
              "trigger_event = { id = test.a days = 1 } }",
              "trigger { not = { has_flag = finished } } immediate { set_flag = finished "
              "trigger_event = { id = test.a days = 1 } }"}) {
            const auto source =
                event_source(hidden_event("test.a", std::string("on = monthly_pulse ") + body));
            CHECK(lint_memory(source, plain_options()).exit_code() == 0);
        }
    }
}

TEST_CASE("contentlint: events enforce modal choices and explicit neutral options") {
    SUBCASE("one choice requires single_option") {
        CHECK(has_code(lint_memory(event_source(modal_event("", "option \"a\" { neutral = yes }"),
                                                std::string(kEventTexts)),
                                   plain_options()),
                       "EL204"));
        CHECK(lint_memory(event_source(modal_event("single_option = yes", "option \"a\" { neutral = yes }"),
                                       std::string(kEventTexts)),
                          plain_options())
                  .exit_code() == 0);
    }
    SUBCASE("four modal choices violate owner decision 498") {
        const auto report = lint_memory(event_source(modal_event("", R"(
            option "a" { neutral = yes } option "b" { neutral = yes }
            option "c" { neutral = yes } option "d" { neutral = yes }
        )"),
                                                     std::string(kEventTexts)),
                                        plain_options());
        CHECK(has_code(report, "EL206"));
    }
    SUBCASE("empty compiled effect is not a consequence") {
        auto source = event_source(modal_event("", R"(
            option "a" { effect { } } option "b" { neutral = yes }
        )"),
                                   std::string(kEventTexts));
        const auto report = lint_memory(source, plain_options());
        CHECK(count_code(report, "EL205") == 1);
        CHECK(report.exit_code() == 0);
        auto strict = plain_options();
        strict.strict = true;
        CHECK(lint_memory(source, strict).exit_code() == 1);
    }
}

TEST_CASE("contentlint: AI options warn only for provably zero chances") {
    const auto lint = [](std::string fields, std::string chances) {
        return lint_memory(event_source(modal_event(fields, chances), std::string(kEventTexts)),
                           plain_options());
    };
    const std::string zeros = R"(
        option "a" { neutral = yes ai_chance = 0 }
        option "b" { neutral = yes ai_chance = { base = 5 subtract = 5 } }
    )";
    const auto report = lint("", zeros);
    CHECK(count_code(report, "EL225") == 1);
    CHECK(report.exit_code() == 0);
    for (const auto& finding : report.findings)
        if (finding.code == "EL225") {
            CHECK(finding.severity == Severity::Warning);
            CHECK(finding.file == "events/events/test.pd");
            CHECK(finding.line > 0);
            CHECK(finding.column > 0);
        }
    for (const auto& chance :
         {"", "ai_chance = 10", "ai_chance = { base = 0 if = { limit = { is_alive = yes } add = 10 } }"}) {
        INFO(chance);
        CHECK_FALSE(has_code(lint("",
                                  std::string(R"(option "a" { neutral = yes ai_chance = 0 }
            option "b" { neutral = yes )") +
                                      chance + " }"),
                             "EL225"));
    }
    for (const auto& trigger : {"trigger { is_player_controlled = yes }",
                                "trigger { not = { is_player_controlled = no } }",
                                "trigger { root.is_player_controlled = yes }"}) {
        INFO(trigger);
        const auto player = lint(trigger, zeros);
        CHECK(player.exit_code() == 0);
        CHECK_FALSE(has_code(player, "EL225"));
    }
    CHECK(has_code(lint("trigger { is_player_controlled = no }", zeros), "EL225"));
    const auto hidden =
        lint_memory(event_source(hidden_event("test.hidden", "on = monthly_pulse")), plain_options());
    CHECK(hidden.exit_code() == 0);
    CHECK_FALSE(has_code(hidden, "EL225"));
    CHECK_FALSE(has_code(lint("display = silent", ""), "EL225"));
    auto strict = plain_options();
    strict.strict = true;
    CHECK(lint_memory(event_source(modal_event("", zeros), std::string(kEventTexts)), strict).exit_code() ==
          1);
}

TEST_CASE("contentlint: historical succession and execution require editorial review") {
    const auto source = event_source(
        hidden_event("test.crisis",
                     "on = monthly_pulse immediate { transfer_throne = root die = { cause = execution } }"));
    const auto report = lint_memory(source, plain_options());
    CHECK(count_code(report, "EL223") == 1);
    CHECK(count_code(report, "EL224") == 1);
}

TEST_CASE("contentlint: uprising and front effects require historical anchors") {
    const auto source = event_source(R"(
        event "test.uprising" {
            scope = province type = hidden category = general review = reviewed on = on_province_owner_changed
            immediate { spawn_insurgents = { size = 800 capture_fortress = yes } }
        }
        event "test.front" {
            scope = realm type = hidden category = general review = reviewed on = on_game_start
            immediate { set_front_state = war }
        }
        event "test.anchor" {
            scope = province type = hidden category = general review = reviewed on = on_province_owner_changed
            window = { from = 1703.01.01 to = 1710.12.31 anchor = yes }
            once = global
            immediate { spawn_insurgents = { size = 800 capture_fortress = yes } }
        }
    )");
    const auto report = lint_memory(source, plain_options());
    CHECK(count_code(report, "EL226") == 2);
}

TEST_CASE("contentlint: events reuse domain spans and check duplicate keys and empty texts") {
    auto source = event_source(hidden_event("test.balance",
                                            "on = monthly_pulse immediate { "
                                            "dynasty { change_honor = 12000 change_unity = -100.01 } "
                                            "change_opinion = { target = root value = 201 } }"));
    const auto report = lint_memory(source, plain_options());
    CHECK(count_code(report, "EL207") == 3);

    source = event_source(modal_event("title = \"shared.title\"", R"(
        option "a" { neutral = yes } option "b" { neutral = yes }
    )") + R"(event "test.other" {
        scope = character type = imperial category = general review = reviewed
        on = monthly_pulse title = "shared.title" desc = "shared.empty"
    })",
                          std::string(kEventTexts) + "shared.title = \"Shared\"\nshared.empty = \"   \"\n");
    const auto texts = lint_memory(source, plain_options());
    CHECK(has_code(texts, "EL208"));
    CHECK(has_code(texts, "EL209"));
}

TEST_CASE("contentlint: events count implicit localization keys as used") {
    auto options = plain_options();
    options.check_unused = true;
    options.strict = true;
    const auto source =
        event_source(modal_event("single_option = yes", "option \"a\" { neutral = yes }"),
                     "evt.test.modal.title = \"Title\"\nevt.test.modal.desc = \"Description\"\n"
                     "evt.test.modal.opt.a = \"Continue\"\n");
    CHECK(lint_memory(source, options).exit_code() == 0);
}

TEST_CASE("contentlint: event texts use fallback parameters and locate bad option texts") {
    SUBCASE("a parameterized fallback is not formatted and a blank fallback is an error") {
        auto options = plain_options();
        options.fallback = {"en"};
        auto source = event_source(modal_event("title = \"fallback.title\"", R"(
            option "a" { neutral = yes }
            option "b" {
                text = "fallback.empty"
                neutral = yes
            }
        )"),
                                   std::string(kEventTexts));
        source.add("loc/en/test.pd",
                   "format_version = 1\nfallback.title = \"{name}\"\nfallback.empty = \"   \"\n");
        pat::core::ScopedLogCapture capture;
        const auto report = lint_memory(source, options);
        CHECK_FALSE(has_code(report, "EV111"));
        CHECK_FALSE(capture.sink().contains("localisation message 'fallback.title' got a missing"));
        CHECK(count_code(report, "EL209") == 1);
        const auto empty_text = std::ranges::find_if(report.findings, [](const Finding& f) {
            return f.code == "EL209" && f.message.find("fallback.empty") != std::string::npos;
        });
        REQUIRE(empty_text != report.findings.end());
        CHECK(empty_text->line == 5);
        CHECK(empty_text->column == 17);
    }
    SUBCASE("an explicitly empty option key is diagnosed by the compiler") {
        const auto source =
            event_source(modal_event("single_option = yes", "option \"a\" { text = \"\" neutral = yes }"),
                         std::string(kEventTexts));
        CHECK(count_code(lint_memory(source, plain_options()), "EV111") == 1);
    }
}

TEST_CASE("contentlint: events draft is a warning normally and an error in release") {
    const auto source = event_source("event \"test.draft\" { scope = character type = hidden "
                                     "category = general on = monthly_pulse }");
    auto options = plain_options();
    const auto normal = lint_memory(source, options);
    CHECK(normal.exit_code() == 0);
    CHECK(count_code(normal, "EL211") == 1);
    options.release = true;
    CHECK(lint_memory(source, options).exit_code() == 1);
    CHECK(
        lint_memory(event_source(hidden_event("test.reviewed", "on = monthly_pulse")), options).exit_code() ==
        0);
}

TEST_CASE("contentlint: event invalid corpora fail with positioned diagnostics") {
    for (const auto& [name, code] :
         std::vector<std::pair<std::string, std::string>>{{"events_unreachable", "EL201"},
                                                          {"events_cycle", "EL203"},
                                                          {"events_options", "EL204"},
                                                          {"events_refs", "EV104"},
                                                          {"events_version", "PD021"}}) {
        INFO(name);
        const auto result = run({"--root", corpus("bad/" + name), "--no-rules", "--no-unused"});
        CHECK(result.code == 1);
        CHECK(result.out.find(code) != std::string::npos);
        CHECK(result.out.find("events.pd:") != std::string::npos);
    }
    const auto normal = run({"--root", corpus("bad/events_draft"), "--no-rules", "--no-unused"});
    CHECK(normal.code == 0);
    const auto release =
        run({"--root", corpus("bad/events_draft"), "--no-rules", "--no-unused", "--release"});
    CHECK(release.code == 1);
    CHECK(release.out.find("EL211") != std::string::npos);
    CHECK(run({"--release=yes"}).code == 2);
}

TEST_CASE("contentlint: the good corpus is clean even with --strict") {
    const CliRun r = run({"--root", corpus("good"), "--no-rules", "--strict"});
    CHECK(r.code == 0);
    CHECK(r.out.find("0 error(s), 0 warning(s)") != std::string::npos);
    CHECK(r.out.find("coverage: en") != std::string::npos);
    CHECK(r.err.empty());
}

TEST_CASE("contentlint: influence rules report invalid assembled balance") {
    auto root = pat::court_fixture::shipped_source();
    const std::string path = "balance/influence.pd";
    auto balance = pat::court_fixture::shipped_text(path);
    pat::court_fixture::replace_once(balance, "bedchamberman = 0.4", "unknown_office = 0.4");
    const auto pos = pat::court_fixture::position_after(balance, "office = {", "unknown_office");
    root.add(path, std::move(balance));
    Options options = plain_options();
    options.run_rules = true;
    const auto report = lint_memory(root, options);
    const auto file = root.name() + "/" + path;
    CHECK(std::ranges::any_of(report.findings, [&](const Finding& finding) {
        return finding.code == "PD115" && finding.file == file && finding.line == pos.line &&
               finding.column == pos.column &&
               finding.message == "unknown office 'unknown_office' in income.office";
    }));
}

TEST_CASE("contentlint: relations rules report invalid assembled balance") {
    auto root = pat::court_fixture::shipped_source();
    const std::string path = "balance/relations.pd";
    auto balance = pat::court_fixture::shipped_text(path);
    pat::court_fixture::replace_once(balance, "mediate_min = 3", "mediate_min = 21");
    const auto pos = pat::court_fixture::position_after(balance, "mediation = {", "mediate_min");
    root.add(path, std::move(balance));
    Options options = plain_options();
    options.run_rules = true;
    const auto report = lint_memory(root, options);
    const auto file = root.name() + "/" + path;
    CHECK(std::ranges::any_of(report.findings, [&](const Finding& finding) {
        return finding.code == "PD115" && finding.file == file && finding.line == pos.line &&
               finding.column == pos.column &&
               finding.message == "minimum mediation delta must not exceed maximum";
    }));
}

TEST_CASE("contentlint: no key of the real data/ is unreferenced, and --ignore-unused is not needed") {
    const CliRun lenient = run({"--root", PATRIARCH_DATA_DIR});
    CHECK(lenient.code == 0);
    CHECK(lenient.out.find("CL004") == std::string::npos);
}

TEST_CASE("contentlint: city landmarks reject unknown parts and degenerate enclosures") {
    MemorySource root("landmarks");
    const std::string path = "ui/map/landmarks.pd";
    root.add(path, R"(
format_version = 1
city_landmark "test" {
    note = "test"
    part { kind = modern_tower x = 0 y = 0 }
}
)");
    auto options = plain_options();
    CHECK(has_code(lint_memory(root, options), "PD106"));
    const auto schemas = pat::data::content_schemas();
    const auto ordinary = pat::data::load_content(root, schemas);
    REQUIRE(ordinary.ok());
    const MemorySource empty;
    CHECK(ordinary.registry.content_hash() ==
          pat::data::load_content(empty, schemas).registry.content_hash());

    root.add(path, R"(
format_version = 1
city_landmark "test" {
    note = "test"
    enclosure {
        wall = stone
        corner { x = 0 y = 0 }
        corner { x = 1 y = 0 }
        corner { x = 2 y = 0 }
    }
}
)");
    // Geometry is local to this file, so even --no-rules must reject it.
    options.run_rules = false;
    const auto report = lint_memory(root, options);
    CHECK(std::ranges::any_of(report.findings, [&](const Finding& finding) {
        return finding.code == "PD115" && finding.file == "landmarks/" + path &&
               finding.message.starts_with("enclosure needs");
    }));
}

TEST_CASE("contentlint: city landmark seat keys use the historical GeoJSON") {
    MemorySource root("landmarks");
    const std::string seats_path = "history/1703/seats.geojson";
    root.add("ui/map/landmarks.pd", R"(
format_version = 1
city_landmark "ru-test" {
    note = "test"
    part { kind = cathedral x = 0 y = 0 }
}
)");
    root.add(seats_path, R"({"features": [{
        "geometry": {"type": "Point", "coordinates": [37.6, 55.8]},
        "properties": {"key": "ru-test", "kind": "town"}
    }]})");
    auto options = plain_options();
    options.run_rules = true;
    // The tiny corpus omits unrelated rule sets, which can also report PD115.
    const auto check_landmark_files = [&] {
        const auto report = lint_memory(root, options);
        for (const auto& finding : report.findings) {
            INFO(finding.message);
            CHECK_FALSE(finding.file == "landmarks/ui/map/landmarks.pd");
            CHECK_FALSE(finding.file == "landmarks/" + seats_path);
        }
    };
    check_landmark_files();

    root.add(seats_path, R"({"features": []})");
    const auto report = lint_memory(root, options);
    CHECK(std::ranges::any_of(report.findings, [&](const Finding& finding) {
        return finding.code == "PD115" && finding.file == "landmarks/ui/map/landmarks.pd" &&
               finding.message.ends_with(seats_path);
    }));
    options.run_rules = false;
    check_landmark_files();
}

TEST_CASE("contentlint: broken schema file reports every problem with position") {
    const CliRun r = run({"--root", corpus("bad/schema"), "--no-rules"});
    CHECK(r.code == 1);
    INFO(r.out);
    CHECK(r.out.find("traits.pd:11:5: error[PD101]") != std::string::npos);  // skils
    CHECK(r.out.find("did you mean 'skills'") != std::string::npos);
    CHECK(r.out.find("traits.pd:9:12: error[PD104]") != std::string::npos);   // slot = 0
    CHECK(r.out.find("traits.pd:15:16: error[PD103]") != std::string::npos);  // name_key = 5
    CHECK(r.out.find("traits.pd:21:1: error[PD102]") != std::string::npos);   // missing name_key
    CHECK(r.out.find("traits.pd:27:11: error[PD014]") != std::string::npos);  // unterminated object
    CHECK(r.out.find("/bad/schema/traits.pd:") != std::string::npos);
}

TEST_CASE("contentlint: unresolved reference is PD111 with a hint") {
    const CliRun r = run({"--root", corpus("bad/reference"), "--no-rules"});
    CHECK(r.code == 1);
    CHECK(r.out.find("traits.pd:17:16: error[PD111]") != std::string::npos);
    CHECK(r.out.find("did you mean 'honest'") != std::string::npos);
}

TEST_CASE("contentlint: schema-valid trait errors are reported by the rule validator") {
    const CliRun r = run({"--root", corpus("bad/rules")});
    INFO(r.out);
    CHECK(r.code == 1);
    CHECK(r.out.find("traits.pd:8:5: error[PD115]: a trait cannot be its own opposite") != std::string::npos);
}

TEST_CASE("contentlint: duplicate localisation key is LC003 at the second definition") {
    const CliRun r = run({"--root", corpus("bad/loc_duplicate"), "--no-rules"});
    CHECK(r.code == 1);
    CHECK(r.out.find("loc/ru/ui.pd:5:1: error[LC003]") != std::string::npos);
}

TEST_CASE("contentlint: bad plural forms and message syntax are reported") {
    const CliRun r = run({"--root", corpus("bad/loc_plural"), "--no-rules"});
    CHECK(r.code == 1);
    INFO(r.out);
    CHECK(r.out.find("error[LC015]") != std::string::npos);  // two forms for Russian
    CHECK(r.out.find("error[LC014]") != std::string::npos);  // missing ')'
    CHECK(r.out.find("error[LC010]") != std::string::npos);  // stray '}'
}

TEST_CASE("contentlint: --format github writes workflow annotations") {
    const CliRun r = run({"--root", corpus("bad/reference"), "--no-rules", "--format", "github"});
    CHECK(r.code == 1);
    CHECK(r.out.find("::error file=") != std::string::npos);
    CHECK(r.out.find(",line=17,col=16,title=PD111::") != std::string::npos);
    CHECK(r.out.find("contentlint: ") != std::string::npos);

    Finding f;
    f.severity = Severity::Warning;
    f.file = "data/a,b:c.pd";
    f.line = 3;
    f.column = 4;
    f.code = "CL001";
    f.message = "100% bad\nsecond line";
    CHECK(f.format_github() ==
          "::warning file=data/a%2Cb%3Ac.pd,line=3,col=4,title=CL001::100%25 bad%0Asecond line");
    CHECK(f.format_text() == "data/a,b:c.pd:3:4: warning[CL001]: 100% bad\nsecond line");
    f.file.clear();
    f.line = 0;
    CHECK(f.format_text() == "warning[CL001]: 100% bad\nsecond line");
    CHECK(f.format_github().starts_with("::warning title=CL001::"));
}

TEST_CASE("contentlint: output is deterministic and sorted") {
    const CliRun a = run({"--root", corpus("bad/schema"), "--no-rules"});
    const CliRun b = run({"--root", corpus("bad/schema"), "--no-rules"});
    CHECK(a.out == b.out);

    MemorySource root("m");
    root.add("z.pd", R"(format_version = 1
trait "z" {
    name_key = 1
    desc_key = "trait.z.desc"
    slot = 1
    category = personality
}
)");
    root.add("a.pd", R"(format_version = 1
trait "a" {
    name_key = 1
    desc_key = "trait.a.desc"
    slot = 2
    category = personality
}
)");
    const Report report = lint_memory(root, plain_options());
    REQUIRE(report.findings.size() == 2);
    CHECK(report.findings[0].file == "m/a.pd");
    CHECK(report.findings[1].file == "m/z.pd");
}

TEST_CASE("contentlint: usage and I/O problems exit with 2") {
    CHECK(run({"--bogus"}).code == 2);
    CHECK(run({"stray"}).code == 2);
    CHECK(run({"--root"}).code == 2);
    CHECK(run({"--format", "xml"}).code == 2);
    CHECK(run({"--lang", "Ru"}).code == 2);
    CHECK(run({"--fallback", "en,"}).code == 2);
    CHECK(run({"--strict=yes"}).code == 2);
    CHECK(run({"--root", corpus("does/not/exist")}).code == 2);
    CHECK(run({"--root", corpus("good"), "--used-keys", corpus("no-such-list.txt")}).code == 2);
    CHECK(run({"--root", corpus("good"), "--scan", corpus("no-such-dir")}).code == 2);
    const CliRun bad = run({"--bogus"});
    CHECK(bad.err.find("unknown option '--bogus'") != std::string::npos);
    CHECK(bad.err.find("usage: contentlint") != std::string::npos);

    const CliRun help = run({"--help"});
    CHECK(help.code == 0);
    CHECK(help.out.find("exit codes") != std::string::npos);
}

TEST_CASE("contentlint: option values may be written with '='") {
    const CliRun r =
        run({"--root=" + corpus("good"), "--no-rules", "--strict", "--format=text", "--fallback=en,ru"});
    CHECK(r.code == 0);
}

TEST_CASE("contentlint: garbage input is reported, never a crash") {
    MemorySource root("garbage");
    root.add("empty.pd", "");
    root.add("bom_only.pd", "\xEF\xBB\xBF");
    root.add("truncated.pd", "format_version = 1\ntrait \"a\" {\n    name_key = \"tra");
    root.add("nul.pd", raw("format_version = 1\ntrait \"a\" { name_key = \"x\0y\" slot = 1 }\n"));
    root.add("bytes.pd", raw("\xFF\xFE\x00\x01\x80\x80 trait { = = }}} \xC3"));
    root.add("deep.pd",
             "format_version = 1\ntrait \"a\" " + std::string(20000, '{') + std::string(20000, '}'));
    root.add(
        "big_number.pd",
        "format_version = 1\ntrait \"a\" { name_key = \"k\" slot = 99999999999999999999999999999999 }\n");
    root.add("long_line.pd",
             "format_version = 1\n# " + std::string(1 << 20, 'x') + "\ntrait \"q\" { slot = }\n");
    root.add("future.pd", "format_version = 99\n");
    root.add("loc/ru/empty.pd", "");
    root.add("loc/ru/junk.pd", raw("format_version = 1\nui.x = \"{\xFF\x00}\"\n\x01\x02 = = =\n"));
    root.add("loc/ru/deep.pd", "format_version = 1\nui.y = \"" + std::string(100000, '{') + "\"\n");
    root.add("loc/xx/unknown.pd", "format_version = 1\nui.z = \"x\"\n");
    root.add("loc/stray.pd", "format_version = 1\n");
    root.add_unreadable("locked.pd");

    Options options;  // defaults: rules and unused-key check on
    options.strict = true;
    const Report report = lint_memory(root, options);
    CHECK(report.exit_code() == 1);
    CHECK(report.errors > 5);
    CHECK(has_code(report, "PD113"));  // unreadable file
    CHECK(has_code(report, "PD021"));  // future format version
    CHECK(has_code(report, "LC001"));
    CHECK(has_code(report, "LC002"));
    CHECK(std::ranges::any_of(
        report.notes, [](const std::string& n) { return n.find("not checked") != std::string::npos; }));
    std::ostringstream text;
    pat::contentlint::render(report, Format::Text, text);
    CHECK(!text.str().empty());
}

TEST_CASE("contentlint: coverage, extra keys, parameter mismatch and missing tables") {
    MemorySource root("m");
    root.add("loc/ru/ui.pd",
             "format_version = 1\n"
             "ui.a = \"один\"\n"
             "ui.b = \"{n} {n:plural(год|года|лет)}\"\n"
             "ui.c = \"три\"\n");
    root.add("loc/en/ui.pd",
             "format_version = 1\n"
             "ui.a = \"one\"\n"
             "ui.b = \"{m} {m:plural(year|years)}\"\n"
             "ui.extra = \"extra\"\n");

    Options options = plain_options();
    options.fallback = {"en", "de"};
    Report report = lint_memory(root, options);
    CHECK(report.exit_code() == 0);  // only warnings
    CHECK(report.errors == 0);
    CHECK(count_code(report, "CL001") == 1);  // ui.c missing in en
    CHECK(count_code(report, "CL002") == 1);  // ui.extra
    CHECK(count_code(report, "CL003") == 1);  // ui.b parameters n vs m
    CHECK(count_code(report, "CL006") == 1);  // no 'de' tables
    REQUIRE(report.coverage.size() == 3);     // de, en, ru
    CHECK(report.coverage[0].language == "de");
    CHECK(!report.coverage[0].has_table);
    CHECK(report.coverage[1].language == "en");
    CHECK(report.coverage[1].missing == 1);
    CHECK(report.coverage[1].extra == 1);

    const auto missing =
        std::ranges::find_if(report.findings, [](const Finding& f) { return f.code == "CL001"; });
    REQUIRE(missing != report.findings.end());
    CHECK(missing->file == "m/loc/ru/ui.pd");  // located at the default-language definition
    CHECK(missing->line == 4);
    CHECK(missing->severity == Severity::Warning);

    options.strict = true;
    report = lint_memory(root, options);
    CHECK(report.exit_code() == 1);
    CHECK(report.warnings == 0);
    CHECK(report.errors == 4);
}

TEST_CASE("contentlint: a mod root without loc tables and without --fallback is silent") {
    MemorySource root("mod");
    root.add("traits.pd", R"(format_version = 1
trait "a" {
    name_key = "trait.a.name"
    desc_key = "trait.a.desc"
    slot = 1
    category = personality
}
)");
    const Report report = lint_memory(root, plain_options());
    CHECK(report.findings.empty());
    CHECK(report.exit_code() == 0);
}

TEST_CASE("contentlint: unused keys, prefixes, ignore list and explicit used keys") {
    MemorySource root("m");
    root.add("loc/ru/ui.pd",
             "format_version = 1\n"
             "ui.used = \"a\"\n"
             "ui.unused = \"b\"\n"
             "ui.month.may = \"c\"\n"
             "ui.month.june = \"d\"\n"
             "ui.listed = \"e\"\n"
             "dbg.hidden = \"f\"\n");
    root.add("traits.pd", "format_version = 1\n# a comment mentioning dbg.hidden.thing\n");
    MemorySource code("code");
    code.add("a.cpp", "auto s = loc.format(\"ui.used\"); auto m = std::string(\"ui.month.\") + name;\n");
    code.add("b.txt", "ui.unused is only in a file with an ignored extension\n");

    Options options = plain_options();
    options.check_unused = true;
    options.ignore_unused_prefixes = {"dbg."};
    options.used_keys.push_back({"ui.listed", "keys.txt", 1});
    options.used_keys.push_back({"ui.gone", "keys.txt", 2});
    const Report report = lint_memory(root, options, &code);

    CHECK(count_code(report, "CL004") == 1);
    const auto unused =
        std::ranges::find_if(report.findings, [](const Finding& f) { return f.code == "CL004"; });
    REQUIRE(unused != report.findings.end());
    CHECK(unused->message.find("ui.unused") != std::string::npos);
    CHECK(unused->file == "m/loc/ru/ui.pd");
    CHECK(unused->line == 3);

    CHECK(count_code(report, "CL005") == 1);
    const auto absent =
        std::ranges::find_if(report.findings, [](const Finding& f) { return f.code == "CL005"; });
    REQUIRE(absent != report.findings.end());
    CHECK(absent->severity == Severity::Error);
    CHECK(absent->file == "keys.txt");
    CHECK(absent->line == 2);
    CHECK(report.exit_code() == 1);
}

TEST_CASE("contentlint: batched files and sources preserve reference unions and ordered diagnostics") {
    MemorySource root("m");
    root.add("loc/ru/ui.pd",
             "format_version = 1\n"
             "ui.alpha = \"a\"\n"
             "ui.beta = \"b\"\n"
             "ui.month.january = \"c\"\n"
             "ui.unused.a = \"d\"\n"
             "ui.unused.z = \"e\"\n");
    root.add("notes.pd", "format_version = 1\n# ui.beta ui.beta\n");
    MemorySource first("first");
    first.add("z.cpp", "ui.alpha ui.month. ui.alpha\n");
    first.add("a.hpp", "ui.alpha ui.alpha\n");
    MemorySource last("last");
    last.add("late.rml", "ui.beta ui.month. ui.month.\n");
    last.add("ignored.txt", "ui.unused.a\n");
    last.add_unreadable("unreadable.cpp");
    MemorySource blocked("blocked");
    blocked.fail_listing("fixture denied");
    const pat::data::ContentSource* roots[] = {&root};
    const pat::data::ContentSource* sources[] = {&first, &last, &blocked};
    Options options = plain_options();
    options.check_unused = true;
    options.strict = true;
    const auto report = pat::contentlint::lint(roots, sources, options);

    MemorySource aggregate("aggregate");
    aggregate.add("all.cpp", "ui.alpha ui.beta ui.month.\n");
    const auto reference = lint_memory(root, options, &aggregate);
    REQUIRE(report.findings.size() == 2);
    REQUIRE(report.findings.size() == reference.findings.size());
    for (std::size_t i = 0; i < report.findings.size(); ++i)
        CHECK(report.findings[i].format_text() == reference.findings[i].format_text());
    CHECK(report.findings[0].code == "CL004");
    CHECK(report.findings[0].line == 5);
    CHECK(report.findings[0].message.find("ui.unused.a") != std::string::npos);
    CHECK(report.findings[1].line == 6);
    CHECK(report.findings[1].message.find("ui.unused.z") != std::string::npos);
    CHECK(report.errors == 2);
    CHECK(report.warnings == 0);
    CHECK(report.exit_code() == 1);
    CHECK(report.notes ==
          std::vector<std::string>{"could not scan 'blocked': fixture denied",
                                   "scanned 4 file(s) for references to 5 localisation key(s)"});
}

TEST_CASE("contentlint: --used-keys and --scan on the command line") {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "patriarch_contentlint_test";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir / "src", ec);
    {
        std::ofstream list(dir / "keys.txt", std::ios::binary);
        list << "# keys used by code\n\n  trait.greedy.desc  \r\ntrait.greedy.name\n";
    }
    {
        std::ofstream code(dir / "src" / "x.cpp", std::ios::binary);
        code << "const char* k = \"trait.generous.name\";\n";
    }
    // The good corpus references its keys from data; with --no-scan and an empty reference set the
    // roots are still scanned, so everything stays used.
    CHECK(
        run({"--root", corpus("good"), "--no-rules", "--strict", "--used-keys", (dir / "keys.txt").string()})
            .code == 0);
    CHECK(run({"--root",
               corpus("good"),
               "--no-rules",
               "--strict",
               "--no-scan",
               "--scan",
               (dir / "src").string()})
              .code == 0);

    {
        std::ofstream list(dir / "keys.txt", std::ios::binary | std::ios::trunc);
        list << "ui.never.defined\n";
    }
    const CliRun r =
        run({"--root", corpus("good"), "--no-rules", "--used-keys", (dir / "keys.txt").string()});
    CHECK(r.code == 1);
    CHECK(r.out.find("keys.txt:1:1: error[CL005]") != std::string::npos);
    fs::remove_all(dir, ec);
}

TEST_CASE("contentlint: scan_text_for_keys finds exact keys and run-time prefixes only") {
    const std::vector<std::string> known = {"ui.a.b", "ui.month.may", "ui.x"};
    pat::contentlint::KeyScan scan;
    pat::contentlint::scan_text_for_keys(
        "f(\"ui.a.b\"); g(ui.x); h(\"ui.month.\" + m); \"ui.\"; src/ui.hpp; x.ui.a.b.c; ui.x.; ...ui.x",
        known,
        scan);
    CHECK(scan.keys == std::vector<std::string>{"ui.a.b", "ui.x"});
    CHECK(scan.prefixes == std::vector<std::string>{"ui.month.", "ui.x."});

    pat::contentlint::scan_text_for_keys("ui.month.may ui.a.b ui.month.", known, scan);
    pat::contentlint::scan_text_for_keys("", known, scan);
    CHECK(scan.keys == std::vector<std::string>{"ui.a.b", "ui.month.may", "ui.x"});
    CHECK(scan.prefixes == std::vector<std::string>{"ui.month.", "ui.x."});

    pat::contentlint::KeyScan empty;
    pat::contentlint::scan_text_for_keys("", known, empty);
    pat::contentlint::scan_text_for_keys(std::string(5000, '.'), known, empty);
    pat::contentlint::scan_text_for_keys(std::string("\0\xFF.\0", 4), known, empty);
    CHECK(empty.keys.empty());
}

TEST_CASE("contentlint: valid files without required balance objects fail the rule builders") {
    MemorySource root("m");
    root.add("traits.pd", R"(format_version = 1
trait "a" {
    name_key = "trait.a.name"
    desc_key = "trait.a.desc"
    slot = 1
    category = personality
}
)");
    Options options;
    options.check_unused = false;
    const Report report = lint_memory(root, options);
    CHECK(has_code(report, "PD115"));
    CHECK(std::ranges::any_of(report.findings, [](const Finding& finding) {
        return finding.code == "PD115" && finding.message.find("marriage_rules") != std::string::npos;
    }));
    CHECK(std::ranges::any_of(report.findings, [](const Finding& finding) {
        return finding.code == "PD115" && finding.message.find("succession_rules") != std::string::npos;
    }));
    CHECK(report.exit_code() == 1);
    options.run_rules = false;
    CHECK(lint_memory(root, options).exit_code() == 0);
}

TEST_CASE("contentlint: a load error skips the rule builders with a note") {
    MemorySource root("m");
    root.add("x.pd", "format_version = 1\nnonsense \"a\" { }\n");
    Options options;
    options.check_unused = false;
    const Report report = lint_memory(root, options);
    CHECK(has_code(report, "PD108"));
    CHECK(!has_code(report, "PD115"));
    CHECK(std::ranges::any_of(
        report.notes, [](const std::string& n) { return n.find("not checked") != std::string::npos; }));
}

TEST_CASE("contentlint: a court balance number outside its corridor is PD115 at its key") {
    namespace fx = pat::court_fixture;
    std::string text = fx::shipped_text(fx::kBalance);
    fx::replace_once(text, "retire_age = 65", "retire_age = 5");
    auto source = fx::shipped_source();
    source.add(std::string(fx::kBalance), text);
    Options options;
    options.check_unused = false;
    const Report report = lint_memory(source, options);
    std::string dump;
    for (const auto& finding : report.findings) {
        dump += finding.format_text() + "; ";
    }
    for (const auto& note : report.notes) {
        dump += note + "; ";
    }
    INFO(dump);
    const auto court_finding = std::ranges::find_if(report.findings, [](const Finding& finding) {
        return finding.code == "PD115" && finding.file.ends_with("balance/court.pd");
    });
    REQUIRE(court_finding != report.findings.end());
    CHECK(court_finding->message.find("limits.retire_age") != std::string::npos);
    const auto position = fx::position_after(text, "limits", "retire_age");
    CHECK(court_finding->line == position.line);
    CHECK(court_finding->column == position.column);
    CHECK(report.exit_code() == 1);
}

TEST_CASE("contentlint: crisis weights that do not add up are PD115 at the first weight") {
    namespace fx = pat::court_fixture;
    auto source = fx::shipped_source();
    std::string text = fx::shipped_text("balance/crisis.pd");
    fx::replace_once(text, "weight_church = 80", "weight_church = 90");
    source.add("balance/crisis.pd", text);
    source.add("crisis/projects.pd", fx::shipped_text("crisis/projects.pd"));
    Options options;
    options.check_unused = false;
    const Report report = lint_memory(source, options);
    const auto crisis_finding = std::ranges::find_if(report.findings, [](const Finding& finding) {
        return finding.code == "PD115" && finding.file.ends_with("balance/crisis.pd");
    });
    REQUIRE(crisis_finding != report.findings.end());
    CHECK(crisis_finding->message.find("component weights") != std::string::npos);
    const auto position = fx::position_after(text, "components", "weight_fiscal");
    CHECK(crisis_finding->line == position.line);
    CHECK(crisis_finding->column == position.column);
    CHECK(report.exit_code() == 1);
}

TEST_CASE("contentlint: AI value errors retain the source position") {
    MemorySource source("AI lint");
    auto text = pat::court_fixture::shipped_text("balance/ai.pd");
    pat::court_fixture::replace_once(text, "quota_wu = 12000", "quota_wu = 0");
    source.add("balance/ai.pd", text);
    Options options;
    options.check_unused = false;
    const auto report = lint_memory(source, options);
    const auto found = std::ranges::find_if(report.findings, [](const Finding& finding) {
        return finding.file == "AI lint/balance/ai.pd" && finding.code == "PD115";
    });
    REQUIRE(found != report.findings.end());
    const auto expected = pat::court_fixture::position_after(text, "budget =", "quota_wu");
    CHECK(found->line == expected.line);
    CHECK(found->column == expected.column);
}

TEST_CASE("contentlint: army data errors retain the precise balance field position") {
    auto source = pat::army_fixture::shipped_source();
    auto text = pat::court_fixture::shipped_text(pat::army_fixture::kBalance);
    pat::court_fixture::replace_once(text, "speed_kmd = 12", "speed_kmd = 0");
    source.add(std::string(pat::army_fixture::kBalance), text);
    Options options;
    options.check_unused = false;
    const Report report = lint_memory(source, options);
    const auto found = std::ranges::find_if(report.findings, [](const Finding& finding) {
        return finding.code == "PD115" && finding.file.ends_with("balance/army.pd");
    });
    REQUIRE(found != report.findings.end());
    CHECK(found->message.find("branch.artillery.speed_kmd") != std::string::npos);
    const auto pos = pat::court_fixture::position_after(text, "branch \"artillery\"", "speed_kmd");
    CHECK(found->line == pos.line);
    CHECK(found->column == pos.column);
}

TEST_CASE("contentlint: event case forms are checked against authored name pools with source locations") {
    auto source = event_source(modal_event("single_option = yes", "option \"a\" { neutral = yes }"),
                               "evt.test.modal.title = \"{actor:case(dat)}\"\nevt.test.modal.desc = "
                               "\"Text\"\nevt.test.modal.opt.a = \"OK\"\nname.ivan = \"Иван\"\n");
    source.add("names/test.pd", R"(format_version = 1
given_name "ivan" { sex = male weight = 1 name_key = "name.ivan" patronymic_son_key = "name.son" patronymic_daughter_key = "name.daughter" }
)");
    const auto report = lint_memory(source, plain_options());
    CHECK(has_code(report, "LC023"));
    CHECK(std::ranges::any_of(report.findings, [](const auto& finding) {
        return finding.code == "LC023" && finding.file.ends_with("names/test.pd") && finding.line == 2 &&
               finding.message.find("name.ivan") != std::string::npos &&
               finding.message.find("dat") != std::string::npos;
    }));
}

TEST_CASE("contentlint: event entity parameters must bind to event scopes") {
    const auto source = event_source(modal_event("single_option = yes", "option \"a\" { neutral = yes }"),
                                     "evt.test.modal.title = \"{stranger:sex(он|она)}\"\nevt.test.modal.desc "
                                     "= \"Text\"\nevt.test.modal.opt.a = \"OK\"\n");
    const auto report = lint_memory(source, plain_options());
    CHECK(has_code(report, "LC024"));
    CHECK(std::ranges::any_of(report.findings, [](const auto& finding) {
        return finding.code == "LC024" && finding.file.ends_with("events/test.pd") &&
               finding.message.find("stranger") != std::string::npos;
    }));
}

TEST_CASE("contentlint: event reserved localization bindings keep their runtime scope kinds") {
    for (const std::string name : {"root", "actor", "speaker"}) {
        INFO(name);
        auto source =
            event_source("event \"test.modal\" { scope = province type = provincial category = general "
                         "review = reviewed on = monthly_pulse single_option = yes "
                         "immediate { administrator = { save_scope_as = " +
                             name + " } } option \"a\" { neutral = yes } }",
                         "evt.test.modal.title = \"{" + name +
                             ":case(dat)}\"\nevt.test.modal.desc = \"Text\"\nevt.test.modal.opt.a = \"OK\"\n"
                             "province.test = \"Тест\"\n");
        source.add("provinces/test.pd", R"(format_version = 1
province "test" { name_key = "province.test" kind = rural }
)");
        source.add("economy/test.pd", R"(format_version = 1
province_kind "rural" { owner_share_permille = 1000 }
)");
        const auto missing = lint_memory(source, plain_options());
        CHECK(std::ranges::any_of(missing.findings, [](const auto& finding) {
            return finding.code == "LC023" && finding.file.ends_with("provinces/test.pd") &&
                   finding.message.find("province.test") != std::string::npos &&
                   finding.message.find("dat") != std::string::npos;
        }));
        CHECK(std::ranges::any_of(missing.findings, [&](const auto& finding) {
            return finding.code == "LC025" && finding.severity == Severity::Warning &&
                   finding.file.ends_with("events/test.pd") && finding.line == 2 &&
                   finding.message.find("'" + name + "'") != std::string::npos;
        }));
        source.add("names/forms_ru.pd", R"(format_version = 1
name_form "ru.province.test" { gen = "Теста" dat = "Тесту" acc = "Тест" ins = "Тестом" prep = "Тесте" }
)");
        const auto complete = lint_memory(source, plain_options());
        CHECK_FALSE(has_code(complete, "LC023"));
        CHECK_FALSE(has_code(complete, "LC024"));
        CHECK(has_code(complete, "LC025"));
        CHECK(complete.exit_code() == 0);
    }
}

TEST_CASE("contentlint: portfolio missing text and invalid effects use existing diagnostics") {
    namespace fx = pat::court_fixture;
    auto source = fx::shipped_source();
    auto text = fx::shipped_text("court/portfolios.pd");
    fx::replace_once(text, "feeding_permille = 80", "feeding_permille = 1001");
    source.add("court/portfolios.pd", text);
    // Deliberately omit portfolio strings: the structural key check must catch even
    // keys which never appear in a source-code scan.
    source.add("loc/ru/test.pd", "format_version = 1\n unrelated = \"Есть\"\n");
    Options options;
    options.check_unused = false;
    const auto report = lint_memory(source, options);
    const auto finding = std::ranges::find_if(report.findings, [](const Finding& f) {
        return f.code == "PD115" && f.message.find("feeding_permille") != std::string::npos;
    });
    REQUIRE(finding != report.findings.end());
    const auto pos = fx::position_after(text, "course \"feeding\"", "feeding_permille");
    CHECK(finding->line == pos.line);
    CHECK(finding->column == pos.column);
    CHECK(std::ranges::any_of(report.findings, [](const Finding& f) {
        return f.code == "CL005" &&
               f.message.find("portfolio.governor.course.feeding.bad") != std::string::npos;
    }));
}
