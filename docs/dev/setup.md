# Настройка среды разработки (Windows)

> Проверено на: Windows 11, CMake 4.4, MSVC 19.44 (Visual Studio Build Tools 2022 17.14), vcpkg 2026-10-29.

## 1. Что нужно

| Компонент | Версия / примечание |
|---|---|
| **MSVC (C++20)** | Visual Studio 2022 (или Build Tools 2022) с компонентом «Desktop development with C++» и Windows SDK 10.0.26100+ |
| **CMake** | ≥ 3.25 (проверено 4.4) |
| **Git** | любой актуальный |
| **vcpkg** | клон официального репозитория, переменная `VCPKG_ROOT` |
| **Python** | 3.10+ для сборки моделей движка, проверок и бенчмарков. Генератору моделей достаточно стандартной библиотеки. |
| **clang-format / clang-tidy** | входят в компонент «C++ Clang tools for Windows» (LLVM из VS) |

> На текущей машине Visual Studio 2026 установлена **без** C++-нагрузки, поэтому используется **Build Tools 2022**. CMake находит его как генератор `Visual Studio 17 2022`. Чтобы перейти на VS 2026, добавьте нагрузку «Разработка классических приложений на C++» в Visual Studio Installer и смените генератор в `CMakePresets.json` на `Visual Studio 18 2026`.

## 2. vcpkg (один раз)

```powershell
git clone --depth 1 https://github.com/microsoft/vcpkg.git C:\Users\<вы>\vcpkg
C:\Users\<вы>\vcpkg\bootstrap-vcpkg.bat -disableMetrics
[Environment]::SetEnvironmentVariable('VCPKG_ROOT', 'C:\Users\<вы>\vcpkg', 'User')   # перезапустите терминал
```

Версии библиотек фиксирует `builtin-baseline` в `vcpkg.json`. Если вы клонируете vcpkg не поверхностно (`--depth 1`), baseline ищется в истории без проблем; при поверхностном клоне нужный коммит должен быть `HEAD` (или выполните `git fetch --unshallow`).

Используемый триплет: `x64-windows-static-md` (статические библиотеки, динамический CRT).

## 3. Сборка и тесты

Для полной сборки игры и всех тестов используйте пресеты из `CMakePresets.json`. В Visual Studio конфигурацию выбирают при сборке и запуске тестов.

```powershell
cmake --preset win-msvc                         # конфигурация (скачивает и собирает зависимости)
cmake --build --preset win-msvc-debug           # или win-msvc-release / win-msvc-relwithdebinfo
ctest --preset win-msvc-debug                   # запуск тестов
```

Для проверки симуляции, сохранений, данных и правил без графики есть отдельный каталог `out/win-msvc-logic`. Пресет отключает движок, графические зависимости vcpkg и бенчмарки. Цель `patriarch_tests` собирает только нужные ей библиотеки, включая API проверки контента.

```powershell
cmake --preset win-msvc-logic
cmake --build --preset win-msvc-logic-debug
ctest --preset win-msvc-logic-debug -R '^save corruption:|^patriarch_ctest_registration$'
```

Без `-R` этот пресет запускает всю группу `logic`. Если уже настроена полная сборка, та же группа доступна через `ctest --preset win-msvc-debug -L '^logic$'`. Переключаться в другой каталог не обязательно.

Для окон, отрисовки, звука, карты в игре и связей интерфейса с симуляцией используйте цель `patriarch_ui_tests` и метку `ui`. Например, так можно проверить главное меню и регистрацию тестов интерфейса в чистой рабочей копии.

```powershell
cmake --preset win-msvc
cmake --build --preset win-msvc-debug --target patriarch_ui_tests
ctest --preset win-msvc-debug -L '^ui$' -R '^menu:|^patriarch_ui_ctest_registration$' --no-tests=error
```

В одном каталоге Visual Studio завершайте CTest до сборки следующей конфигурации. Файлы обнаружения doctest общие для конфигураций одной цели. У каждой группы есть собственная проверка регистрации. Полный CI запускает обе группы на Windows и сохраняет отдельные проверки утилит. Имена отдельных тестов и фильтры `-R` сохраняются.

В MSVC для симуляции и обеих тестовых целей CMake предкомпилирует стандартные заголовки, а для тестов также заголовок doctest. У каждой цели и конфигурации свой PCH. Для обычной компиляции без PCH можно передать `-DCMAKE_DISABLE_PRECOMPILE_HEADERS=ON` при конфигурации.

### AddressSanitizer

```powershell
cmake --preset win-msvc-asan
cmake --build --preset win-msvc-asan-debug
ctest --preset win-msvc-asan-debug
```

Профилировщик Tracy (необязательно): `cmake --preset win-msvc-tracy`, `cmake --build --preset win-msvc-tracy-relwithdebinfo`; подробности и версия GUI — в [profiling.md](profiling.md).

Выходные каталоги: `out/win-msvc`, `out/win-msvc-logic`, `out/win-msvc-asan`, `out/win-msvc-tracy` (в `.gitignore`).

## 4. Форматирование

```powershell
tools\format.ps1           # переформатировать исходники
tools\format.ps1 -Check    # проверка (для CI)
```

Справочник схем данных `docs/dev/data-reference.md` генерируется (`schemadoc --write docs/dev/data-reference.md`; exe — `out\win-msvc\tools\schemadoc\<Config>\schemadoc.exe`); актуальность проверяет `schemadoc --check docs/dev/data-reference.md` (в CI и в `ctest`).

Скрипт сам ищет `clang-format` (в `PATH` или в каталоге LLVM внутри Visual Studio).

## 5. Предупреждения и политика качества

- `/W4 /permissive- /utf-8`, предупреждения — ошибки (`PATRIARCH_WARNINGS_AS_ERRORS=ON` в пресетах).
- Код `sim` не использует `float/double` (ADR-0001, NFR-DET-1); это будет проверяться тестами и ревью в E1.
- Заголовки проекта подключаются как `#include "pat/<модуль>/<файл>.hpp"`, внешние — через `<...>`.

## 6. Известные особенности

- Сообщения MSVC локализованы (русский) — это нормально, коды ошибок (`C2027` и т.д.) остаются прежними.
- ASan-сборка копирует runtime-DLL (`clang_rt.asan_*`) рядом с тестами автоматически (см. `tests/CMakeLists.txt`).
- Для `doctest` включён `DOCTEST_CONFIG_USE_STD_HEADERS`, чтобы сравнивать `std::string_view` в `CHECK`.

## 7. Linux: проверка детерминизма (CI)

Платформа игры — Windows, но ядро симуляции обязано давать **те же хеши** на другом компиляторе и ОС (NFR-DET-1). Для этого в CI есть job `Linux gcc/clang …` (Ubuntu 24.04, GCC 13, Clang 18, Ninja). Он собирает `core`, `sim`, `mapdata`, `data`, тесты и tools **без движка** (`PATRIARCH_BUILD_ENGINE=OFF`, SDL3/RmlUi не нужны; в `vcpkg.json` они вынесены в feature `engine`, а на Linux включён `VCPKG_MANIFEST_NO_DEFAULT_FEATURES`), запускает `ctest` (включая `tests/golden_test.cpp` и `simcli_determinism`) и затем `tools/check_golden_hash.py`:

- выполняет `simcli --verify-determinism --days 800 --seed 7` и печатает `final hash` — по этой строке в логах сравниваются Windows и Linux (эталонное значение для seed 7 в репозитории не хранится);
- выполняет `simcli --seed 42 --days 1461` и сверяет **каждую часть** хеша с `kExpectedHash` из `tests/golden_test.cpp` (константы читаются оттуда же, дублей нет). Тот же шаг запускается и в MSVC-job.

Локально на Linux (нужны gcc/clang, Ninja, CMake ≥ 3.25, vcpkg и `VCPKG_ROOT`):

```bash
cmake --preset linux-gcc            # или linux-clang; -DCMAKE_BUILD_TYPE=Debug для отладочной сборки
cmake --build --preset linux-gcc
ctest --preset linux-gcc
python3 tools/check_golden_hash.py out/linux-gcc/tools/simcli
```

Если хеш на Linux отличается от Windows — это **баг детерминизма** (не обновляйте golden-значения): сравните части хеша (`calendar/rng/dynasties/provinces/characters`) и найдите подсистему.

## 8. Windows: второй компилятор clang-cl (CI)

Job `clang-cl debug/relwithdebinfo` (windows-2022) собирает **весь** проект, включая движок, компилятором clang-cl из компонента Visual Studio 2022 «C++ Clang tools for Windows» (пресет `win-clangcl`: генератор `Visual Studio 17 2022` с тулсетом `ClangCL`; зависимости vcpkg по-прежнему собираются MSVC, кэш общий). Предупреждения — ошибки (`/W4 /WX`; для clang-cl не передаются `/MP`, `/Zc:preprocessor`, `/external:*`, см. `cmake/PatriarchCompileOptions.cmake`). Затем выполняются `ctest` и `tools/check_golden_hash.py` — golden-хеши должны совпасть с MSVC и Linux.

Локально (нужен компонент `C++ Clang Compiler for Windows` / `C++ Clang-cl` в установщике Visual Studio):

```powershell
cmake --preset win-clangcl
cmake --build --preset win-clangcl-debug
ctest --preset win-clangcl-debug
python tools\check_golden_hash.py (Get-ChildItem out\win-clangcl\tools -Recurse -Filter simcli.exe | Select -First 1).FullName
```

## 9. clang-tidy (CI, пока только отчёт)

Job `clang-tidy (report only)` (Ubuntu, clang-tidy 18) настраивает пресет `linux-clang` (Ninja пишет `compile_commands.json`; генератор Visual Studio — нет), запускает `run-clang-tidy` по `src/**/*.cpp` (без движка/UI/game — их нет в Linux-сборке) и пишет в сводку job число находок и разбивку по проверкам (`tools/clang_tidy_summary.py`); полный лог лежит в артефакте `clang-tidy-report`. Job помечен `continue-on-error` и сборку не блокирует — сделать его обязательным можно, когда число находок будет снижено до нуля. Набор проверок — `.clang-tidy` (bugprone, performance, выборочно modernize/readability; шумные проверки отключены).

Локально: сконфигурируйте любым Ninja-пресетом (или `cmake -G Ninja ...` из окружения MSVC) и запустите `clang-tidy -p <каталог сборки> <файл.cpp>`; clang-tidy есть в составе LLVM-компонента Visual Studio.
