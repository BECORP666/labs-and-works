#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""ЛР3 «РФБС», вариант 9, действие 2 — TM1638, вывод «20262026».

Скрипт делает две вещи.

1. Генератор. Строит протокол записи TM1638:
       [STB=0: 0x40]  [STB=0: 0xC0 + 16 байт display RAM]  [STB=0: 0x8F]
   и разворачивает его в две основные битовые последовательности CLK и DIO.
   Каждый бит протокола — два такта: CLK=0 (DIO выставлен), затем CLK=1
   (TM1638 запоминает бит по фронту). Байты передаются LSB-first.
   Такты CLK/DIO упаковываются в два C-массива: первый такт — старший бит
   (0x80) первого байта, и т. д. (как в ЛР2). Результат пишется в arrays.h.
   STB — служебная линия кадров; в массивы она не входит и формируется в
   main.c функцией stb_level() по номеру такта: STB=0 на тактах
   0..15, 18..289, 292..307, иначе STB=1.

2. Обратный декодер. Работает ТОЛЬКО с двумя упакованными C-массивами
   CLK и DIO (STB берётся из того же правила по номеру такта, а не из
   массива): распаковывает такты, находит кадры по диапазонам STB, выбирает
   биты по фронтам CLK, собирает байты LSB-first и проверяет:
     - команды 0x40, 0xC0, 0x8F и их поля;
     - 16-байтовую карту display RAM 0xC0..0xCF (чётные адреса — сегменты
       GRID1..GRID8, нечётные — SEG9/SEG10/LED);
     - сегментные байты 5B 3F 5B 7D 5B 3F 5B 7D и LED-байты 00 x8;
     - восстановленный текст «20262026»;
     - тайминги по даташиту TM1638 V2.2 (PWCLK, PWSTB, tSETUP, tHOLD,
       tWAIT, tCLK->STB, Fmax).

Запуск:  python verify.py
Файлы arrays.h и verification_report.txt пишутся рядом со скриптом.
"""

from __future__ import annotations

import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent

TEXT = "20262026"

# Семисегментный код (общий катод), даташит TM1638 V2.2, §VII:
# бит 0 = a (SEG1), бит 1 = b (SEG2), ..., бит 6 = g (SEG7), бит 7 = dp (SEG8).
# Пример из даташита: «0» = 0x3F (SEG1..SEG6 = 1, SEG7/SEG8 = 0).
SEG = {
    "0": 0x3F,
    "1": 0x06,
    "2": 0x5B,
    "3": 0x4F,
    "4": 0x66,
    "5": 0x6D,
    "6": 0x7D,
    "7": 0x07,
    "8": 0x7F,
    "9": 0x6F,
}
SEG_INV = {value: ch for ch, value in SEG.items()}

DIGITS = 8
RAM_BYTES = 16

IDLE_TICK = (1, 1)         # CLK=1, DIO=1 — пауза (STB=1 по правилу)
IDLE_GAP_TICKS = 2         # сколько тактов держим STB=1 между кадрами
DEFAULT_TICK_US = 2.0      # длительность такта; должно совпадать с PERIOD_US в main.c
DEFAULT_PAUSE_US = 2000.0  # пауза между проходами (REPEAT_PAUSE_US в main.c)

# Пределы из даташита TM1638 V2.2 (Switching Characteristics / Timing
# Characteristics, VDD = 4.5..5.5 В).
LIMIT_CLK_PULSE_US = 0.4   # PWCLK, мин. длительность CLK=0 и CLK=1
LIMIT_SETUP_US = 0.1       # tSETUP, DIO до фронта CLK
LIMIT_HOLD_US = 0.1        # tHOLD, DIO после фронта CLK
LIMIT_STB_PULSE_US = 1.0   # PWSTB, мин. длительность STB=0
LIMIT_CLK_TO_STB_US = 1.0  # tCLK, от последнего фронта CLK до STB=1
LIMIT_WAIT_US = 1.0        # tWAIT, CLK↑ -> CLK↓
LIMIT_FREQ_HZ = 1_000_000.0  # Fmax

TOTAL_TICKS = 312          # 39 байт x 8 тактов в каждом массиве

# Правило STB, продублированное в main.c (stb_level): номера тактов 0..311,
# на которых STB=0 (активный уровень, идёт кадр). Вне диапазонов STB=1.
STB_LOW_RANGES = ((0, 15), (18, 289), (292, 307))

LINES: list[str] = []


def out(text: str = "") -> None:
    """Печать с одновременным накоплением текста отчёта."""
    print(text)
    LINES.append(text)


class VerifyError(Exception):
    """Ошибка проверки протокола/потока."""


def require(cond: bool, msg: str) -> None:
    if not cond:
        raise VerifyError(msg)


def fmt(values) -> str:
    return " ".join(f"{v:02X}" for v in values)


def stb_for_tick(tick: int) -> int:
    """Уровень STB, который main.c (stb_level) формирует по номеру такта."""
    for lo, hi in STB_LOW_RANGES:
        if lo <= tick <= hi:
            return 0
    return 1


def read_main_defines():
    """Взять PERIOD_US, REPEAT_PAUSE_US и диапазоны STB из main.c.

    Возвращает (tick_us, pause_us, ranges); ranges=None, если main.c
    отсутствует или в нём нет макросов STB_FRAME*_FIRST/LAST.
    """
    tick_us = DEFAULT_TICK_US
    pause_us = DEFAULT_PAUSE_US
    ranges = None
    main_c = HERE / "main.c"
    if main_c.exists():
        src = main_c.read_text(encoding="utf-8")
        m = re.search(r"#define\s+PERIOD_US\s+(\d+)[uU]?", src)
        if m:
            tick_us = float(m.group(1))
        m = re.search(r"#define\s+REPEAT_PAUSE_US\s+(\d+)[uU]?", src)
        if m:
            pause_us = float(m.group(1))
        names = ("STB_FRAME1_FIRST", "STB_FRAME1_LAST",
                 "STB_FRAME2_FIRST", "STB_FRAME2_LAST",
                 "STB_FRAME3_FIRST", "STB_FRAME3_LAST")
        vals: dict[str, int] = {}
        for name in names:
            m = re.search(rf"#define\s+{name}\s+(\d+)[uU]?", src)
            if m:
                vals[name] = int(m.group(1))
        if len(vals) == len(names):
            ranges = ((vals[names[0]], vals[names[1]]),
                      (vals[names[2]], vals[names[3]]),
                      (vals[names[4]], vals[names[5]]))
    return tick_us, pause_us, ranges


def expected_ram(text: str) -> list[int]:
    """16 байт display RAM: на каждый GRID — сегментный байт и LED-байт 0x00.

    Почему с чередованием: даташит TM1638 V2.2, §VI «Address of display
    register», рис. 2. Регистры 0xC0..0xCF = 16 байт RAM. На каждый GRID
    отводится два байта: чётный адрес (0xC0, 0xC2, ..., 0xCE) — SEG1..SEG8
    (a..g, dp), нечётный (0xC1, 0xC3, ..., 0xCF) — SEG9/SEG10 и LED.
    Восемь сегментных байт подряд записать нельзя: они лягут через один.
    """
    require(len(text) == DIGITS, f"нужно {DIGITS} цифр, задано {len(text)}")
    ram: list[int] = []
    for ch in text:
        require(ch in SEG, f"нет сегментного кода для символа {ch!r}")
        ram.append(SEG[ch])    # чётный адрес: сегменты GRIDn
        ram.append(0x00)       # нечётный адрес: SEG9/SEG10/LEDn — выключены
    return ram


def build_stream(text: str):
    """Сгенерировать такты CLK/DIO и метаданные кадров.

    STB в такты не входит: её уровень задаётся правилом stb_for_tick()
    (в прошивке — stb_level(tick) в main.c).
    """
    ram = expected_ram(text)
    spec = [
        ("data_cmd", "команда данных: запись display RAM, автоинкремент", [0x40]),
        ("addr_data", "адрес 0xC0 и 16 байт display RAM", [0xC0] + ram),
        ("display_ctrl", "управление индикатором: вкл., макс. яркость", [0x8F]),
    ]

    ticks: list[tuple[int, int]] = []
    frames: list[dict] = []
    for name, title, data in spec:
        start = len(ticks)
        for byte in data:
            for k in range(8):
                bit = (byte >> k) & 1          # LSB-first
                ticks.append((0, bit))         # CLK=0: выставляем DIO
                ticks.append((1, bit))         # CLK=1: фронт, бит запомнен
        frames.append({
            "name": name, "title": title, "bytes": data,
            "start": start, "end": len(ticks),
        })
        ticks.extend([IDLE_TICK] * IDLE_GAP_TICKS)

    while len(ticks) % 8:
        ticks.append(IDLE_TICK)
    require(len(ticks) % 8 == 0, "число тактов должно быть кратно 8")
    return ticks, frames, ram


def pack_bits(bits) -> list[int]:
    """Упаковать биты в байты: первый бит — старший (как в массивах)."""
    result: list[int] = []
    for i in range(0, len(bits), 8):
        value = 0
        for k in range(8):
            value = (value << 1) | bits[i + k]
        result.append(value)
    return result


def pack_line(ticks, line: int) -> list[int]:
    """Упаковать такты одной линии в байты: первый такт — старший бит."""
    return pack_bits([t[line] for t in ticks])


def expand_arrays(clk, dio) -> list[tuple[int, int, int]]:
    """Обратная распаковка двух C-массивов в такты (старший бит — первый такт).

    STB в массивах не хранится: её уровень для каждого такта вычисляется
    правилом stb_for_tick() — тем же, что и stb_level() в main.c.
    """
    n = len(clk)
    require(len(dio) == n, "массивы CLK и DIO разной длины")
    ticks: list[tuple[int, int, int]] = []
    for i in range(n):
        for k in range(7, -1, -1):
            ticks.append((
                (clk[i] >> k) & 1,
                (dio[i] >> k) & 1,
                0,
            ))
    require(len(ticks) == TOTAL_TICKS,
            f"в массивах {len(ticks)} тактов, а правило STB рассчитано на {TOTAL_TICKS}")
    return [(c, d, stb_for_tick(idx)) for idx, (c, d, _) in enumerate(ticks)]


def decode_frames(ticks):
    """Обратный декодер: кадры по STB, биты по фронтам CLK, байты LSB-first.

    STB приходит в ticks уже вычисленной по правилу stb_for_tick() (не из
    массива). Перед первым тактом шина в покое: CLK=1, DIO=1, STB=1 (так её
    выставляет GPIO_Init в main.c). Кадр начинается падением STB и
    заканчивается подъёмом STB; внутри кадра каждая пара тактов обязана
    иметь вид (CLK=0, DIO=b), (CLK=1, DIO=b).
    """
    frames: list[dict] = []
    cur = None
    prev_clk, prev_dio, prev_stb = 1, 1, 1

    for idx, (clk, dio, stb) in enumerate(ticks):
        if prev_stb == 1 and stb == 0:
            require(cur is None, f"такт {idx}: новый кадр до закрытия предыдущего")
            cur = {"start": idx, "ticks": []}

        if stb == 0:
            require(cur is not None, f"такт {idx}: STB=0 вне кадра")
            cur["ticks"].append((idx, clk, dio))
        else:
            if prev_stb == 0:
                require(cur is not None, f"такт {idx}: STB поднялся без открытого кадра")
                cur["end"] = idx
                frames.append(cur)
                cur = None
            else:
                require(clk == prev_clk,
                        f"такт {idx}: CLK переключился при STB=1")
            require(clk == 1 and dio == 1,
                    f"такт {idx}: в паузе ожидалось CLK=1, DIO=1, STB=1, "
                    f"получено CLK={clk}, DIO={dio}")

        prev_clk, prev_dio, prev_stb = clk, dio, stb

    require(cur is None, "поток закончился при STB=0: кадр не закрыт")
    require(prev_stb == 1, "поток должен заканчиваться паузой STB=1")

    decoded: list[dict] = []
    for fi, fr in enumerate(frames, 1):
        pairs = fr["ticks"]
        require(len(pairs) > 0, f"кадр {fi}: пустой")
        require(len(pairs) % 2 == 0,
                f"кадр {fi}: число тактов {len(pairs)} не кратно 2")
        bits: list[int] = []
        for j in range(0, len(pairs), 2):
            i0, c0, d0 = pairs[j]
            i1, c1, d1 = pairs[j + 1]
            require(c0 == 0, f"кадр {fi}: такт {i0}: первый такт пары должен быть CLK=0")
            require(c1 == 1, f"кадр {fi}: такт {i1}: второй такт пары должен быть CLK=1")
            require(i1 == i0 + 1, f"кадр {fi}: пара разорвана (такты {i0} и {i1})")
            require(d0 == d1,
                    f"кадр {fi}: DIO изменился между CLK=0 и CLK=1 (такт {i0})")
            bits.append(d0)
        require(len(bits) % 8 == 0, f"кадр {fi}: {len(bits)} бит не кратно 8")
        data: list[int] = []
        for j in range(0, len(bits), 8):
            value = 0
            for k in range(8):
                value |= bits[j + k] << k       # LSB-first
            data.append(value)
        decoded.append({
            "start": fr["start"], "end": fr["end"],
            "ticks": len(pairs), "bits": len(bits), "bytes": data,
        })
    return decoded


def check_protocol(frames, ram, text: str):
    """Смысловая проверка кадров, команд, RAM и восстановленного текста."""
    require(len(frames) == 3,
            f"ожидалось 3 кадра (0x40; 0xC0+16; 0x8F), получено {len(frames)}")
    f1, f2, f3 = frames

    # --- кадр 1: команда данных 0x40 ---
    require(f1["bytes"] == [0x40],
            f"кадр 1: ожидалось [0x40], получено [{fmt(f1['bytes'])}]")
    v = f1["bytes"][0]
    require((v & 0xC0) == 0x40, "0x40: B7B6=01 (команда данных)")
    require((v & 0x30) == 0, "0x40: B5B4=00 (не используются, заполняются нулями)")
    require((v & 0x0C) == 0, "0x40: B3B2=00 (обычный режим; автоинкремент адреса)")
    require((v & 0x03) == 0, "0x40: B1B0=00 (запись данных в display RAM)")

    # --- кадр 2: адрес 0xC0 + 16 байт ---
    require(len(f2["bytes"]) == 1 + RAM_BYTES,
            f"кадр 2: ожидалось 17 байт (адрес + 16 RAM), "
            f"получено {len(f2['bytes'])}")
    addr = f2["bytes"][0]
    require((addr & 0xF0) == 0xC0,
            f"адресная команда: ожидалось 0xC0..0xCF, получено 0x{addr:02X}")
    require((addr & 0x0F) == 0x00,
            f"стартовый адрес: ожидалось 0xC0 (адрес 0x00), получено 0x{addr:02X}")
    data = f2["bytes"][1:]
    require(data == ram,
            "содержимое 16 байт display RAM не совпало с ожидаемым:\n"
            f"  получено:  {fmt(data)}\n"
            f"  ожидалось: {fmt(ram)}")

    # --- кадр 3: управление индикатором 0x8F ---
    require(f3["bytes"] == [0x8F],
            f"кадр 3: ожидалось [0x8F], получено [{fmt(f3['bytes'])}]")
    ctrl = f3["bytes"][0]
    require((ctrl & 0xC0) == 0x80, "0x8F: B7B6=10 (команда управления индикатором)")
    require((ctrl & 0x30) == 0, "0x8F: B5B4=00")
    require((ctrl & 0x08) != 0, "0x8F: B3=1 (индикатор включён)")
    require((ctrl & 0x07) == 0x07, "0x8F: B2..B0=111 (макс. яркость, 14/16)")

    # --- сегментные и LED-байты ---
    seg_bytes = data[0::2]
    led_bytes = data[1::2]
    require(len(seg_bytes) == DIGITS and len(led_bytes) == DIGITS,
            "в RAM должно быть 8 сегментных и 8 LED-байт")

    decoded = "".join(SEG_INV.get(b, "?") for b in seg_bytes)
    require("?" not in decoded,
            f"сегментный байт не соответствует цифре: {fmt(seg_bytes)}")
    require(decoded == text,
            f"декодирован текст {decoded!r}, ожидался {text!r}")
    require(all(b == 0x00 for b in led_bytes),
            f"LED-байты должны быть 0x00, получено {fmt(led_bytes)}")

    full = [0x40, 0xC0] + ram + [0x8F]
    got = f1["bytes"] + f2["bytes"] + f3["bytes"]
    require(got == full,
            "полный поток протокольных байт не совпал:\n"
            f"  получено:  {fmt(got)}\n"
            f"  ожидалось: {fmt(full)}")
    return seg_bytes, led_bytes, decoded, full


def measure_timing(ticks, frames, tick_us: float) -> dict:
    """Измерить тайминги по тактам (модель: один такт = tick_us мкс)."""
    n = len(ticks)
    low_runs: list[float] = []
    high_runs: list[float] = []
    for f in frames:
        i = f["start"]
        while i < f["end"]:
            level = ticks[i][0]
            j = i
            while j < f["end"] and ticks[j][0] == level:
                j += 1
            (high_runs if level else low_runs).append((j - i) * tick_us)
            i = j

    # tSETUP / tHOLD относительно каждого фронта CLK внутри кадра.
    setup: list[float] = []
    hold: list[float] = []
    for i in range(1, n):
        if (ticks[i - 1][2] == 0 and ticks[i][2] == 0
                and ticks[i - 1][0] == 0 and ticks[i][0] == 1):
            k = i - 1
            while k > 0 and ticks[k - 1][1] == ticks[k][1]:
                k -= 1
            setup.append((i - k) * tick_us)
            k = i
            while k + 1 < n and ticks[k + 1][1] == ticks[k][1]:
                k += 1
            hold.append((k + 1 - i) * tick_us)

    stb_low = [(f["end"] - f["start"]) * tick_us for f in frames]
    clk_to_stb: list[float] = []
    for f in frames:
        last_rise = None
        for i in range(f["start"] + 1, f["end"]):
            if ticks[i - 1][0] == 0 and ticks[i][0] == 1:
                last_rise = i
        require(last_rise is not None, "в кадре не найден фронт CLK")
        clk_to_stb.append((f["end"] - last_rise) * tick_us)

    gaps = [(frames[k + 1]["start"] - frames[k]["end"]) * tick_us
            for k in range(len(frames) - 1)]
    tail = (n - frames[-1]["end"]) * tick_us
    pairs = min(len(low_runs), len(high_runs))
    require(pairs > 0, "не найдено ни одной пары CLK=0/CLK=1")
    period = min(low_runs[i] + high_runs[i] for i in range(pairs))
    return {
        "clk_low_min": min(low_runs),
        "clk_high_min": min(high_runs),
        "clk_period_min": period,
        "freq_max_hz": 1e6 / period,
        "setup_min": min(setup),
        "hold_min": min(hold),
        "stb_low_min": min(stb_low),
        "clk_to_stb_min": min(clk_to_stb),
        "gaps": gaps,
        "tail": tail,
        "rising_edges": len(setup),
    }


def c_array(name: str, values, per_line: int = 8) -> str:
    lines = [f"static const uint8_t {name}[SEQ_LEN] =", "{"]
    for i in range(0, len(values), per_line):
        chunk = ", ".join(f"0x{v:02X}" for v in values[i:i + per_line])
        tail = "," if i + per_line < len(values) else ""
        lines.append(f"    {chunk}{tail}")
    lines.append("};")
    return "\n".join(lines)


def make_arrays_h(clk, dio, tick_us: float) -> str:
    ram_hex = fmt(expected_ram(TEXT))
    return f"""/* ============================================================================
 * arrays.h — ЛР3 «РФБС», вариант 9: TM1638, вывод «{TEXT}»
 * Сгенерировано verify.py; вручную не редактировать.
 *
 * Две основные битовые последовательности (два массива):
 *   clk_seq — уровни линии CLK, dio_seq — уровни линии DIO.
 * Один бит массива = один такт (TICK); первый такт — старший бит (0x80)
 * первого байта. Каждый бит протокола занимает два такта: CLK=0, затем
 * CLK=1; байты передаются LSB-first.
 *
 * STB — служебная линия кадров (активный низкий уровень); в массивы она
 * не входит и формируется в main.c функцией stb_level() по номеру такта:
 *   STB=0: такты 0..15 (кадр 0x40), 18..289 (0xC0 + 16 байт), 292..307 (0x8F);
 *   STB=1: такты 16,17, 290,291, 308..311 (паузы между кадрами и хвост).
 *
 * Протокол (байты LSB-first; DIO запоминается по фронту CLK):
 *   кадр 1: STB=0 [0x40] STB=1
 *   кадр 2: STB=0 [0xC0, 16 байт display RAM] STB=1
 *   кадр 3: STB=0 [0x8F] STB=1
 *
 * 16 байт display RAM (0xC0..0xCF):
 *   {ram_hex}
 *   чётные адреса (0xC0,0xC2,...,0xCE) — сегменты GRID1..GRID8 (a..g,dp);
 *   нечётные адреса (0xC1,0xC3,...,0xCF) — SEG9/SEG10/LED = 0x00.
 *
 * Всего {len(clk)} байт ({len(clk) * 8} тактов) в каждом массиве; такт = {tick_us:g} мкс.
 * ========================================================================== */
#ifndef TM1638_ARRAYS_H
#define TM1638_ARRAYS_H

#include <stdint.h>

#define SEQ_LEN {len(clk)}U

{c_array("clk_seq", clk)}

{c_array("dio_seq", dio)}

#endif /* TM1638_ARRAYS_H */
"""


def main() -> None:
    try:
        sys.stdout.reconfigure(encoding="utf-8")
    except Exception:
        pass

    tick_us, pause_us, main_ranges = read_main_defines()

    out("=" * 78)
    out("ЛР3 «РФБС», вариант 9 — TM1638, вывод «20262026»: генератор и декодер")
    out("=" * 78)
    out(f"Такт массива (PERIOD_US): {tick_us:g} мкс; "
        f"пауза между проходами (REPEAT_PAUSE_US): {pause_us:g} мкс")
    out("(PERIOD_US и REPEAT_PAUSE_US взяты из main.c; при отсутствии main.c — значения по умолчанию)")
    ranges_txt = ", ".join(f"{lo}..{hi}" for lo, hi in STB_LOW_RANGES)
    if main_ranges is not None:
        require(main_ranges == STB_LOW_RANGES,
                f"диапазоны STB в main.c {main_ranges} не совпадают с verify.py {STB_LOW_RANGES}")
        out(f"Диапазоны STB из main.c (stb_level) совпадают с моделью: {ranges_txt}")
    else:
        out(f"Диапазоны STB в main.c не найдены — используется правило по умолчанию: {ranges_txt}")
    out()

    # ------------------------------------------------------------------ 1
    ticks, gen_frames, ram = build_stream(TEXT)
    clk = pack_line(ticks, 0)
    dio = pack_line(ticks, 1)
    stb_bits = [stb_for_tick(i) for i in range(len(ticks))]
    stb_hex = fmt(pack_bits(stb_bits))
    inner = sum(f["end"] - f["start"] for f in gen_frames)
    idle = len(ticks) - inner

    # Правило STB должно в точности соответствовать кадрам и паузам потока.
    require(len(ticks) == TOTAL_TICKS,
            f"сгенерировано {len(ticks)} тактов, ожидалось {TOTAL_TICKS}")
    require(len(gen_frames) == len(STB_LOW_RANGES),
            "число кадров не совпадает с числом диапазонов STB")
    for (lo, hi), f in zip(STB_LOW_RANGES, gen_frames):
        require(f["start"] == lo and f["end"] - 1 == hi,
                f"диапазон STB {lo}..{hi} не совпадает с кадром "
                f"{f['start']}..{f['end'] - 1}")
    for idx, (c, d) in enumerate(ticks):
        if stb_bits[idx] == 1:
            require((c, d) == IDLE_TICK,
                    f"такт {idx}: вне кадра STB=1, но CLK={c}, DIO={d} (ожидалось 1,1)")

    out("1. ГЕНЕРАТОР (две основные последовательности CLK и DIO)")
    out(f"  Протокольных байт: 19 (0x40 | 0xC0 + 16 байт | 0x8F)")
    out(f"  Биты протокола: 19 x 8 = 152; тактов на бит: 2; "
        f"тактов внутри кадров: {inner}")
    out(f"  Пауз STB=1: {idle} тактов; всего тактов: {len(ticks)}; "
        f"байт в каждом из двух массивов: {len(clk)}")
    out(f"  Длительность одного прохода по массивам: "
        f"{len(ticks) * tick_us:g} мкс + пауза {pause_us:g} мкс")
    out()
    out("  STB — служебная линия кадров; в массивы не входит и формируется в main.c")
    out("  функцией stb_level(tick) по номеру такта:")
    out(f"    STB=0: {ranges_txt}; STB=1: 16,17, 290,291, 308..311")
    out(f"    Контроль: если упаковать вычисленную STB в 39 байт, получится: {stb_hex}")
    out("    (это те же байты, что давал проверенный ранее массив stb_seq; в коде их больше нет)")
    out()
    out("  Кадры (логически):")
    for idx, f in enumerate(gen_frames, 1):
        out(f"    {idx}) {f['title']}")
        out(f"       байты: {fmt(f['bytes'])}")
        out(f"       бит: {len(f['bytes']) * 8}, тактов: "
            f"{f['end'] - f['start']} ({f['end'] - f['start']} x PERIOD_US), "
            f"STB=0 на тактах {f['start']}..{f['end'] - 1}")
    out()
    out("  Два C-массива (упаковка: первый такт — бит 7 байта 0):")
    out(c_array("clk_seq", clk))
    out()
    out(c_array("dio_seq", dio))
    out()

    # ------------------------------------------------------------------ 2
    out("2. ОБРАТНЫЙ РАЗБОР ТОЛЬКО ИЗ ДВУХ МАССИВОВ CLK/DIO + ПРАВИЛО STB")
    ticks2 = expand_arrays(clk, dio)   # STB подставляется правилом stb_for_tick()
    require(len(ticks2) == len(ticks), "распаковано не то число тактов")
    require([(c, d) for c, d, _ in ticks2] == ticks,
            "распаковка CLK/DIO не совпала с исходными тактами")
    require([t[2] for t in ticks2] == stb_bits,
            "STB, восстановленная правилом, не совпала с рассчитанной STB")
    out("  STB для разбора взята из правила по номеру такта (stb_for_tick), а не из массива.")
    frames = decode_frames(ticks2)
    seg_bytes, led_bytes, decoded_text, full = check_protocol(frames, ram, TEXT)

    out(f"  Найдено кадров: {len(frames)}; фронтов CLK (бит): "
        f"{sum(f['bits'] for f in frames)}")
    for idx, f in enumerate(frames, 1):
        out(f"    кадр {idx}: STB=0 на тактах {f['start']}..{f['end'] - 1}, "
            f"{f['bits']} бит, {f['ticks']} тактов, "
            f"{f['ticks'] * tick_us:g} мкс; байты: {fmt(f['bytes'])}")
    out()
    out(f"  Восстановленный поток (19 байт): {fmt(full)}")
    out(f"  Ожидалось:                        {fmt([0x40, 0xC0] + ram + [0x8F])}")
    out("  Совпадение: ДА")
    out()
    out("  Разбор 16 байт display RAM (0xC0..0xCF), записанных с 0xC0:")
    out("    GRID | адрес сегм. | сегм. байт | знак | адрес LED | LED-байт")
    for i in range(DIGITS):
        out(f"    {i + 1:>4} | 0x{0xC0 + 2 * i:02X}      | 0x{seg_bytes[i]:02X}      | "
            f"'{decoded_text[i]}'   | 0x{0xC1 + 2 * i:02X}     | 0x{led_bytes[i]:02X}")
    out()
    out("  Сверка с требуемыми байтами:")
    want_seg = [SEG[ch] for ch in TEXT]
    require(seg_bytes == want_seg,
            f"сегментные байты {fmt(seg_bytes)} != {fmt(want_seg)}")
    require(led_bytes == [0x00] * 8, "LED-байты не все нулевые")
    out(f"    сегментные байты (0xC0,0xC2,...,0xCE): {fmt(seg_bytes)} — совпадают")
    out(f"    LED-байты (0xC1,0xC3,...,0xCF):         {fmt(led_bytes)} — совпадают (00 x8)")
    out(f"    чётные адреса дают текст: «{decoded_text}» — совпадает с «{TEXT}»")
    out()
    out("  Почему 8 сегментных байт нельзя писать подряд (даташит TM1638 V2.2, §VI, рис. 2):")
    naive = [0x5B, 0x3F, 0x5B, 0x7D, 0x5B, 0x3F, 0x5B, 0x7D, 0, 0, 0, 0, 0, 0, 0, 0]
    naive_digits = "".join(SEG_INV.get(b, " ") for b in naive[0::2])
    out("    если записать подряд 5B 3F 5B 7D 5B 3F 5B 7D 00 x8, то в RAM ляжет:")
    out(f"      0xC0..0xC7: {fmt(naive[0:8])}   0xC8..0xCF: {fmt(naive[8:16])}")
    out(f"      чётные адреса (сегменты): {fmt(naive[0::2])} -> «{naive_digits}»")
    out(f"      нечётные адреса (LED):    {fmt(naive[1::2])} -> часть LED включена")
    out("    т. е. вместо «20262026» получились бы «2222    » и зажжённые LED.")
    out("    Поэтому правильный поток — с чередованием: сегмент, 0x00, сегмент, 0x00, ...")
    out()

    # ------------------------------------------------------------------ 3
    out("3. ТАЙМИНГИ (модель: такт = PERIOD_US, STB — по правилу; пределы — даташит TM1638 V2.2)")
    m = measure_timing(ticks2, frames, tick_us)
    rows = [
        ("PWCLK, CLK=0 (мин.)", m["clk_low_min"], ">=", LIMIT_CLK_PULSE_US),
        ("PWCLK, CLK=1 (мин.)", m["clk_high_min"], ">=", LIMIT_CLK_PULSE_US),
        ("tWAIT, CLK↑→CLK↓ (мин.)", m["clk_high_min"], ">=", LIMIT_WAIT_US),
        ("tSETUP, DIO→CLK↑ (мин.)", m["setup_min"], ">=", LIMIT_SETUP_US),
        ("tHOLD, CLK↑→DIO (мин.)", m["hold_min"], ">=", LIMIT_HOLD_US),
        ("PWSTB, STB=0 (мин.)", m["stb_low_min"], ">=", LIMIT_STB_PULSE_US),
        ("tCLK, CLK↑→STB↑ (мин.)", m["clk_to_stb_min"], ">=", LIMIT_CLK_TO_STB_US),
    ]
    for name, value, op, limit in rows:
        require(value >= limit, f"{name}: {value:g} мкс < {limit:g} мкс")
        out(f"  {name:<28} {value:8.3f} мкс  {op} {limit:g} мкс  — OK")
    require(m["freq_max_hz"] <= LIMIT_FREQ_HZ,
            f"Fmax: {m['freq_max_hz']:g} Гц > {LIMIT_FREQ_HZ:g} Гц")
    out(f"  {'Период CLK (мин.)':<28} {m['clk_period_min']:8.3f} мкс  "
        f"(Fmax = {m['freq_max_hz'] / 1000:g} кГц <= {LIMIT_FREQ_HZ / 1000:g} кГц) — OK")
    out(f"  {'Фронтов CLK проверено':<28} {m['rising_edges']}")
    out(f"  {'Паузы STB=1 между кадрами':<28} "
        + ", ".join(f"{g:g} мкс" for g in m["gaps"])
        + f"; хвост {m['tail']:g} мкс; между проходами + {pause_us:g} мкс")
    out("  STB=1, пока CLK переключается: нет (в паузах CLK=1, DIO=1, STB=1)")
    out()
    out("ИТОГ: ВСЕ ПРОВЕРКИ ПРОЙДЕНЫ")
    out("  (это моделирование/расчёт; на реальном индикаторе не проверялось)")

    # ------------------------------------------------------------------ files
    path = HERE / "arrays.h"
    old = path.read_text(encoding="utf-8") if path.exists() else None
    new = make_arrays_h(clk, dio, tick_us)
    path.write_text(new, encoding="utf-8", newline="\n")
    state = "создан" if old is None else ("не изменился" if old == new else "обновлён")
    out()
    out(f"arrays.h: {state}; {len(clk)} байт x 2 массива (clk_seq, dio_seq); "
        f"STB формируется в main.c (stb_level)")

    report = HERE / "verification_report.txt"
    report.write_text("\n".join(LINES) + "\n", encoding="utf-8", newline="\n")
    print(f"Отчёт: {report}")


if __name__ == "__main__":
    try:
        main()
    except VerifyError as exc:
        print()
        print("ОШИБКА ПРОВЕРКИ: " + str(exc))
        sys.exit(1)
