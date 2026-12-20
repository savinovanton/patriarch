# Портативная сборка альфы для Windows

Для сборки нужны [обычные инструменты проекта](setup.md), включая Visual Studio Build Tools 2022 с компонентом MSVC v143, CMake, Git, Python 3.10+ и `VCPKG_ROOT`. Для пакета нужна готовая пара PMD2 `physical.pmd` и `provinces.pmd` из одного каталога. Порядок подготовки карты описан в [руководстве по геоданным](geodata-howto.md).

Выполните из корня репозитория в PowerShell. Замените `D:/maps/eqc` на каталог готовой карты.

```powershell
cmake --preset win-msvc -B out/alpha-portable -DPATRIARCH_PORTABLE=ON -DPATRIARCH_BUILD_TESTS=OFF
cmake --build out/alpha-portable --config Release --target patriarch_spike
python tools/package_alpha.py `
    --exe out/alpha-portable/apps/spike/Release/patriarch_spike.exe `
    --map-dir D:/maps/eqc `
    --stage out/PATRIARCH-alpha `
    --zip out/PATRIARCH-alpha.zip
```

Для `RelWithDebInfo` замените `Release` в команде сборки и в пути к EXE. Каталог `--stage` и файл `--zip` должны быть новыми. Скрипт берёт ресурсы из файлов рабочего дерева, учтённых в Git, а список DLL среды выполнения MSVC и место установки лицензий vcpkg — из файла, который создаётся рядом с собранным EXE.

Распакуйте ZIP в доступный для записи каталог. Рядом с `PATRIARCH.exe` находятся DLL среды MSVC, ресурсы игры и карта `map/physical.pmd` с соседним `map/provinces.pmd`. Пакет включает реестр лицензий ассетов, лицензии шрифтов и библиотек vcpkg, а также манифест источников геоданных.
