# Дорога и река · #986

Авторские этюды, рассчитанные на близкий и средний планы карты. Размеры в метрах. Архитектурные решения и датировка требуют исторической проверки. Геометрия и материалы создаются средствами проекта без внешних ресурсов.

![Кузница](crossing-forge.jpg)
![Постоялый двор](crossing-inn.jpg)
![Водяная мельница](crossing-watermill.jpg)
![Мост](crossing-bridge.jpg)

## Сравнение

Сверху вниз идут детальная версия, облегчённая и детальная зимой. Для каждой колонки камера одинакова. Крупные планы кадрированы. Изображения получены на стенде D3D11.

![Сравнение с высоты](crossing-season.jpg)

| Модель | Детальная | Облегчённая |
|---|---:|---:|
| Кузница | 6 846 | 338 |
| Постоялый двор | 13 682 | 478 |
| Мельница | 9 666 | 848 |
| Мост | 2 712 | 694 |
| Всего | 32 906 | 2 358 |

Подсчёт треугольников исходных сеток до модификаторов Blender. Исключены фон и декорация Shore, добавляющая 960 треугольников у мельницы и 1 920 у моста. В игровом мире эти берега предполагается заменить рельефом. Колесо статично. Выбор уровня пока ручной. Замеров FPS и интеграции с картой нет.

## Воспроизведение из корня проекта

```powershell
python tools/asset_pipeline/test_crossing.py
python tools/asset_pipeline/crossing.py forge D:/Projects/patriarch-artifacts/forge.png
python tools/asset_pipeline/crossing.py watermill D:/Projects/patriarch-artifacts/mill-map.png --compact --view map
python tools/asset_pipeline/crossing.py bridge D:/Projects/patriarch-artifacts/bridge.png --view snow
blender -b --factory-startup --python-exit-code 1 -P tools/asset_pipeline/export_crossing.py -- D:/Projects/patriarch-artifacts/crossing-986
```

Python 3.10+ для тестов, Windows с D3D11 для PNG. Доступны режимы front, back, map, snow. Последняя команда требует Blender и нового имени каталога. Она создаёт восемь летних .blend и проверяет каждый при повторном открытии. Подложка Blender не содержит процедурных дорожек D3D11.

В Blender 4.5.17 проверена сборка в памяти, включая UV и материалы. Запись и повторное открытие файлов в этой среде недоступны. Общая функция barrel в farmstead.py больше не добавляет дубликат крышки поверх грани, созданной spire.
