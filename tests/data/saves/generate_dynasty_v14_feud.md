# Fixture схемы 14 перед E7-T26

`dynasty_v14_feud.psv` создаётся исходным кодом **main `85f03d3`** (E10-T03 слит, двор и влияние сохраняются, таблицы вражды нет), до подъёма схемы до 15 в E7-T26. Исходник — `generate_dynasty_v14_feud.cpp`; `static_assert` запрещает его сборку против другой схемы. После миграции fixture не перезаписывать.

Детерминированный мир: seed 1404, 9 июля 1703 года, режим династии, три рода, три провинции, в каждом роде глава и младший брат; враждебные мнения внутри рода 0 (глава → брат −45 по двум причинам, брат → глава −45), тёплое мнение между главами родов 1 и 2, флаг события, должность при дворе и влияние рода 0. Экономика выключена. Контейнер — PSV1 v2, `World::kStateSchema = 14`.

Генератор проверяет инварианты, затем тем же исходным reader загружает сохранение и сравнивает полный `WorldHash`. Только после этого пишет файл и печатает исходные хеши.

В Developer PowerShell for VS 2022, из корня checkout `85f03d3`, после сборки `patriarch_sim` и `patriarch_core` в `win-msvc-debug`:

```powershell
cl.exe /nologo /std:c++20 /EHsc /MDd /Zi /D_DEBUG /I src/core/include /I src/sim/include tests/data/saves/generate_dynasty_v14_feud.cpp /Fe:out/generate_dynasty_v14_feud.exe /Fo:out/generate_dynasty_v14_feud.obj /Fd:out/generate_dynasty_v14_feud.compiler.pdb /link out/win-msvc/src/sim/Debug/patriarch_sim.lib out/win-msvc/src/core/Debug/patriarch_core.lib out/win-msvc/vcpkg_installed/x64-windows-static-md/debug/lib/zstd.lib
.\out\generate_dynasty_v14_feud.exe tests/data/saves/dynasty_v14_feud.psv
```

Исходный запуск `main 85f03d3`, до изменений E7-T26:

```text
source=85f03d3 schema=14 container=2 bytes=502
total=4452210524981928273 calendar=9058155644336247639 rng=4877355134682710282 dynasties=3051816348884055690 provinces=8301722855408771722 characters=7620290115254132284
ext[0]=12478008331234465636
ext[1]=9821824596415254886
ext[5]=17057634961627669259
ext[6]=1656549677514613339
ext[24]=3363412621409842453
ext[32]=5686195207372341778
ext[33]=16940145528938606669
ext[40]=6066346649767002513
```

Остальные части `ext` равны нулю. После E7-T26 reader должен сохранить эти хеши и дать пустую таблицу вражды (часть 38 — ноль). Свёртка «прочего» (F1) не затронута: ни у одной записи нет четырёх причин. Пересохранение выполняется уже в схему 15; стабильность байтов проверяется повторным round-trip текущей схемы (`tests/feud_save_test.cpp`).
