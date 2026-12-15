# Дворянская усадьба и торговая пристань · #980

Две авторские композиции для ближнего плана. Планировки и датировка требуют исторической проверки. Внешних моделей и текстур нет.

![Усадьба с флигелем и конюшней](estate.jpg)

![Пристань со складом и баркой](wharf.jpg)

![Зимний вид сверху](estate-wharf-winter.jpg)

## Воспроизведение

Из корня репозитория в Windows с D3D11. Для тестов достаточно Python 3.10+ без графического устройства.

```powershell
python tools/asset_pipeline/test_estate_wharf.py
python tools/asset_pipeline/estate_wharf.py estate D:/Projects/patriarch-artifacts/estate.png --size 2200
python tools/asset_pipeline/estate_wharf.py wharf D:/Projects/patriarch-artifacts/wharf.png --size 2200
python tools/asset_pipeline/estate_wharf.py wharf D:/Projects/patriarch-artifacts/ice.png --view snow
```

Виды `front`, `back`, `map`, `snow`. Последние два имеют общую камеру. Превью выше кадрированы. Зимняя пристань сохраняет берег, настил и груз. Барка, сходни и швартовы исключены.

Летние сцены для Blender можно собрать отдельно. Выберите новые имена файлов. Процедурные дорожки и вода стенда D3D11 в Blender заменены плоскостью с материалом.

```powershell
blender -b --factory-startup --python-exit-code 1 -P tools/asset_pipeline/estate_wharf.py -- estate D:/Projects/patriarch-artifacts/estate.blend
blender -b --factory-startup --python-exit-code 1 -P tools/asset_pipeline/estate_wharf.py -- wharf D:/Projects/patriarch-artifacts/wharf.blend
```

## Геометрия

Треугольники исходной сцены без фоновой плоскости, теневых проходов и обработки шейдером. Усадьба 47 276, пристань летом 29 584 и зимой 14 894. Для карты потребуется выделить повторяемые модули, подготовить LOD и измерить время кадра в движке. Берег Shore служит декорацией стенда, исключён из расчёта камеры. Игровая карта и загрузчик не изменены.
