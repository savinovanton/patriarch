# Старт M1 и история партии

[Задача E30-T20](https://github.com/savinovanton/patriarch/issues/444) · [Бюджеты E30, §6.5](../epics/E30-game-start-goals.md#65-производительность) · 2026-12-25

Для Голицыных с целью «Пережить кризис» от начала подготовки мира до конца первого игрового дня прошло **728,304 мс**. Отклонение и его условия зафиксированы в [#1107](https://github.com/savinovanton/patriarch/issues/1107).

| Проверка | Результат | Предел |
|---|---:|---:|
| Подготовка мира и сборка сессии | 727,921 мс | 15 000 мс |
| Месячный расчёт целей | 0,000600 мс | 0,2 мс |
| История решений и счёта при последовательном заполнении | 21 864 Б | 20 000 Б |

## Как измеряли

Одна успешная подготовка мира в отдельной программе под Windows x64, MSVC 2022, RelWithDebInfo. Сценарий M1 с 57 персонажами и исходным распределением выручки, начальное число генератора 7, карта 1703 Geo-24, первый день 1 января 1703 года. Интерфейс, графика и звук в результат не входят. По одному запуску нельзя судить о разбросе или времени загрузки готового сохранения.

| Часть старта | Время, мс |
|---|---:|
| `prepare_campaign`, включая контент и карту | 727,4069 |
| Из него этап `World` до начала `Session`, включая привязку карты | 0,6962 |
| `assemble_session` | 0,5145 |
| От начала подготовки до первого тика включительно | 728,3044 |

В сумму для сравнения с 15 с входят только `prepare_campaign` и `assemble_session`. Этап `World` уже учтён внутри первой функции. Полный старт дополнительно охватывает включение штатной телеметрии, постановку стартовых команд и первый тик. Проверены принятие команд, начало партии и единственный месячный вызов `system.game.goals`. Его длительность взята из телеметрии, остальные интервалы измерены монотонными часами.

## Память

| История | Строка, Б | Объект вектора, Б | Строк при старте | Ёмкость при старте | Лимит строк | Ёмкость при заполнении |
|---|---:|---:|---:|---:|---:|---:|
| Решения | 96 | 24 | 0 | 0 | 64 | 94 |
| Годовые оценки | 12 | 24 | 6 | 6 | 936 | 1 066 |

При старте оба вектора занимают **120 Б**. Для размещения ровно максимального числа записей вместе с двумя объектами векторов нужно 17 424 Б. Отдельно в два пустых вектора по одной добавлены записи вплоть до лимитов. При таком росте библиотека MSVC выделила 21 864 Б с учётом свободных слотов. Это проверка роста контейнеров без изменения мира и без прокрутки партии до 1780 года. Учитываются `sizeof` двух векторов и `capacity × sizeof` их элементов. Служебные данные распределителя памяти исключены. Превышены и 20 000 Б, и 20 480 Б.

## Ограничение ёмкости в #1107

При добавлении новой записи игра ограничивает запрашиваемую ёмкость истории решений 64 строками, а таблицы счёта — 936 строками. Тест [game_history_capacity_test.cpp](../../tests/game_history_capacity_test.cpp) заполняет обе таблицы до предела, проверяет вытеснение и замену записей, а также продолжение после загрузки на середине заполнения.

Для указанных выше размеров строк и контейнеров в MSVC x64 верхняя граница на проверенном пути заполнения составляет `64 × 96 + 936 × 12 + 48 = 17 424 Б`. До лимита 20 000 Б остаётся 2 576 Б. Это расчёт по проверенным границам ёмкости. Исходный замер в таблице относится к версии до исправления.

## Разделы сохранения

Размер получен из сериализованного мира после первого тика до сжатия. Прочерк в столбце версии означает, что раздел отсутствует и заголовок не записан.

| № | Содержимое | Версия | Данные, Б | Заголовок, Б | Всего, Б |
|---:|---|---:|---:|---:|---:|
| 84 | Старт партии | 1 | 37 | 8 | 45 |
| 85 | Цели | 1 | 24 | 8 | 32 |
| 86 | Решения игрока | — | 0 | 0 | 0 |
| 87 | Счёт по годам | 1 | 64 | 8 | 72 |
| 88 | Резерв | — | 0 | 0 | 0 |
| 89 | Резерв | — | 0 | 0 | 0 |
| 90 | Резерв | — | 0 | 0 | 0 |
| 91 | Резерв | — | 0 | 0 | 0 |
| | **Итого** | | | | **149** |

Для заполненного раздела 86 версии 2 верхняя оценка составляет 5 068 Б при 64 записях по 63 + 16 Б. Для раздела 87 она составляет 9 372 Б при 936 записях по 10 Б. Каждая оценка включает заголовок и счётчик. Формат задаёт [сериализатор E30](../../src/sim/world_game_io.cpp), диапазон 88–91 зарезервирован в [модели старта](../dev/game-start-model.md).

## Воспроизведение

Из корня этой версии проекта откройте Developer PowerShell x64 для Visual Studio 2022. Укажите путь к каталогу карты Geo-24 с файлами `physical.pmd` и `provinces.pmd` в переменной `PAT_M1_MAP`. Понадобятся обычные зависимости сборки. Команды извлекают программу и сценарий сборки из приложений в этом отчёте.

```powershell
$ErrorActionPreference = 'Stop'
if (!$env:PAT_M1_MAP) { throw 'Set PAT_M1_MAP to the Geo-24 map directory' }
cmake --preset win-msvc -DPATRIARCH_BUILD_BENCHMARKS=ON
if ($LASTEXITCODE) { throw 'Configure failed' }
cmake --build out/win-msvc --config RelWithDebInfo --target ALL_BUILD -- /m:1
if ($LASTEXITCODE) { throw 'Build failed' }
$dir = New-Item -ItemType Directory -Force -Path 'out/codex'
$report = Get-Content -LiteralPath 'docs/benchmarks/E30-start.md' -Raw -Encoding utf8
foreach ($file in @('start444.cpp', 'build444.ps1')) {
    $escaped = [regex]::Escape($file)
    $snippet = [regex]::Match($report, "(?s)<!-- $escaped -->\s*~~~\w+\r?\n(.*?)\r?\n~~~")
    if (!$snippet.Success) { throw "Missing $file" }
    [IO.File]::WriteAllText((Join-Path $dir.FullName $file), $snippet.Groups[1].Value, [Text.UTF8Encoding]::new($false))
}
& ./out/codex/build444.ps1
$map = Join-Path $env:PAT_M1_MAP 'provinces.pmd'
if (!(Test-Path -LiteralPath $map -PathType Leaf)) { throw 'Missing provinces.pmd' }
& ./out/codex/start444.exe data $map
if ($LASTEXITCODE) { throw 'M1 checks failed' }
```

<details>
<summary>Код проверки старта и размеров</summary>

<!-- start444.cpp -->
~~~cpp
// Standalone E30-T20 measurement: run once, from the repository root.
// Usage: start444.exe [data-root=data] [path-to-provinces.pmd]
#include "pat/content/campaign.hpp"
#include "pat/core/bytes.hpp"
#include "pat/core/telemetry.hpp"
#include "pat/sim/simulation.hpp"

#include <chrono>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

#include "tools/common/save_sections.hpp"

int main(int argc, char** argv) try {
    if (argc > 3)
        throw std::runtime_error("usage: start444.exe [data-root] [path-to-provinces.pmd]");
    using Clock = std::chrono::steady_clock;
    namespace game = pat::sim::game;
    const auto ms = [](auto duration) { return std::chrono::duration<double, std::milli>(duration).count(); };
    const std::filesystem::path data = argc > 1 ? argv[1] : "data";
    const std::optional<std::filesystem::path> map =
        argc > 2 ? std::optional<std::filesystem::path>{argv[2]} : std::nullopt;
    pat::content::CampaignChoice choice;
    choice.house = "golitsyn";
    choice.goal = "survive";
    std::optional<Clock::time_point> world_begin, world_end;
    pat::content::StartCallbacks callbacks;
    callbacks.on_progress = [&](const pat::content::StartProgress& progress) {
        if (progress.stage == pat::content::StartStage::World)
            world_begin = Clock::now();
        if (progress.stage == pat::content::StartStage::Session)
            world_end = Clock::now();
    };
    const auto prepare_begin = Clock::now();
    auto campaign = pat::content::prepare_campaign(data, 7, map, &choice, callbacks);
    const auto prepare_end = Clock::now();
    if (!campaign)
        throw std::runtime_error(campaign.error().message);
    auto& prepared = campaign.value();  // Keeps all borrowed session content alive.
    const auto assemble_begin = Clock::now();
    auto sim = pat::content::assemble_session(prepared.session, std::move(prepared.world));
    const auto assemble_end = Clock::now();
    if (sim.next_tick_date() != pat::sim::Date::from_ymd(1703, 1, 1))
        throw std::runtime_error("expected M1 opening date 1703-01-01");
    if (!sim.enable_telemetry(1))
        throw std::runtime_error("cannot enable existing telemetry");
    for (const auto& command : prepared.commands)
        if (!sim.submit(command))
            throw std::runtime_error("opening command queue full");
    const auto& tick = sim.tick();  // Exactly one tick: also the first due monthly tick.
    const auto startup_end = Clock::now();
    if (tick.external_commands.applied != prepared.commands.size() || tick.external_commands.rejected != 0 ||
        sim.world().game().setup.present != 1)
        throw std::runtime_error("opening campaign commands were not all applied");
    bool goals_ran = false;
    for (const auto& row : tick.systems)
        if (row.name == "game.goals" && row.ran && row.cadence == pat::sim::Cadence::Monthly)
            goals_ran = true;
    if (!goals_ran)
        throw std::runtime_error("opening monthly goals did not run");
    const auto telemetry = sim.telemetry()->snapshot();
    std::optional<std::uint64_t> goals_ns;
    for (const auto& metric : telemetry.metrics)
        if (metric.name == "system.game.goals" && metric.calls == 1)
            goals_ns = metric.last.duration_ns;
    if (!goals_ns)
        throw std::runtime_error("expected exactly one goals telemetry call");

    const auto& state = sim.world().game();
    const auto& decisions = state.decisions;
    const auto& scores = state.scores;
    const auto containers = sizeof(decisions) + sizeof(scores);
    const auto live = containers + decisions.capacity() * sizeof(game::KeyDecision) +
                      scores.capacity() * sizeof(game::ScoreRow);
    const auto count_bound = containers + game::kMaxKeyDecisions * sizeof(game::KeyDecision) +
                             game::kMaxScoreRows * sizeof(game::ScoreRow);
    // Account for standard-library growth as well as payload rows. This models the appends in
    // World::store_key_decision and World::set_score_snapshot on independent, empty vectors.
    std::vector<game::KeyDecision> full_log;
    std::vector<game::ScoreRow> full_scores;
    for (std::size_t n = 0; n < game::kMaxKeyDecisions; ++n)
        full_log.emplace_back();
    for (std::size_t n = 0; n < game::kMaxScoreRows; ++n)
        full_scores.emplace_back();
    const auto full_capacity = containers + full_log.capacity() * sizeof(game::KeyDecision) +
                               full_scores.capacity() * sizeof(game::ScoreRow);
    std::cout << std::fixed << std::setprecision(6) << "scenario=m1 player=golitsyn goal=survive seed=7 map="
              << (map ? map->string() : "generated M1") << '\n'
              << "prepare_campaign_ms=" << ms(prepare_end - prepare_begin) << '\n'
              << "assemble_session_ms=" << ms(assemble_end - assemble_begin) << '\n'
              << "prepare_plus_assemble_ms="
              << ms(prepare_end - prepare_begin) + ms(assemble_end - assemble_begin) << '\n'
              << "startup_through_opening_tick_ms=" << ms(startup_end - prepare_begin)
              << " budget_ms=15000\n";
    if (world_begin && world_end)
        std::cout << "world_stage_including_mapping_ms=" << ms(*world_end - *world_begin) << '\n';
    std::cout << "monthly_goals_ns=" << *goals_ns << " budget_ns=200000 calls=1 tick_date=1703-01-01\n"
              << "decisions sizeof_row=" << sizeof(game::KeyDecision)
              << " sizeof_vector=" << sizeof(decisions) << " size=" << decisions.size()
              << " capacity=" << decisions.capacity() << " max_rows=" << game::kMaxKeyDecisions << '\n'
              << "scores sizeof_row=" << sizeof(game::ScoreRow) << " sizeof_vector=" << sizeof(scores)
              << " size=" << scores.size() << " capacity=" << scores.capacity()
              << " max_rows=" << game::kMaxScoreRows << '\n'
              << "history_live_capacity_bytes=" << live
              << " budget_decimal_bytes=20000 budget_binary_bytes=20480\n"
              << "history_rowwise_capacity_bytes=" << full_capacity << " log_capacity=" << full_log.capacity()
              << " scores_capacity=" << full_scores.capacity() << '\n'
              << "history_count_bound_bytes=" << count_bound
              << " (logical maximum rows plus vector objects; not an allocator-capacity upper bound)\n"
              << "section_86_nonempty_max_wire_bytes=" << 8 + 4 + game::kMaxKeyDecisions * (63 + 16) << '\n'
              << "section_87_nonempty_max_wire_bytes=" << 8 + 4 + game::kMaxScoreRows * 10 << '\n';
    pat::core::ByteWriter bytes;
    sim.world().save_state(bytes);
    const auto sections = pat::save_tools::locate_sections(bytes.data());
    if (!sections)
        throw std::runtime_error("cannot parse serialized world section framing");
    std::size_t total = 0;
    std::cout << "section present version body_bytes header_bytes total_bytes\n";
    for (std::uint16_t id = 84; id <= 91; ++id) {
        const pat::save_tools::SectionView* found = nullptr;
        for (const auto& row : sections->rows)
            if (row.id == id)
                found = &row;
        if (!found) {
            std::cout << id << " 0 0 0 0 0\n";
            continue;
        }
        const auto size = found->body.size() + found->header_bytes;
        total += size;
        std::cout << id << " 1 " << found->version << ' ' << found->body.size() << ' ' << found->header_bytes
                  << ' ' << size << '\n';
    }
    std::cout << "sections_84_91_total_bytes=" << total << '\n';
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
~~~

<!-- build444.ps1 -->
~~~powershell
# Run from x64 Developer PowerShell, after the normal ALL_BUILD RelWithDebInfo build.
# This only compiles the helper; it never invokes it or rebuilds the project.
param([string]$BuildDirectory = 'out/win-msvc')
$ErrorActionPreference = 'Stop'
$buildRoot = (Resolve-Path -LiteralPath $BuildDirectory).Path
$sourceRoot = (Resolve-Path -LiteralPath (Join-Path $buildRoot '../..')).Path
$homeEntry = 'CMAKE_HOME_DIRECTORY:INTERNAL=' + $sourceRoot.Replace('\', '/')
if ((Get-Content -LiteralPath (Join-Path $buildRoot 'CMakeCache.txt')) -notcontains $homeEntry) {
    throw 'Compiler headers and build tree must have the same source root'
}
$config = 'RelWithDebInfo'
$compileArgs = @('/nologo', '/std:c++20', '/utf-8', '/EHsc', '/O2', '/MD', '/DNDEBUG', '/W4', '/WX', '/Zc:__cplusplus', '/Zc:preprocessor', '/permissive-', '/bigobj', '/DNOMINMAX', '/DWIN32_LEAN_AND_MEAN', '/D_CRT_SECURE_NO_WARNINGS')
$compileArgs += "/I$sourceRoot"
foreach ($module in @('core', 'sim', 'content', 'data', 'mapdata', 'loc')) {
    $compileArgs += "/I$(Join-Path $sourceRoot "src/$module/include")"
}
$compileArgs += (Join-Path $PSScriptRoot 'start444.cpp')
$compileArgs += "/Fo$(Join-Path $PSScriptRoot 'start444.obj')"
$compileArgs += "/Fe$(Join-Path $PSScriptRoot 'start444.exe')"
$compileArgs += '/link'
foreach ($module in @('content', 'sim', 'mapdata', 'loc', 'data', 'core')) {
    $library = Join-Path $buildRoot "src/$module/$config/patriarch_$module.lib"
    if (!(Test-Path -LiteralPath $library)) { throw "Missing built library: $library" }
    $compileArgs += $library
}
# MSVC partitions sim into three OBJECT libraries; these do not live in patriarch_sim.lib.
foreach ($module in @('runtime', 'events', 'decisions')) {
    $objectDirectory = Join-Path $buildRoot "src/sim/patriarch_sim_$module.dir/$config"
    $objects = @(Get-ChildItem -LiteralPath $objectDirectory -Filter '*.obj' -File -Recurse)
    if ($objects.Count -eq 0) { throw "Missing built simulation objects: $objectDirectory" }
    $compileArgs += $objects.FullName
}
$zstd = Join-Path $buildRoot 'vcpkg_installed/x64-windows-static-md/lib/zstd.lib'
if (!(Test-Path -LiteralPath $zstd)) { throw "Missing built dependency: $zstd" }
$compileArgs += $zstd
# Use a response file so the exported simulation objects cannot exceed command-line limits.
$responsePath = Join-Path $PSScriptRoot 'start444.rsp'
$compileArgs | ForEach-Object { '"' + $_ + '"' } | Set-Content -LiteralPath $responsePath -Encoding utf8
& cl.exe "@$responsePath"
if ($LASTEXITCODE -ne 0) { throw "Helper compilation failed: $LASTEXITCODE" }
Write-Output "Built $(Join-Path $PSScriptRoot 'start444.exe'); invoke once from the repository root."
~~~

</details>
