/*
 * gen_sine.c — генератор исходной и испорченной синусоиды для ЛР4 (вариант 9).
 *
 *   ideal[i] = offset + amplitude * sin(2*pi*i/N),  i = 0..N-1
 *
 * Нечётные отсчёты портятся чередующейся ошибкой:
 *   i % 4 == 1  ->  +noise
 *   i % 4 == 3  ->  -noise
 * Чётные отсчёты остаются без изменений.
 *
 * Вывод (CSV в stdout): index,ideal,corrupted
 * Параметры (необязательные): N amplitude offset noise (по умолчанию 100 100 100 10)
 *
 * Сборка: gcc -O2 -Wall -Wextra -std=c11 -o gen_sine.exe gen_sine.c -lm
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define PI 3.14159265358979323846

int main(int argc, char **argv)
{
    long n = 100;
    double amplitude = 100.0;
    double offset = 100.0;
    double noise = 10.0;

    if (argc > 1) n = strtol(argv[1], NULL, 10);
    if (argc > 2) amplitude = strtod(argv[2], NULL);
    if (argc > 3) offset = strtod(argv[3], NULL);
    if (argc > 4) noise = strtod(argv[4], NULL);

    if (n < 1) {
        fprintf(stderr, "gen_sine: N must be >= 1\n");
        return 1;
    }

    printf("index,ideal,corrupted\n");
    for (long i = 0; i < n; i++) {
        double ideal = offset + amplitude * sin(2.0 * PI * (double)i / (double)n);
        double error = 0.0;

        if ((i % 2) == 1) {                    /* только нечётные отсчёты */
            error = ((i % 4) == 1) ? noise : -noise;
        }

        printf("%ld,%.6f,%.6f\n", i, ideal, ideal + error);
    }
    return 0;
}
