# Fixture схемы 15 перед E12-T03

`dynasty_v15_crisis.psv` создаётся исходным кодом **main `cdf4ad5`** (E12-T02 слит: таблицы кризиса есть в памяти, но не сохраняются), до подъёма схемы до 16 в E12-T03. Исходник — `generate_dynasty_v15_crisis.cpp`; `static_assert` запрещает его сборку против другой схемы. После миграции fixture не перезаписывать.

Детерминированный мир: seed 1505, 14 ноября 1703 года, режим династии, три рода, три провинции, в каждом роде глава и младший брат; мнение главы рода 1 о главе рода 2 (−20), пара вражды в роде 0 (глава → брат, соперничество с 20 октября), флаг события, должность при дворе и влияние рода 1. Таблиц кризиса нет (`Realm.enabled = 0`). Экономика выключена. Контейнер — PSV1 v2, `World::kStateSchema = 15`.

Генератор проверяет инварианты, затем тем же исходным reader загружает сохранение и сравнивает полный `WorldHash`. Только после этого пишет файл и печатает исходные хеши.

В Developer PowerShell for VS 2022, из корня checkout `cdf4ad5`, после сборки `patriarch_sim` и `patriarch_core` в `win-msvc-debug`:

```powershell
cl.exe /nologo /std:c++20 /EHsc /MDd /Zi /D_DEBUG /I src/core/include /I src/sim/include tests/data/saves/generate_dynasty_v15_crisis.cpp /Fe:out/generate_dynasty_v15_crisis.exe /Fo:out/generate_dynasty_v15_crisis.obj /Fd:out/generate_dynasty_v15_crisis.compiler.pdb /link out/win-msvc/src/sim/Debug/patriarch_sim.lib out/win-msvc/src/core/Debug/patriarch_core.lib out/win-msvc/vcpkg_installed/x64-windows-static-md/debug/lib/zstd.lib
.\out\generate_dynasty_v15_crisis.exe tests/data/saves/dynasty_v15_crisis.psv
```

Исходный запуск `main cdf4ad5`, до изменений E12-T03:

```text
source=cdf4ad5 schema=15 container=2 bytes=496
total=17845222217375702145 calendar=2267237774660266967 rng=10849774245114661811 dynasties=8514684368483811198 provinces=3982407690592828190 characters=5111938776902141355
ext[0]=12478008331234465636
ext[1]=10101206695301689470
ext[5]=7724820352186733707
ext[6]=16562906623502336493
ext[24]=18434174826325811013
ext[32]=5686195207372341778
ext[33]=2980856776666532190
ext[38]=17751861852522242762
ext[40]=9031512306144296277
```

Остальные части `ext` равны нулю. После E12-T03 reader должен сохранить эти хеши и дать пустое состояние кризиса (части 42…48 — ноль). Пересохранение выполняется уже в схему 16; стабильность байтов проверяется повторным round-trip текущей схемы (`tests/crisis_save_test.cpp`).
