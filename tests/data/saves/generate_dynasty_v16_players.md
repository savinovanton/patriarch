# Fixture схемы 16 перед E30-T03

`dynasty_v16_players.psv` создаётся исходным кодом **main `98a930b`** (E30-T02 слит: `GameSetup` есть в памяти, но не сохраняется; список игроков E11 лежит в разделе 48), до подъёма схемы до 17 в E30-T03. Исходник — `generate_dynasty_v16_players.cpp`; `static_assert` запрещает его сборку против другой схемы. После миграции fixture не перезаписывать.

Детерминированный мир: seed 1606, 21 мая 1704 года, режим династии, три рода, три провинции, в каждом роде глава. В разделе 48 частота событий 750‰ и список игроков `{2, 1}` (не по возрастанию id). Экономика выключена. Сводка: сценарий `m1`, род игрока 1. Контейнер — PSV1 v2, `World::kStateSchema = 16`.

Генератор проверяет инварианты, затем тем же исходным reader загружает сохранение и сравнивает полный `WorldHash`. Только после этого пишет файл и печатает исходные хеши.

В Developer PowerShell for VS 2022, из корня checkout `98a930b`, после сборки `patriarch_sim` и `patriarch_core` в `win-msvc-debug`:

```powershell
cl.exe /nologo /std:c++20 /EHsc /MDd /Zi /D_DEBUG /I src/core/include /I src/sim/include tests/data/saves/generate_dynasty_v16_players.cpp /Fe:out/generate_dynasty_v16_players.exe /Fo:out/generate_dynasty_v16_players.obj /Fd:out/generate_dynasty_v16_players.compiler.pdb /link out/win-msvc/src/sim/Debug/patriarch_sim.lib out/win-msvc/src/core/Debug/patriarch_core.lib out/win-msvc/vcpkg_installed/x64-windows-static-md/debug/lib/zstd.lib
.\out\generate_dynasty_v16_players.exe tests/data/saves/dynasty_v16_players.psv
```

Исходный запуск `main 98a930b`, до изменений E30-T03 (SHA-256 файла `bb06231ccb780cde2d52dfb358d865551181c43cb9596d45fb9e4f070eb09927`):

```text
source=98a930b schema=16 container=2 bytes=372 players=2,1
total=10674019082467169294 calendar=3340787196472229409 rng=14515965405941800677 dynasties=10382856187085326524 provinces=8154203339720519180 characters=2340886331387596249
ext[0]=12478008331234465636
ext[1]=12845124575769748170
ext[5]=12831034936493074026
ext[29]=6372939938032661703
```

Остальные части `ext` равны нулю. После E30-T03 reader переносит список в `GameSetup` (играет род 1, род 2 отброшен, сценарий `m1` из сводки, цель `survive`), а список пишет пустым: часть 29 меняется, появляется часть 64, остальные части прежние; новый `total` записан в `expected_hashes.txt`. Пересохранение выполняется уже в схему 17 (`tests/game_save_test.cpp`).
