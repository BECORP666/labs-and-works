/*
 * filter.c — медианный фильтр окном 3 для ЛР4 (вариант 9).
 *
 * Вход: CSV-файл или stdin. Из каждой строки берётся последнее числовое
 * поле как испорченный отсчёт; строки без чисел (заголовок, комментарии)
 * пропускаются. Края обрабатываются повторением крайнего отсчёта:
 *   x[-1] = x[0],  x[N] = x[N-1]
 *   y[i]  = median(x[i-1], x[i], x[i+1])
 *
 * Выход: CSV (index,corrupted,filtered). По умолчанию в stdout, с ключом
 * -o FILE — в файл. Диагностика пишется в stderr.
 *
 * Сборка: gcc -O2 -Wall -Wextra -std=c11 -o filter.exe filter.c -lm
 * Запуск:  filter.exe data/input.csv -o data/filtered.csv
 *          type data\input.csv | filter.exe -
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static double median3(double a, double b, double c)
{
    double t;

    if (a > b) { t = a; a = b; b = t; }
    if (b > c) { t = b; b = c; c = t; }
    if (a > b) { t = a; a = b; b = t; }
    return b;
}

static int is_blank(const char *s)
{
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n')
        s++;
    return *s == '\0' || *s == '#';
}

static void usage(void)
{
    fprintf(stderr,
            "Usage: filter [input.csv|-] [-o output.csv]\n"
            "  Reads one corrupted sample per line (the last numeric field).\n"
            "  Applies a 3-point median filter with edge replication and\n"
            "  prints CSV 'index,corrupted,filtered' to stdout or to -o file.\n");
}

int main(int argc, char **argv)
{
    const char *in_path = NULL;
    const char *out_path = NULL;
    FILE *fin, *fout;
    double *x = NULL, *y = NULL;
    size_t n = 0, cap = 128;
    char line[4096];

    for (int k = 1; k < argc; k++) {
        if (strcmp(argv[k], "-o") == 0 && k + 1 < argc) {
            out_path = argv[++k];
        } else if (strcmp(argv[k], "-h") == 0 || strcmp(argv[k], "--help") == 0) {
            usage();
            return 0;
        } else if (strcmp(argv[k], "-") == 0) {
            in_path = NULL;
        } else {
            in_path = argv[k];
        }
    }

    fin = stdin;
    if (in_path) {
        fin = fopen(in_path, "r");
        if (!fin) {
            fprintf(stderr, "filter: cannot open input '%s'\n", in_path);
            return 1;
        }
    }
    fout = stdout;
    if (out_path) {
        fout = fopen(out_path, "w");
        if (!fout) {
            fprintf(stderr, "filter: cannot open output '%s'\n", out_path);
            if (fin != stdin)
                fclose(fin);
            return 1;
        }
    }

    x = malloc(cap * sizeof *x);
    if (!x) {
        fprintf(stderr, "filter: out of memory\n");
        goto fail;
    }

    while (fgets(line, sizeof line, fin)) {
        char *p = line;
        double last = 0.0;
        int found = 0;

        if (is_blank(line))
            continue;

        while (*p) {
            char *end = NULL;
            double v;

            while (*p == ' ' || *p == '\t' || *p == ',' || *p == ';' ||
                   *p == '\r' || *p == '\n')
                p++;
            if (!*p)
                break;
            v = strtod(p, &end);
            if (end == p)
                break;              /* нечисловой токен — строка не данные */
            last = v;
            found = 1;
            p = end;
        }
        if (!found)
            continue;               /* заголовок или комментарий */

        if (n == cap) {
            double *nx;
            cap *= 2;
            nx = realloc(x, cap * sizeof *x);
            if (!nx) {
                fprintf(stderr, "filter: out of memory\n");
                goto fail;
            }
            x = nx;
        }
        x[n++] = last;
    }

    if (ferror(fin)) {
        fprintf(stderr, "filter: read error\n");
        goto fail;
    }
    if (n == 0) {
        fprintf(stderr, "filter: no numeric samples found\n");
        goto fail;
    }

    y = malloc(n * sizeof *y);
    if (!y) {
        fprintf(stderr, "filter: out of memory\n");
        goto fail;
    }

    for (size_t i = 0; i < n; i++) {
        double left = x[(i == 0) ? 0 : i - 1];          /* повтор крайнего */
        double right = x[(i + 1 == n) ? n - 1 : i + 1]; /* повтор крайнего */
        y[i] = median3(left, x[i], right);
    }

    fprintf(fout, "index,corrupted,filtered\n");
    for (size_t i = 0; i < n; i++)
        fprintf(fout, "%lu,%.6f,%.6f\n", (unsigned long)i, x[i], y[i]);

    fprintf(stderr,
            "filter: %lu samples, window=3, edges replicated, output=%s\n",
            (unsigned long)n, out_path ? out_path : "stdout");

    free(x);
    free(y);
    if (fin != stdin)
        fclose(fin);
    if (fout != stdout)
        fclose(fout);
    return 0;

fail:
    free(x);
    free(y);
    if (fin != stdin)
        fclose(fin);
    if (fout != stdout)
        fclose(fout);
    return 1;
}
