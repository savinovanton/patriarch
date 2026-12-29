#include "pat/game/menu_save_view.hpp"

#include "pat/game/hud_view.hpp"
#include "pat/game/map_overview.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/date.hpp"
#include "pat/sim/economy/money.hpp"
#include "pat/sim/save.hpp"
#include "pat/ui/map_overlays.hpp"

#include <chrono>
#include <format>
#include <string>

namespace pat::game {

namespace {

ui::MenuSaveKind menu_kind(sim::SaveKind kind) {
    switch (kind) {
        case sim::SaveKind::Manual:
            return ui::MenuSaveKind::Manual;
        case sim::SaveKind::Auto:
            return ui::MenuSaveKind::Auto;
        case sim::SaveKind::Quick:
            return ui::MenuSaveKind::Quick;
        case sim::SaveKind::AutoExit:
            return ui::MenuSaveKind::AutoExit;
    }
    return ui::MenuSaveKind::Manual;
}

void fill_summary(ui::MenuSave& save, const sim::SaveSummary& summary, const loc::Localizer& loc) {
    save.kind = menu_kind(summary.kind);
    save.name = summary.name.empty() && save.kind == ui::MenuSaveKind::Manual ? save.id : summary.name;
    if (!summary.custom_house.empty()) {
        save.house = summary.custom_house;
        save.house_gen = summary.custom_house_genitive.empty() ? save.house : summary.custom_house_genitive;
    } else if (!summary.dynasty_key.empty()) {
        const std::string key = "dynasty." + summary.dynasty_key + ".name";
        if (loc.resolves(key)) {
            save.house = loc.format(key);
            save.house_gen = clan_genitive(save.house);
        }
    }
    if (!summary.head_name.empty()) {
        save.head = summary.head_name;
    }
    if (summary.treasury && sim::economy::clamp_treasury(*summary.treasury) == *summary.treasury) {
        save.treasury = loc.format("ui.fmt.rouble", {loc::Arg("n", kopecks_to_roubles(*summary.treasury))});
    }
    // A summary is read before the world is validated. Bound the raw day count before calendar arithmetic.
    const sim::Date date = sim::Date::from_days(summary.date);
    if (date >= sim::Date::from_ymd(1, 1, 1) && date <= sim::Date::from_ymd(9999, 12, 31)) {
        save.date = format_date(loc, date);
        save.season =
            loc.format("ui.menu.load.season." + std::string(ui::MapOverlays::season_key(season_of(date))));
    }
}

}  // namespace

ui::MenuSnapshot menu_snapshot_from_catalog(std::span<const SaveEntry> catalog, const loc::Localizer& loc) {
    ui::MenuSnapshot result;
    result.saves.reserve(catalog.size());
    const std::string unknown = loc.format("ui.menu.load.unknown");
    for (const SaveEntry& entry : catalog) {
        ui::MenuSave& save = result.saves.emplace_back();
        save.id = entry.file_stem;
        save.compatible = entry.cls == SaveClass::Compatible;
        save.corrupt = entry.cls == SaveClass::Corrupt;
        save.foreign_crisis_rules = entry.cls == SaveClass::ForeignCrisisRules;
        save.foreign_army_rules = entry.cls == SaveClass::ForeignArmyRules;
        save.foreign_content =
            entry.cls == SaveClass::ForeignContent || save.foreign_crisis_rules || save.foreign_army_rules;
        save.house = save.house_gen = unknown;
        save.head = save.treasury = unknown;
        save.date = save.season = unknown;
        if (entry.summary) {
            fill_summary(save, *entry.summary, loc);
        } else {
            save.name = save.id;
            save.kind = ui::MenuSaveKind::Manual;
            if (entry.format_version == sim::kSaveFormatVersionLegacy && save.compatible) {
                save.season = loc.format("ui.menu.load.legacy");
                // Legacy saves lack an in-game date. Show the UTC file date separately from Julian dates.
                using namespace std::chrono;
                const sys_seconds modified{seconds{entry.file_mtime}};
                if (entry.file_mtime > 0 && modified < sys_days{year{10000} / 1 / 1}) {
                    save.date = std::format("{:%F}", floor<days>(modified));
                }
            }
        }
    }
    return result;
}

}  // namespace pat::game
