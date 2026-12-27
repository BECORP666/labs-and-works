/*==============================================================================
 * Лабораторная работа № 2 (РФБС)
 * «Промигать» двумя светодиодами две заданные последовательности нулей и
 * единиц с заданным периодом.
 *
 * Плата: NIIET-DEV-K1921VG015 (К1921ВГ015).
 * Светодиоды: HL1 -> PA12, HL2 -> PA13 (катоды через резисторы 220 Ом на GND).
 * Последовательности выводятся от старшего бита к младшему, элемент за
 * элементом. Период и выводы задаются директивами #define.
 *
 * Примечание: проверка выполнялась расчётно (разбором массивов); на реальной
 * плате программа не запускалась.
 *============================================================================*/
#include <K1921VG015.h>
#include <stdint.h>
#include <system_k1921vg015.h>

/* ------------------------- Настраиваемые параметры ----------------------- */
#define LED1_PIN        12U         /* PA12 - светодиод HL1 */
#define LED2_PIN        13U         /* PA13 - светодиод HL2 */
#define LED1_MASK       (1U << LED1_PIN)
#define LED2_MASK       (1U << LED2_PIN)
#define PERIOD_MS       500U        /* период между битами, мс */

/* ------------------------- Заданные последовательности ------------------- */
/* 4 байта = 32 бита на линию; первый байт выводится первым. */
static const uint8_t seq1[] = {0xF0U, 0x0FU, 0xAAU, 0x55U};
static const uint8_t seq2[] = {0xCCU, 0x33U, 0x99U, 0x66U};

#define SEQ_LEN         (sizeof(seq1) / sizeof(seq1[0]))

/* ------------------------- Тактирование и таймер ------------------------ */
/* TMR1 используется только как программно опрашиваемый источник 1 мс. */
static void Timer1_Init1ms(void)
{
    uint32_t period;

    RCU->CGCFGAPB_bit.TMR1EN  = 1U;
    RCU->RSTDISAPB_bit.TMR1EN = 1U;

    TMR1->CTRL_bit.MODE = 0U;           /* остановить */
    TMR1->CTRL_bit.CLKSEL = 0U;         /* внутренний SysClk */
    TMR1->CTRL_bit.DIV = 3U;            /* делитель 8 */
    TMR1->CTRL_bit.CLR = 1U;            /* сбросить счётчик */
    TMR1->CTRL_bit.CLR = 0U;

    period = (SystemCoreClock / 8U / 1000U);
    if (period == 0U) {
        period = 1U;
    }
    TMR1->CAPCOM[0].VAL = (uint16_t)(period - 1U);

    TMR1->IC_bit.CAP0 = 1U;
    TMR1->CTRL_bit.MODE = 1U;           /* счёт вверх до CAPCOM[0] */
}

static void delay_ms(uint32_t ms)
{
    while (ms-- > 0U) {
        while (TMR1->RIS_bit.CAP0 == 0U) {
            /* ожидание совпадения с CAPCOM[0] */
        }
        TMR1->IC_bit.CAP0 = 1U;         /* сбросить флаг */
    }
}

/* ------------------------- GPIO ----------------------------------------- */
static void GPIO_Init(void)
{
    RCU->CGCFGAHB_bit.GPIOAEN  = 1U;
    RCU->RSTDISAHB_bit.GPIOAEN = 1U;

    GPIOA->ALTFUNCCLR = LED1_MASK | LED2_MASK;  /* обычные GPIO */
    GPIOA->OUTENSET   = LED1_MASK | LED2_MASK;  /* выходы */
    GPIOA->DATAOUTCLR = LED1_MASK | LED2_MASK;  /* при старте погашены */
}

/* ------------------------- Основная программа --------------------------- */
int main(void)
{
    uint32_t i;
    uint32_t bit;
    uint8_t b1;
    uint8_t b2;

    SystemInit();
    SystemCoreClockUpdate();

    Timer1_Init1ms();
    GPIO_Init();

    while (1) {
        for (i = 0U; i < SEQ_LEN; i++) {
            b1 = seq1[i];
            b2 = seq2[i];

            for (bit = 0U; bit < 8U; bit++) {
                /* Старший бит элемента выводится первым. */
                if ((b1 & (uint8_t)(0x80U >> bit)) != 0U) {
                    GPIOA->DATAOUTSET = LED1_MASK;
                } else {
                    GPIOA->DATAOUTCLR = LED1_MASK;
                }

                if ((b2 & (uint8_t)(0x80U >> bit)) != 0U) {
                    GPIOA->DATAOUTSET = LED2_MASK;
                } else {
                    GPIOA->DATAOUTCLR = LED2_MASK;
                }

                delay_ms(PERIOD_MS);
            }
        }
    }

    return 0;
}
