#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
ЛР4, вариант 9 — медианный фильтр (окно 3).

Скрипт берёт результаты C-программ и собирает артефакты отчёта:
    data/input.csv     — index,ideal,corrupted     (gen_sine.exe)
    data/filtered.csv  — index,corrupted,filtered  (filter.exe)
    data/sine.csv      — index,ideal,corrupted,filtered
    data/verification.json
    sine_filtered.xlsx — таблица 100 отсчётов + ScatterChart + лист «Проверка»
    plot.png           — 1600×900, три кривые (Pillow + numpy, без matplotlib)

Запуск:  python scripts/make_artifacts.py
"""
from __future__ import annotations

import csv
import json
import math
import platform
import statistics
from pathlib import Path

import numpy as np
import openpyxl
from PIL import Image, ImageDraw, ImageFont
from openpyxl import Workbook, load_workbook
from openpyxl.chart import Reference, ScatterChart, Series
from openpyxl.chart.axis import ChartLines
from openpyxl.chart.marker import Marker
from openpyxl.chart.shapes import GraphicalProperties
from openpyxl.chart.text import RichText
from openpyxl.drawing.line import LineProperties
from openpyxl.drawing.text import (
    CharacterProperties,
    Font as DrawingFont,
    Paragraph,
    ParagraphProperties,
)
from openpyxl.styles import Alignment, Border, Font, PatternFill, Side

LAB = Path(__file__).resolve().parent.parent
DATA = LAB / "data"

# --- Параметры варианта 9 ---------------------------------------------------
N = 100
AMPLITUDE = 100.0
OFFSET = 100.0
NOISE = 10.0
WINDOW = 3
VARIANT = 9
TOL = 1e-6

# --- Палитра ----------------------------------------------------------------
NAVY = "1F4E79"
BLUE = "2F5597"
LIGHT_BLUE = "DCE6F1"
BAND = "F7F9FC"
GRID_C = "D6DEE8"
RED_FILL = "FDE8E7"
RED_TEXT = "9C0006"
YELLOW_FILL = "FFF2CC"
YELLOW_TEXT = "7F6000"
TEXT = "1F2D3D"
MUTED = "5B6B7F"
CALIBRI = "Calibri"

IDEAL_COLOR = "1F4E79"
CORRUPTED_COLOR = "D1495B"
FILTERED_COLOR = "1B8A5A"


# ============================================================================
# 1. Чтение и проверка данных
# ============================================================================
def read_csv(path: Path):
    with path.open("r", encoding="utf-8-sig", newline="") as fh:
        reader = csv.DictReader(fh)
        fields = list(reader.fieldnames or [])
        rows = list(reader)
    return fields, rows


def compute():
    f_in, rows_in = read_csv(DATA / "input.csv")
    f_out, rows_out = read_csv(DATA / "filtered.csv")

    assert f_in == ["index", "ideal", "corrupted"], f"input.csv header: {f_in}"
    assert f_out == ["index", "corrupted", "filtered"], f"filtered.csv header: {f_out}"
    assert len(rows_in) == N, f"input.csv rows: {len(rows_in)}"
    assert len(rows_out) == N, f"filtered.csv rows: {len(rows_out)}"

    idx_in = [int(r["index"]) for r in rows_in]
    idx_out = [int(r["index"]) for r in rows_out]
    ideal = [float(r["ideal"]) for r in rows_in]
    corrupted = [float(r["corrupted"]) for r in rows_in]
    corrupted_out = [float(r["corrupted"]) for r in rows_out]
    filtered = [float(r["filtered"]) for r in rows_out]

    assert idx_in == list(range(N)), "input indices must be 0..99"
    assert idx_out == list(range(N)), "output indices must be 0..99"
    assert max(abs(a - b) for a, b in zip(corrupted, corrupted_out)) <= TOL, \
        "filtered.csv must contain the same corrupted samples as input.csv"

    # ideal[i] = 100 + 100*sin(2*pi*i/100)
    ideal_formula_dev = max(
        abs(ideal[i] - (OFFSET + AMPLITUDE * math.sin(2.0 * math.pi * i / N)))
        for i in range(N)
    )
    assert ideal_formula_dev <= TOL, f"ideal formula deviation {ideal_formula_dev}"

    # Шаблон искажения: чётные — без изменений; i%4==1 -> +10; i%4==3 -> -10.
    for i in range(N):
        if i % 2 == 0:
            expected = ideal[i]
        elif i % 4 == 1:
            expected = ideal[i] + NOISE
        else:
            expected = ideal[i] - NOISE
        assert abs(corrupted[i] - expected) <= TOL, f"corruption pattern at i={i}"

    # Независимая реализация медианного фильтра (numpy), края — повтор крайнего.
    ext = [corrupted[0], *corrupted, corrupted[-1]]
    reference = [float(np.median(ext[i:i + WINDOW])) for i in range(N)]
    ref_diff = max(abs(a - b) for a, b in zip(reference, filtered))
    assert ref_diff <= TOL, f"C output vs numpy median: max diff {ref_diff}"

    # Явная проверка краевых окон: [x0, x0, x1] и [xN-2, xN-1, xN-1].
    left_ref = float(np.median([corrupted[0], corrupted[0], corrupted[1]]))
    right_ref = float(np.median([corrupted[-2], corrupted[-1], corrupted[-1]]))
    edge_ok = abs(filtered[0] - left_ref) <= TOL and abs(filtered[-1] - right_ref) <= TOL
    assert edge_ok, "edge replication check failed"

    e_corr = [abs(c - v) for c, v in zip(corrupted, ideal)]
    e_filt = [abs(f - v) for f, v in zip(filtered, ideal)]
    odd = list(range(1, N, 2))

    improved = [i for i in odd if e_filt[i] < e_corr[i] - 1e-9]
    unchanged = [i for i in odd if abs(e_filt[i] - e_corr[i]) <= 1e-9]
    worsened = [i for i in odd if e_filt[i] > e_corr[i] + 1e-9]
    feq_ideal = [i for i in range(N) if e_filt[i] <= TOL]
    feq_corr = [i for i in range(N) if abs(filtered[i] - corrupted[i]) <= TOL]
    replaced = [i for i in range(N) if abs(filtered[i] - corrupted[i]) > TOL]
    max_e_filt = max(e_filt)
    max_e_filt_idx = [i for i, e in enumerate(e_filt) if abs(e - max_e_filt) <= 1e-9]
    max_e_filt_nonlast = max(e_filt[:-1])

    # На нечётных (искажённых) i, кроме крайнего i=99, медиана равна одному
    # из соседних чётных (неискажённых) ideal-отсчётов.
    odd_neighbor = [
        i for i in range(1, N - 1, 2)
        if min(abs(filtered[i] - ideal[i - 1]), abs(filtered[i] - ideal[i + 1])) <= TOL
    ]

    metrics = {
        "n": N,
        "corrupted_count": sum(1 for e in e_corr if e > 1e-9),
        "corrupted_plus_count": sum(
            1 for i in odd if corrupted[i] - ideal[i] > 0
        ),
        "corrupted_minus_count": sum(
            1 for i in odd if corrupted[i] - ideal[i] < 0
        ),
        "max_abs_error_corrupted": round(max(e_corr), 6),
        "max_abs_error_filtered": round(max_e_filt, 6),
        "max_abs_error_filtered_indices": max_e_filt_idx,
        "max_abs_error_filtered_excluding_last": round(max_e_filt_nonlast, 6),
        "mean_abs_error_corrupted": round(statistics.fmean(e_corr), 6),
        "mean_abs_error_filtered": round(statistics.fmean(e_filt), 6),
        "rmse_corrupted": round(math.sqrt(statistics.fmean(x * x for x in e_corr)), 6),
        "rmse_filtered": round(math.sqrt(statistics.fmean(x * x for x in e_filt)), 6),
        "odd_error_reduced_count": len(improved),
        "odd_error_unchanged_count": len(unchanged),
        "odd_error_unchanged_indices": unchanged,
        "odd_error_increased_count": len(worsened),
        "filtered_equals_ideal_count": len(feq_ideal),
        "filtered_equals_ideal_indices": feq_ideal,
        "filtered_equals_corrupted_count": len(feq_corr),
        "filtered_equals_corrupted_indices": feq_corr,
        "corrupted_replaced_count": len(replaced),
        "filtered_odd_equals_adjacent_ideal_count": len(odd_neighbor),
        "unique_filtered_count": len({round(v, 6) for v in filtered}),
        "ideal_range": [round(min(ideal), 6), round(max(ideal), 6)],
        "corrupted_range": [round(min(corrupted), 6), round(max(corrupted), 6)],
        "filtered_range": [round(min(filtered), 6), round(max(filtered), 6)],
        "ideal_formula_max_abs_deviation": ideal_formula_dev,
        "reference_median_max_abs_diff": ref_diff,
    }

    return {
        "ideal": ideal,
        "corrupted": corrupted,
        "filtered": filtered,
        "metrics": metrics,
    }


def write_sine_csv(ideal, corrupted, filtered):
    with (DATA / "sine.csv").open("w", encoding="utf-8", newline="") as fh:
        writer = csv.writer(fh, lineterminator="\n")
        writer.writerow(["index", "ideal", "corrupted", "filtered"])
        for i in range(N):
            writer.writerow([
                i,
                f"{ideal[i]:.6f}",
                f"{corrupted[i]:.6f}",
                f"{filtered[i]:.6f}",
            ])


# ============================================================================
# 2. Excel: таблица + встроенная диаграмма + лист «Проверка»
# ============================================================================
def _thin_border():
    thin = Side(style="thin", color=GRID_C)
    return Border(left=thin, right=thin, top=thin, bottom=thin)


def _chart_char(size: int, color: str, bold: bool = False) -> CharacterProperties:
    return CharacterProperties(
        sz=size,
        b=bold,
        solidFill=color,
        latin=DrawingFont(typeface=CALIBRI),
    )


def _chart_para(size: int, color: str, bold: bool = False) -> ParagraphProperties:
    return ParagraphProperties(defRPr=_chart_char(size, color, bold))


def _style_axis_title(axis, size: int = 1000, color: str = "33465C") -> None:
    if axis.title is not None and axis.title.tx is not None and axis.title.tx.rich is not None:
        for paragraph in axis.title.tx.rich.p:
            paragraph.pPr = _chart_para(size, color, True)


def add_main_sheet(wb: Workbook, ideal, corrupted, filtered, metrics):
    ws = wb.active
    ws.title = "Медианный фильтр"
    ws.sheet_view.showGridLines = False
    ws.sheet_view.zoomScale = 90
    ws.sheet_properties.tabColor = NAVY

    border = _thin_border()
    for col, width in {"A": 7.5, "B": 21.5, "C": 23.5, "D": 23.5}.items():
        ws.column_dimensions[col].width = width

    # --- Заголовок ---
    ws.merge_cells("A1:D1")
    c = ws["A1"]
    c.value = f"Лабораторная работа №4 — медианный фильтр (вариант {VARIANT})"
    c.font = Font(name=CALIBRI, size=14, bold=True, color="FFFFFF")
    c.fill = PatternFill("solid", fgColor=NAVY)
    c.alignment = Alignment(horizontal="left", vertical="center", indent=1)
    ws.row_dimensions[1].height = 32

    ws.merge_cells("A2:D2")
    c = ws["A2"]
    c.value = ("N = 100, A = 100, смещение 100 · ошибка ±10 у нечётных i · "
               "окно 3 · края — повтор крайнего отсчёта")
    c.font = Font(name=CALIBRI, size=9, italic=True, color="2F4B6E")
    c.fill = PatternFill("solid", fgColor=LIGHT_BLUE)
    c.alignment = Alignment(horizontal="left", vertical="center", indent=1, shrink_to_fit=True)
    ws.row_dimensions[2].height = 22

    # --- Шапка таблицы ---
    headers = ["i", "Исходные (ideal)", "Испорченные (corrupted)", "Обработанные (filtered)"]
    for col, title in enumerate(headers, start=1):
        cell = ws.cell(row=3, column=col, value=title)
        cell.font = Font(name=CALIBRI, size=11, bold=True, color="FFFFFF")
        cell.fill = PatternFill("solid", fgColor=BLUE)
        cell.alignment = Alignment(horizontal="center", vertical="center", wrap_text=True)
        cell.border = border
    ws.row_dimensions[3].height = 32

    # --- 100 строк данных ---
    first_row = 4
    for i in range(N):
        row = first_row + i
        ws.row_dimensions[row].height = 16
        band = BAND if i % 2 == 1 else "FFFFFF"
        for col, value in ((1, i), (2, ideal[i]), (3, corrupted[i]), (4, filtered[i])):
            cell = ws.cell(row=row, column=col, value=value)
            cell.font = Font(name=CALIBRI, size=10, color=TEXT)
            cell.border = border
            cell.fill = PatternFill("solid", fgColor=band)
            if col == 1:
                cell.alignment = Alignment(horizontal="center", vertical="center")
            else:
                cell.alignment = Alignment(horizontal="right", vertical="center", indent=1)
                cell.number_format = "0.00"
        if i % 2 == 1:
            cell = ws.cell(row=row, column=3)
            cell.fill = PatternFill("solid", fgColor=RED_FILL)
            cell.font = Font(name=CALIBRI, size=10, color=RED_TEXT)

    # Крайний отсчёт i=99: фильтр сохранил искажённое значение.
    edge_row = first_row + N - 1
    cell = ws.cell(row=edge_row, column=4)
    cell.fill = PatternFill("solid", fgColor=YELLOW_FILL)
    cell.font = Font(name=CALIBRI, size=10, bold=True, color=YELLOW_TEXT)

    # --- Примечание под таблицей ---
    ws.merge_cells("A105:D105")
    c = ws["A105"]
    c.value = ("Красным выделены искажённые отсчёты (нечётные i). Жёлтым — i = 99: крайний отсчёт, "
               "окно [x98, x99, x99], поэтому искажённое значение сохраняется (ошибка −10.00).")
    c.font = Font(name=CALIBRI, size=9, italic=True, color=MUTED)
    c.fill = PatternFill("solid", fgColor="FFFFFF")
    c.alignment = Alignment(horizontal="left", vertical="center", wrap_text=True, indent=1)
    ws.row_dimensions[105].height = 30

    # --- Диаграмма ScatterChart: три ряда ---
    x_ref = Reference(ws, min_col=1, min_row=first_row, max_row=first_row + N - 1)
    chart = ScatterChart()
    chart.title = "Медианная фильтрация синусоиды (окно 3)"
    chart.scatterStyle = "lineMarker"
    chart.height = 12.0
    chart.width = 23.0
    chart.roundedCorners = False
    # Прозрачная область диаграммы без внешней рамки — аккуратно на листе
    # и без «лишней» рамки при печати.
    chart.graphical_properties = GraphicalProperties(
        noFill=True, ln=LineProperties(noFill=True)
    )
    chart.legend.position = "b"
    chart.legend.overlay = False

    series_spec = (
        (2, "Исходные (ideal)", IDEAL_COLOR, 2.5, "none", None),
        (3, "Испорченные (corrupted)", CORRUPTED_COLOR, 1.25, "circle", 3),
        (4, "Обработанные (filtered)", FILTERED_COLOR, 2.5, "none", None),
    )
    for col, label, color, width_pt, symbol, marker_size in series_spec:
        y_ref = Reference(ws, min_col=col, min_row=first_row, max_row=first_row + N - 1)
        series = Series(y_ref, x_ref, title=label)
        series.spPr = GraphicalProperties(
            ln=LineProperties(solidFill=color, w=int(width_pt * 12700), cap="rnd")
        )
        if symbol == "none":
            series.marker = Marker(symbol="none")
        else:
            series.marker = Marker(
                symbol=symbol,
                size=marker_size,
                spPr=GraphicalProperties(
                    solidFill=color,
                    ln=LineProperties(solidFill="FFFFFF", w=9525),
                ),
            )
        series.smooth = False
        chart.series.append(series)

    chart.x_axis.title = "Номер отсчёта i"
    chart.y_axis.title = "Значение, отн. ед."
    chart.x_axis.delete = False
    chart.y_axis.delete = False
    chart.x_axis.scaling.min = 0
    chart.x_axis.scaling.max = 100
    chart.x_axis.majorUnit = 10
    chart.y_axis.scaling.min = -20
    chart.y_axis.scaling.max = 220
    chart.y_axis.majorUnit = 20
    chart.x_axis.number_format = "0"
    chart.y_axis.number_format = "0"
    chart.x_axis.majorTickMark = "out"
    chart.y_axis.majorTickMark = "out"
    chart.x_axis.majorGridlines = None
    chart.y_axis.majorGridlines = ChartLines(
        spPr=GraphicalProperties(
            ln=LineProperties(solidFill="E3E8EF", w=9525)
        )
    )
    chart.x_axis.spPr = GraphicalProperties(
        ln=LineProperties(solidFill="8A99AD", w=12700)
    )
    chart.y_axis.spPr = GraphicalProperties(
        ln=LineProperties(solidFill="8A99AD", w=12700)
    )

    # Шрифты диаграммы
    chart.title.tx.rich.p[0].pPr = _chart_para(1400, NAVY, True)
    _style_axis_title(chart.x_axis)
    _style_axis_title(chart.y_axis)
    chart.x_axis.txPr = RichText(p=[Paragraph(pPr=_chart_para(900, "4B5B70"))])
    chart.y_axis.txPr = RichText(p=[Paragraph(pPr=_chart_para(900, "4B5B70"))])
    chart.legend.txPr = RichText(p=[Paragraph(pPr=_chart_para(900, "33465C"))])

    ws.add_chart(chart, "F4")

    # --- Блок ключевых результатов под диаграммой ---
    ws.merge_cells("F29:M29")
    c = ws["F29"]
    c.value = "Ключевые результаты расчёта"
    c.font = Font(name=CALIBRI, size=11, bold=True, color=NAVY)
    c.fill = PatternFill("solid", fgColor=LIGHT_BLUE)
    c.alignment = Alignment(horizontal="left", vertical="center", indent=1)
    ws.row_dimensions[29].height = 22

    m = metrics
    lines = [
        f"Искажённых отсчётов: {m['corrupted_count']} из {m['n']} (все нечётные i).",
        f"Ошибка уменьшена у {m['odd_error_reduced_count']} из {m['corrupted_count']} искажённых; "
        f"i = {', '.join(map(str, m['odd_error_unchanged_indices']))} (край) — без изменений.",
        f"Макс. |corrupted − ideal| = {m['max_abs_error_corrupted']:.2f}; "
        f"макс. |filtered − ideal| = {m['max_abs_error_filtered']:.2f} "
        f"(i = {', '.join(map(str, m['max_abs_error_filtered_indices']))}).",
        f"Макс. |filtered − ideal| без края i = 99: "
        f"{m['max_abs_error_filtered_excluding_last']:.2f}.",
        f"Средняя абс. ошибка: {m['mean_abs_error_corrupted']:.2f} → "
        f"{m['mean_abs_error_filtered']:.2f}; RMSE: {m['rmse_corrupted']:.2f} → "
        f"{m['rmse_filtered']:.2f}.",
        f"filtered = ideal в {m['filtered_equals_ideal_count']} точках (все чётные i); "
        f"filtered = corrupted в {m['filtered_equals_corrupted_count']} точках.",
        "Окно 3; края — повтор крайнего отсчёта. Полный расчёт — summary.md.",
    ]
    for k, text in enumerate(lines):
        row = 30 + k
        ws.merge_cells(start_row=row, start_column=6, end_row=row, end_column=13)
        c = ws.cell(row=row, column=6, value=text)
        c.font = Font(name=CALIBRI, size=10, color=TEXT)
        c.fill = PatternFill("solid", fgColor=BAND)
        c.alignment = Alignment(horizontal="left", vertical="center", indent=1)
        ws.row_dimensions[row].height = 18

    # --- Параметры листа ---
    ws.freeze_panes = "A4"
    ws.print_title_rows = "1:3"
    ws.print_area = "A1:S105"
    ws.page_setup.orientation = "landscape"
    ws.page_setup.paperSize = ws.PAPERSIZE_A4
    ws.page_setup.fitToWidth = 1
    ws.page_setup.fitToHeight = 0
    ws.sheet_properties.pageSetUpPr.fitToPage = True

    return ws


def add_verification_sheet(wb: Workbook, metrics):
    ws = wb.create_sheet("Проверка")
    ws.sheet_view.showGridLines = False
    ws.sheet_properties.tabColor = "8EA9DB"
    ws.column_dimensions["A"].width = 46
    ws.column_dimensions["B"].width = 92
    border = _thin_border()
    m = metrics

    def merged(row, text, font, fill=None, height=20, align=None):
        ws.merge_cells(start_row=row, start_column=1, end_row=row, end_column=2)
        cell = ws.cell(row=row, column=1, value=text)
        cell.font = font
        if fill:
            cell.fill = PatternFill("solid", fgColor=fill)
        cell.alignment = align or Alignment(horizontal="left", vertical="center", indent=1)
        ws.row_dimensions[row].height = height

    def section(row, text):
        merged(
            row, text,
            Font(name=CALIBRI, size=11, bold=True, color=NAVY),
            fill=LIGHT_BLUE, height=22,
        )

    def kv(row, key, value, mono=False):
        a = ws.cell(row=row, column=1, value=key)
        b = ws.cell(row=row, column=2, value=value)
        a.font = Font(name=CALIBRI, size=10, bold=True, color="2F4B6E")
        a.fill = PatternFill("solid", fgColor="F4F7FB")
        a.alignment = Alignment(horizontal="left", vertical="center", indent=1, wrap_text=True)
        a.border = border
        b.border = border
        b.font = Font(name="Consolas" if mono else CALIBRI, size=9 if mono else 10, color=TEXT)
        b.alignment = Alignment(horizontal="left", vertical="center", indent=1, wrap_text=True)
        ws.row_dimensions[row].height = 19

    def header(row, left, right):
        for col, text in ((1, left), (2, right)):
            cell = ws.cell(row=row, column=col, value=text)
            cell.font = Font(name=CALIBRI, size=10, bold=True, color="FFFFFF")
            cell.fill = PatternFill("solid", fgColor=BLUE)
            cell.alignment = Alignment(horizontal="left", vertical="center", indent=1)
            cell.border = border
        ws.row_dimensions[row].height = 20

    merged(
        1,
        f"ЛР4, вариант {VARIANT} — параметры, проверка и воспроизводимость",
        Font(name=CALIBRI, size=14, bold=True, color="FFFFFF"),
        fill=NAVY, height=30,
    )
    merged(
        2,
        "Все значения получены расчётным путём; физическая проверка не проводилась.",
        Font(name=CALIBRI, size=9, italic=True, color=MUTED),
        height=20,
    )

    section(4, "Параметры расчёта")
    params = [
        ("Число отсчётов N", "100"),
        ("Амплитуда A", "100"),
        ("Смещение", "100"),
        ("Формула ideal[i]", "100 + 100·sin(2πi/N), i = 0…99"),
        ("Модель искажения", "нечётные i: i mod 4 = 1 → +10; i mod 4 = 3 → −10; "
                             "чётные i без изменений"),
        ("Окно медианного фильтра", "3 отсчёта: y[i] = median(x[i−1], x[i], x[i+1])"),
        ("Обработка краёв", "повтор крайнего отсчёта: x[−1] = x[0], x[N] = x[N−1]"),
        ("Диапазон ideal", "0.00 … 200.00"),
        ("Диапазон corrupted", "−10.00 … 210.00"),
        ("Диапазон filtered", f"{m['filtered_range'][0]:.2f} … {m['filtered_range'][1]:.2f}"),
        ("Характер работы", "расчётная работа на ПК; физическая проверка не проводилась"),
    ]
    for k, (key, value) in enumerate(params):
        kv(5 + k, key, value)

    section(17, "Результаты (по данным data/sine.csv)")
    header(18, "Показатель", "Значение")
    results = [
        ("Искажённых отсчётов", f"{m['corrupted_count']} из {m['n']} "
                                f"(25 × +10, 25 × −10)"),
        ("Макс. |corrupted − ideal|", f"{m['max_abs_error_corrupted']:.6f}"),
        ("Макс. |filtered − ideal|", f"{m['max_abs_error_filtered']:.6f} "
                                     f"(i = {', '.join(map(str, m['max_abs_error_filtered_indices']))})"),
        ("Макс. |filtered − ideal|, кроме i = 99",
         f"{m['max_abs_error_filtered_excluding_last']:.6f}"),
        ("Средняя абсолютная ошибка: corrupted → filtered",
         f"{m['mean_abs_error_corrupted']:.6f} → {m['mean_abs_error_filtered']:.6f}"),
        ("RMSE: corrupted → filtered",
         f"{m['rmse_corrupted']:.6f} → {m['rmse_filtered']:.6f}"),
        ("Ошибка уменьшена (искажённые отсчёты)",
         f"{m['odd_error_reduced_count']} из {m['corrupted_count']}"),
        ("Ошибка не изменилась",
         f"i = {', '.join(map(str, m['odd_error_unchanged_indices']))} "
         f"(−10.000000; крайний отсчёт)"),
        ("filtered = ideal (|Δ| ≤ 1e−6)",
         f"{m['filtered_equals_ideal_count']} (все чётные i)"),
        ("filtered = corrupted (|Δ| ≤ 1e−6)",
         f"{m['filtered_equals_corrupted_count']} (50 чётных + i = 99)"),
        ("Искажённый filtered равен соседнему ideal (|Δ| ≤ 1e−6)",
         f"{m['filtered_odd_equals_adjacent_ideal_count']} из 50 (кроме i = 99)"),
    ]
    for k, (key, value) in enumerate(results):
        kv(19 + k, key, value)

    section(31, "Проверка")
    header(32, "Проверка", "Результат")
    checks = [
        ("Число строк data/sine.csv", "100 (i = 0…99)"),
        ("Непрерывность индексов", "да"),
        ("Макс. отклонение ideal от формулы",
         f"{m['ideal_formula_max_abs_deviation']:.9f} (округление CSV до 6 знаков)"),
        ("Шаблон искажения", "да: 25 × (+10), 25 × (−10); чётные без изменений"),
        ("C-фильтр vs независимый numpy-медианный фильтр",
         f"совпадает; max |Δ| = {m['reference_median_max_abs_diff']:.9f}"),
        ("Диаграмма в XLSX", "ScatterChart, 3 ряда (ideal, corrupted, filtered)"),
        ("Таблица XLSX", "100 строк данных; столбцы i, ideal, corrupted, filtered"),
        ("plot.png", "1600 × 900 px, 3 кривые, легенда, подписи осей"),
        ("Сборка C", "GCC 16.2.0 (w64devkit), -Wall -Wextra -Wpedantic — без предупреждений"),
        ("Характер проверки", "программная сверка расчётов; физическая проверка не проводилась"),
    ]
    for k, (key, value) in enumerate(checks):
        kv(33 + k, key, value)

    section(44, "Воспроизведение")
    commands = [
        r".\scripts\build_and_run.ps1   # компиляция + запуск C + сборка артефактов",
        "gcc -O2 -Wall -Wextra -Wpedantic -std=c11 -o gen_sine.exe gen_sine.c -lm",
        "gcc -O2 -Wall -Wextra -Wpedantic -std=c11 -o filter.exe filter.c -lm",
        r".\gen_sine.exe | Set-Content data\input.csv -Encoding ascii",
        r".\filter.exe data\input.csv -o data\filtered.csv",
        "python scripts/make_artifacts.py",
    ]
    for k, cmd in enumerate(commands):
        row = 45 + k
        ws.merge_cells(start_row=row, start_column=1, end_row=row, end_column=2)
        cell = ws.cell(row=row, column=1, value=cmd)
        cell.font = Font(name="Consolas", size=9, color=TEXT)
        cell.fill = PatternFill("solid", fgColor="F7F9FC")
        cell.alignment = Alignment(horizontal="left", vertical="center", indent=1)
        ws.row_dimensions[row].height = 19

    merged(
        52,
        f"Окружение: Windows; host-GCC 16.2.0 (w64devkit); Python {platform.python_version()}; "
        f"numpy {np.__version__}; Pillow {Image.__version__}; openpyxl {openpyxl.__version__}. "
        "Все результаты — расчёт на ПК, не измерения.",
        Font(name=CALIBRI, size=9, italic=True, color=MUTED),
        height=30,
        align=Alignment(horizontal="left", vertical="center", wrap_text=True, indent=1),
    )

    ws.freeze_panes = "A3"
    ws.page_setup.orientation = "portrait"
    ws.page_setup.paperSize = ws.PAPERSIZE_A4
    ws.page_setup.fitToWidth = 1
    ws.page_setup.fitToHeight = 0
    ws.sheet_properties.pageSetUpPr.fitToPage = True
    return ws


def build_xlsx(ideal, corrupted, filtered, metrics):
    wb = Workbook()
    add_main_sheet(wb, ideal, corrupted, filtered, metrics)
    add_verification_sheet(wb, metrics)
    wb.properties.title = f"ЛР4, вариант {VARIANT} — медианный фильтр (окно 3)"
    wb.properties.subject = "Расчётная работа на ПК: медианная фильтрация синусоиды"
    wb.properties.creator = "ЛР4, вариант 9 (расчёт)"
    wb.properties.description = (
        "100 отсчётов; ideal = 100 + 100*sin(2*pi*i/100); ошибка ±10 у нечётных i; "
        "медианный фильтр окном 3 с повтором крайнего отсчёта. "
        "Физическая проверка не проводилась."
    )
    wb.properties.keywords = "ЛР4; РФБС; медианный фильтр; вариант 9; Python; GCC"
    out = LAB / "sine_filtered.xlsx"
    wb.save(out)
    return out


# ============================================================================
# 3. plot.png — 1600×900, Pillow + numpy, без matplotlib
# ============================================================================
WINDIR_FONTS = Path(r"C:\Windows\Fonts")


def _font(name: str, size: float, scale: int):
    path = WINDIR_FONTS / name
    if not path.exists():
        path = WINDIR_FONTS / "arial.ttf"
    return ImageFont.truetype(str(path), int(round(size * scale)))


def hex_rgb(value: str):
    value = value.lstrip("#")
    return tuple(int(value[i:i + 2], 16) for i in (0, 2, 4))


def build_plot(ideal, corrupted, filtered, metrics):
    W, H, S = 1600, 900, 2
    img = Image.new("RGB", (W * S, H * S), "#FFFFFF")
    d = ImageDraw.Draw(img)

    def sc(v):
        return int(round(v * S))

    def rgb(value: str):
        return hex_rgb(value)

    f_title = _font("segoeuib.ttf", 34, S)
    f_sub = _font("segoeui.ttf", 17, S)
    f_legend = _font("seguisb.ttf", 16, S)
    f_axis = _font("seguisb.ttf", 18, S)
    f_tick = _font("segoeui.ttf", 15.5, S)
    f_footer = _font("segoeui.ttf", 13, S)

    L, R, T, B = 110, 1544, 156, 768
    XMIN, XMAX = -2.0, 101.0
    YMIN, YMAX = -20.0, 220.0

    def X(i):
        return L + (i - XMIN) / (XMAX - XMIN) * (R - L)

    def Y(v):
        return B - (v - YMIN) / (YMAX - YMIN) * (B - T)

    # --- Заголовок и подзаголовок ---
    d.text((sc(104), sc(72)), "Медианная фильтрация синусоиды",
           font=f_title, fill=rgb(NAVY), anchor="ls")
    d.text((sc(106), sc(110)),
           f"Вариант {VARIANT}  ·  N = 100  ·  A = 100  ·  смещение 100  ·  "
           "ошибка ±10 у нечётных i  ·  окно 3",
           font=f_sub, fill=rgb(MUTED), anchor="ls")

    # --- Легенда в шапке, справа ---
    items = [
        ("Исходные (ideal)", IDEAL_COLOR, 3.0, False),
        ("Испорченные (corrupted)", CORRUPTED_COLOR, 1.6, True),
        ("Обработанные (filtered)", FILTERED_COLOR, 3.0, False),
    ]
    lw, gap, item_gap = sc(34), sc(9), sc(28)
    cy, baseline = sc(104), sc(110)
    widths = [lw + gap + d.textlength(label, font=f_legend) for label, _, _, _ in items]
    total = sum(widths) + item_gap * (len(items) - 1)
    x = sc(R) - total
    for (label, color, width_pt, has_marker), item_width in zip(items, widths):
        d.line([(x, cy), (x + lw, cy)], fill=rgb(color), width=max(1, sc(width_pt)))
        if has_marker:
            cx = x + lw / 2
            r = sc(4.4)
            d.ellipse([cx - r, cy - r, cx + r, cy + r], fill=rgb(color))
        d.text((x + lw + gap, baseline), label, font=f_legend,
               fill=rgb("2C3E52"), anchor="ls")
        x += item_width + item_gap

    # Тонкий разделитель под шапкой
    d.line([(sc(104), sc(132)), (sc(R), sc(132))], fill=rgb("E4EAF2"), width=sc(1))

    # --- Сетка ---
    for t in range(-20, 221, 20):
        y = Y(t)
        color = "#D3DCE8" if t == 0 else "#E8EDF4"
        d.line([(sc(L), sc(y)), (sc(R), sc(y))], fill=rgb(color),
               width=sc(1.5 if t == 0 else 1.0))
    for t in range(0, 101, 10):
        xv = X(t)
        d.line([(sc(xv), sc(T)), (sc(xv), sc(B))], fill=rgb("#F2F5F9"), width=sc(1))

    # --- Кривые: ideal → filtered → corrupted (с маркерами на искажённых отсчётах) ---
    def draw_curve(values, color, width_pt):
        pts = [(sc(X(i)), sc(Y(v))) for i, v in enumerate(values)]
        d.line(pts, fill=rgb(color), width=max(1, sc(width_pt)), joint="curve")

    draw_curve(ideal, IDEAL_COLOR, 3.1)
    draw_curve(filtered, FILTERED_COLOR, 3.1)
    draw_curve(corrupted, CORRUPTED_COLOR, 1.6)
    marker_r = sc(4.0)
    for i in range(1, N, 2):                       # искажённые (нечётные) отсчёты
        cx, cyv = sc(X(i)), sc(Y(corrupted[i]))
        d.ellipse([cx - marker_r, cyv - marker_r, cx + marker_r, cyv + marker_r],
                  fill=rgb(CORRUPTED_COLOR))

    # --- Оси и деления ---
    axis_color = "#9AA8BA"
    d.line([(sc(L), sc(T)), (sc(L), sc(B))], fill=rgb(axis_color), width=sc(1.5))
    d.line([(sc(L), sc(B)), (sc(R), sc(B))], fill=rgb(axis_color), width=sc(1.5))

    for t in range(0, 101, 10):
        xv = X(t)
        d.line([(sc(xv), sc(B)), (sc(xv), sc(B + 6))], fill=rgb(axis_color), width=sc(1.3))
        d.text((sc(xv), sc(B + 29)), str(t), font=f_tick,
               fill=rgb("4B5B70"), anchor="ms")
    for t in range(-20, 221, 20):
        y = Y(t)
        d.line([(sc(L - 7), sc(y)), (sc(L), sc(y))], fill=rgb(axis_color), width=sc(1.3))
        label = str(t).replace("-", "−")
        d.text((sc(L - 15), sc(y)), label, font=f_tick,
               fill=rgb("4B5B70"), anchor="rm")

    # --- Подписи осей ---
    d.text((sc((L + R) / 2), sc(842)), "Номер отсчёта i", font=f_axis,
           fill=rgb("33465C"), anchor="ms")

    y_label = "Значение, отн. ед."
    bb = d.textbbox((0, 0), y_label, font=f_axis, anchor="lt")
    tw, th = bb[2] - bb[0], bb[3] - bb[1]
    timg = Image.new("RGBA", (tw + 8, th + 8), (0, 0, 0, 0))
    td = ImageDraw.Draw(timg)
    td.text((4 - bb[0], 4 - bb[1]), y_label, font=f_axis, fill=rgb("33465C"))
    timg = timg.rotate(90, expand=True)
    px = sc(28) - timg.width // 2
    py = sc((T + B) / 2) - timg.height // 2
    img.paste(timg, (px, py), timg)

    # --- Пояснение к крайнему отсчёту i=99 (единственное место, где
    #     |filtered - ideal| = 10.00: повтор крайнего значения сохраняет помеху) ---
    bx0, by0, bx1, by1 = 1284, 172, 1532, 246
    d.rounded_rectangle(
        [sc(bx0), sc(by0), sc(bx1), sc(by1)],
        radius=sc(10), fill=rgb("#FFF8E7"), outline=rgb("#E8CF97"), width=sc(1.2),
    )
    f_note_b = _font("seguisb.ttf", 14, S)
    f_note = _font("segoeui.ttf", 13, S)
    d.text((sc(bx0 + 16), sc(by0 + 22)), "i = 99 — крайний отсчёт",
           font=f_note_b, fill=rgb(YELLOW_TEXT), anchor="ls")
    d.text((sc(bx0 + 16), sc(by0 + 43)), "окно [x98, x99, x99]",
           font=f_note, fill=rgb("#6B5A33"), anchor="ls")
    d.text((sc(bx0 + 16), sc(by0 + 64)), "|filtered − ideal| = 10.00",
           font=f_note_b, fill=rgb("9A6700"), anchor="ls")
    ax = sc(X(N - 1))
    y_ideal_99 = Y(ideal[N - 1])
    d.line([(ax, sc(by1)), (ax, sc(y_ideal_99 - 8))],
           fill=rgb("#D9A441"), width=sc(1.6))
    d.polygon(
        [(ax, sc(y_ideal_99 - 2)), (ax - sc(5.5), sc(y_ideal_99 - 12)),
         (ax + sc(5.5), sc(y_ideal_99 - 12))],
        fill=rgb("#D9A441"),
    )

    # --- Нижний колонтитул ---
    footer_color = rgb("8895A7")
    d.text((sc(108), sc(874)),
           "Расчётная работа на ПК  ·  C (host-GCC 16.2.0) + Python/Pillow",
           font=f_footer, fill=footer_color, anchor="ls")
    d.text((sc(1544), sc(874)),
           "Данные: data/sine.csv  ·  окно 3  ·  края — повтор крайнего отсчёта",
           font=f_footer, fill=footer_color, anchor="rs")

    out = img.resize((W, H), Image.Resampling.LANCZOS)
    path = LAB / "plot.png"
    out.save(path, "PNG", optimize=True)
    return path


# ============================================================================
# 4. Проверка готовых артефактов
# ============================================================================
def verify_xlsx(path: Path, ideal, corrupted, filtered):
    checks = {}
    wb = load_workbook(path)
    checks["xlsx_opens"] = True
    checks["sheets"] = wb.sheetnames
    assert wb.sheetnames == ["Медианный фильтр", "Проверка"], wb.sheetnames
    ws = wb["Медианный фильтр"]

    ok = True
    for i in range(N):
        row = 4 + i
        if (ws.cell(row=row, column=1).value != i
                or abs(float(ws.cell(row=row, column=2).value) - ideal[i]) > 1e-9
                or abs(float(ws.cell(row=row, column=3).value) - corrupted[i]) > 1e-9
                or abs(float(ws.cell(row=row, column=4).value) - filtered[i]) > 1e-9):
            ok = False
    checks["xlsx_table_100_rows_x_4_cols_matches_csv"] = ok

    charts = ws._charts
    checks["xlsx_chart_count"] = len(charts)
    chart_ok = (
        len(charts) == 1
        and isinstance(charts[0], ScatterChart)
        and len(charts[0].series) == 3
    )
    checks["xlsx_chart_is_scatter_with_3_series"] = chart_ok
    series_refs = []
    if chart_ok:
        chart = charts[0]
        for s in chart.series:
            y_ref = s.yVal.numRef.f if s.yVal is not None and s.yVal.numRef is not None else None
            x_ref = s.xVal.numRef.f if s.xVal is not None and s.xVal.numRef is not None else None
            series_refs.append({"y": y_ref, "x": x_ref})
        checks["xlsx_chart_series_refs"] = series_refs
        checks["xlsx_chart_has_title"] = chart.title is not None
        checks["xlsx_chart_has_axis_titles"] = (
            chart.x_axis.title is not None and chart.y_axis.title is not None
        )
        checks["xlsx_chart_has_legend"] = chart.legend is not None
    wb.close()
    assert checks["xlsx_table_100_rows_x_4_cols_matches_csv"]
    assert checks["xlsx_chart_is_scatter_with_3_series"]
    assert checks["xlsx_chart_has_title"]
    assert checks["xlsx_chart_has_axis_titles"]
    return checks


def verify_png(path: Path):
    with Image.open(path) as im:
        size = im.size
        mode = im.mode
    assert size == (1600, 900), size
    return {"plot_png_size": f"{size[0]}x{size[1]}", "plot_png_mode": mode}


def main():
    DATA.mkdir(exist_ok=True)
    data = compute()
    ideal, corrupted, filtered, metrics = (
        data["ideal"], data["corrupted"], data["filtered"], data["metrics"]
    )
    write_sine_csv(ideal, corrupted, filtered)

    xlsx_path = build_xlsx(ideal, corrupted, filtered, metrics)
    png_path = build_plot(ideal, corrupted, filtered, metrics)

    xlsx_checks = verify_xlsx(xlsx_path, ideal, corrupted, filtered)
    png_checks = verify_png(png_path)

    checks = {
        "input_and_filtered_rows_100": True,
        "index_sequence_0_to_99": True,
        "ideal_formula_max_abs_deviation": metrics["ideal_formula_max_abs_deviation"],
        "corruption_pattern_ok": True,
        "c_filter_equals_numpy_median_reference": True,
        "c_filter_equals_reference_max_abs_diff": metrics["reference_median_max_abs_diff"],
        "edge_replication_windows_ok": True,
        "sine_csv_written": True,
        **xlsx_checks,
        **png_checks,
    }

    verification = {
        "lab": "РФБС, лабораторная работа №4",
        "variant": VARIANT,
        "topic": "Медианный фильтр, окно 3, обработка краёв повторением крайнего отсчёта",
        "work_type": "расчётная работа на ПК; физическая проверка не проводилась",
        "parameters": {
            "N": N,
            "amplitude": AMPLITUDE,
            "offset": OFFSET,
            "noise": NOISE,
            "noise_pattern": "нечётные i: i%4==1 -> +10, i%4==3 -> -10; чётные i без изменений",
            "window": WINDOW,
            "edges": "x[-1] = x[0], x[N] = x[N-1] (повтор крайнего отсчёта)",
            "ideal_formula": "ideal[i] = 100 + 100*sin(2*pi*i/100), i = 0..99",
        },
        "metrics": metrics,
        "checks": checks,
        "tools": {
            "c_compiler": "GCC 16.2.0 (w64devkit host-GCC)",
            "python": platform.python_version(),
            "numpy": np.__version__,
            "Pillow": Image.__version__,
            "openpyxl": openpyxl.__version__,
            "matplotlib_used": False,
        },
        "files": {
            "c_filter_source": "filter.c",
            "c_filter_binary": "filter.exe",
            "c_generator_source": "gen_sine.c",
            "c_generator_binary": "gen_sine.exe",
            "input_csv": "data/input.csv",
            "filtered_csv": "data/filtered.csv",
            "merged_csv": "data/sine.csv",
            "workbook": "sine_filtered.xlsx",
            "plot": "plot.png",
            "summary": "summary.md",
        },
        "note": (
            "Числа получены расчётом в C (host-GCC) и проверены независимой "
            "реализацией медианного фильтра на numpy. Физическая проверка "
            "не проводилась."
        ),
    }
    with (DATA / "verification.json").open("w", encoding="utf-8") as fh:
        json.dump(verification, fh, ensure_ascii=False, indent=2)
        fh.write("\n")

    m = metrics
    print("Lab4 artifacts built:")
    print(f"  data/sine.csv: {N} rows, columns index, ideal, corrupted, filtered")
    print(f"  sine_filtered.xlsx: {N} rows, ScatterChart (3 series), sheet 'Proverka'")
    print(f"  plot.png: 1600x900")
    print(f"  data/verification.json: all checks passed")
    print(f"  max |corrupted - ideal| = {m['max_abs_error_corrupted']:.6f}")
    print(f"  max |filtered - ideal|  = {m['max_abs_error_filtered']:.6f} "
          f"at i={m['max_abs_error_filtered_indices']}; "
          f"excluding i=99: {m['max_abs_error_filtered_excluding_last']:.6f}")
    print(f"  mean abs error: {m['mean_abs_error_corrupted']:.6f} -> "
          f"{m['mean_abs_error_filtered']:.6f}; RMSE: "
          f"{m['rmse_corrupted']:.6f} -> {m['rmse_filtered']:.6f}")
    print(f"  odd error reduced: {m['odd_error_reduced_count']}/50; "
          f"unchanged: {m['odd_error_unchanged_indices']}; "
          f"filtered==ideal: {m['filtered_equals_ideal_count']}; "
          f"filtered==corrupted: {m['filtered_equals_corrupted_count']}")
    print(f"  C vs numpy median max |diff| = {m['reference_median_max_abs_diff']:.9f}")


if __name__ == "__main__":
    main()
