/* ============================================================================
 * ЛР3 «РФБС», вариант 9 (действие 2) — TM1638, вывод «20262026»
 * Плата: NIIET-DEV-K1921VG015 / NIIET-MINI-K1921VG015 (К1921ВГ015).
 *
 * Линии индикатора TM1638:
 *   PA8  -> CLK
 *   PA9  -> DIO
 *   PA10 -> STB (chip select, активный низкий уровень)
 *
 * В arrays.h — только две основные последовательности:
 *   clk_seq — уровни CLK (39 байт = 312 тактов);
 *   dio_seq — уровни DIO (39 байт = 312 тактов).
 * STB — служебная линия кадров; в массивы она не входит, а формируется
 * здесь функцией stb_level() по номеру такта:
 *   STB=0 на тактах 0..15   — кадр 0x40;
 *            18..289        — кадр 0xC0 + 16 байт display RAM;
 *            292..307       — кадр 0x8F;
 *   на остальных тактах (16,17; 290,291; 308..311) STB=1 — паузы.
 *
 * Один бит массивов = один такт PERIOD_US. Каждый бит протокола занимает
 * два такта: CLK=0, затем CLK=1 (TM1638 запоминает DIO по фронту CLK).
 *
 * Протокол (подробно — в notes.md):
 *   кадр 1: 0x40 — запись display RAM, автоинкремент адреса;
 *   кадр 2: 0xC0 + 16 байт: 5B 00 3F 00 5B 00 7D 00 5B 00 3F 00 5B 00 7D 00
 *           (чётные адреса 0xC0,0xC2,...,0xCE — сегменты GRID1..GRID8;
 *            нечётные 0xC1,0xC3,...,0xCF — SEG9/SEG10/LED = 0x00);
 *   кадр 3: 0x8F — индикатор включён, максимальная яркость.
 *
 * Массивы в arrays.h сгенерированы verify.py и проверены обратным разбором.
 * Это код и моделирование; на реальном индикаторе не проверялось.
 * ========================================================================== */

#include <K1921VG015.h>
#include <stdint.h>
#include <system_k1921vg015.h>

#include "arrays.h"

/* Выходы линий индикатора (свободные выводы порта A) */
#define CLK_PIN         8U
#define DIO_PIN         9U
#define STB_PIN         10U

#define CLK_MSK         (1U << CLK_PIN)
#define DIO_MSK         (1U << DIO_PIN)
#define STB_MSK         (1U << STB_PIN)
#define LINES_MSK       (CLK_MSK | DIO_MSK | STB_MSK)

/* Длительность одного такта (одного бита массивов), мкс.
 * Один бит протокола занимает два такта: CLK=0, затем CLK=1.
 * По даташиту TM1638: PWCLK >= 400 нс, tWAIT >= 1 мкс, Fmax = 1 МГц.
 * При PERIOD_US = 2 период CLK = 4 мкс (250 кГц) — с запасом.
 * Для наблюдения последовательности на осциллографе/светодиодах можно
 * увеличить, например, до 500U. */
#define PERIOD_US       2U

/* Пауза между повторными проходами по массивам, мкс. STB в это время = 1. */
#define REPEAT_PAUSE_US 2000U

/* Диапазоны номеров тактов (0..311), на которых STB=0 (идёт кадр).
 * Те же числа проверяет verify.py (STB_LOW_RANGES) и подставляет STB
 * при обратном разборе двух массивов. */
#define STB_FRAME1_FIRST 0U
#define STB_FRAME1_LAST  15U
#define STB_FRAME2_FIRST 18U
#define STB_FRAME2_LAST  289U
#define STB_FRAME3_FIRST 292U
#define STB_FRAME3_LAST  307U

/* Грубая задержка, мкс (как в ЛР2). SystemCoreClock берётся из
 * system_k1921vg015. Точность не гарантируется: цикл с volatile-счётчиком
 * занимает несколько инструкций на итерацию, поэтому фактическая длительность
 * такта зависит от компилятора и частоты и может отличаться от PERIOD_US.
 * Номинальные 2 мкс выбраны с запасом относительно пределов даташита
 * (PWCLK >= 0.4 мкс, tWAIT >= 1 мкс); точные значения — по осциллографу. */
static void delay_us(uint32_t us)
{
    volatile uint32_t n = us * (SystemCoreClock / 1000000U) / 4U;

    while (n--)
    {
    }
}

static void GPIO_Init(void)
{
    /* Тактирование порта A и снятие сброса */
    RCU->CGCFGAHB_bit.GPIOAEN  = 1;
    RCU->RSTDISAHB_bit.GPIOAEN = 1;

    /* PA8, PA9, PA10 — обычные GPIO-выходы (не альтернативная функция) */
    GPIOA->OUTENSET   = LINES_MSK;
    GPIOA->ALTFUNCCLR = LINES_MSK;

    /* Исходное состояние шины: STB=1 (не выбран), CLK=1, DIO=1.
     * Первый такт (tick=0): CLK=0, STB=0, DIO=B0 — начнёт кадр 0x40. */
    GPIOA->DATAOUTSET = LINES_MSK;
}

/* Установить линию в 0 или 1 через регистры DATAOUTCLR / DATAOUTSET */
static inline void line_set(uint32_t mask, uint32_t level)
{
    if (level)
    {
        GPIOA->DATAOUTSET = mask;
    }
    else
    {
        GPIOA->DATAOUTCLR = mask;
    }
}

/* Уровень STB по номеру такта: 0 — идёт кадр, 1 — пауза между кадрами.
 * Диапазоны — в #define STB_FRAME*_FIRST/LAST выше (те же, что в verify.py). */
static inline uint32_t stb_level(uint32_t tick)
{
    /* Первый кадр начинается с такта 0 (STB_FRAME1_FIRST), поэтому для
     * беззнакового tick проверка tick >= 0 не нужна: tick <= STB_FRAME1_LAST
     * в точности задаёт диапазон 0..15 (без предупреждения -Wtype-limits). */
    if (tick <= STB_FRAME1_LAST ||
        (tick >= STB_FRAME2_FIRST && tick <= STB_FRAME2_LAST) ||
        (tick >= STB_FRAME3_FIRST && tick <= STB_FRAME3_LAST))
    {
        return 0U;
    }
    return 1U;
}

/* Вывести один такт: CLK, затем STB, затем DIO.
 * Порядок важен:
 *  - при переходе к новому биту сначала CLK падает в 0, и только потом
 *    меняется DIO (данные меняются при CLK=0 и удерживаются на фронте);
 *  - в начале кадра CLK=0 выставляется, пока STB ещё 1 (CLK игнорируется),
 *    затем STB падает, затем выставляется первый бит DIO;
 *  - в конце кадра STB поднимается уже после того, как CLK=1. */
static inline void tick_out(uint32_t clk, uint32_t stb, uint32_t dio)
{
    line_set(CLK_MSK, clk);
    line_set(STB_MSK, stb);
    line_set(DIO_MSK, dio);
    delay_us(PERIOD_US);
}

int main(void)
{
    uint32_t i;
    uint32_t bit;
    uint32_t tick;
    uint8_t  c;
    uint8_t  d;

    SystemInit();
    SystemCoreClockUpdate();

    GPIO_Init();

    while (1)
    {
        tick = 0U;

        /* Проходим 39 байт каждого из двух массивов:
         * 312 тактов = 304 такта протокола + 8 тактов пауз STB=1.
         * Старший бит элемента массива выводится первым. */
        for (i = 0; i < SEQ_LEN; i++)
        {
            c = clk_seq[i];
            d = dio_seq[i];

            for (bit = 0; bit < 8U; bit++)
            {
                tick_out((c & (0x80U >> bit)) ? 1U : 0U,
                         stb_level(tick),
                         (d & (0x80U >> bit)) ? 1U : 0U);
                tick++;
            }
        }

        /* В конце массивов STB=1 (пауза), индикатор продолжает показывать
         * записанное; после паузы последовательность повторяется. */
        delay_us(REPEAT_PAUSE_US);
    }

    return 0;
}
