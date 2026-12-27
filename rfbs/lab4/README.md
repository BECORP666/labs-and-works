# ЛР4. Обработка (фильтрация) результатов измерений. Медианный фильтр

**Дисциплина:** «Расширение функциональности беспилотных систем»  
**Выполнил:** Ланцов Д. Д., бМРТ-241, вариант 9 (фильтр 6 — медианный)  
**Проверил:** Дергунов Р. Ю.

## Параметры

- 100 отсчётов полного периода синусоиды: `ideal[i] = 100 + 100·sin(2πi/100)`, `i = 0…99`;
- искажение только нечётных отсчётов: `i % 4 == 1 → +10`, `i % 4 == 3 → −10` (50 испорченных отсчётов);
- медианный фильтр окном 3: `y[i] = median(x[i−1], x[i], x[i+1])`;
- края: повтор крайнего отсчёта `x[−1] = x[0]`, `x[100] = x[99]`.

## Файлы

- `gen_sine.c` — генератор ideal/corrupted;
- `filter.c` — медианный фильтр (C11, читает CSV или stdin, поддерживает `-o`);
- `data/input.csv` — `index,ideal,corrupted`;
- `data/filtered.csv` — фактический вывод `filter.exe`;
- `data/sine.csv` — итоговая таблица `index,ideal,corrupted,filtered`;
- `data/verification.json` — метрики и проверки;
- `sine_filtered.xlsx` — таблица 100 строк + встроенная диаграмма + лист «Проверка»;
- `plot.png` — график трёх рядов;
- `scripts/build_and_run.ps1`, `scripts/make_artifacts.py` — пересборка;
- `img/lab4_block.png`, `img/plot.png` — рисунки для отчёта;
- `report/…pdf`, `report/…docx` — отчёт.

## Результаты (фактически получены на ПК)

| Показатель | Испорченные | После фильтра |
|---|---|---|
| Средняя абсолютная ошибка | 5.000000 | 2.041404 |
| RMSE | 7.071068 | 3.237025 |
| Макс. \|x − ideal\| | 10.000000 | 10.000000 при i = 99; 6.254271 без i = 99 |

Медиана выбирает на нечётных `i = 1…97` одно из соседних чётных ideal-значений (истинное значение нечётного отсчёта в окне отсутствует), поэтому точного восстановления нет. На `i = 99` из-за повтора края окно `[x98, x99, x99]` сохраняет помеху −10. Это соответствует выбранному правилу краёв, а не ошибке программы.

## Пересборка

Нужны host-GCC и Python с `numpy`, `openpyxl`, `Pillow`:

```powershell
$env:LAB4_GCC = 'C:\path\to\gcc.exe'
$env:LAB4_PYTHON = 'C:\path\to\python.exe'
.\rfbs\lab4\scripts\build_and_run.ps1
```

Либо вручную:

```powershell
gcc -O2 -Wall -Wextra -Wpedantic -std=c11 -o gen_sine.exe gen_sine.c -lm
gcc -O2 -Wall -Wextra -Wpedantic -std=c11 -o filter.exe filter.c -lm
.\gen_sine.exe | Set-Content data\input.csv -Encoding ascii
.\filter.exe data\input.csv -o data\filtered.csv
python scripts\make_artifacts.py
```

**Физическая проверка не требовалась и не проводилась** — это расчётная работа на ПК; C-программа и результаты проверены программно.
