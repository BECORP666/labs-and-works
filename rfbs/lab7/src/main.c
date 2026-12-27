/*==============================================================================
 * Лабораторная работа № 7 (РФБС)
 * Управление приводом MG996R с использованием ШИМ.
 *
 * Плата: NIIET-DEV-K1921VG015 (К1921ВГ015).
 * Сигнал привода: PC1 (TMR32_OUT1, альтернативная функция 1).
 * Питание привода: внешний источник +5 В, общий провод с GND платы.
 *
 * Период ШИМ: 20 мс (50 Гц).
 * Крайние положения: 0,5 мс (влево) и 2,5 мс (вправо).
 * Между крайними положениями — 30 шагов, интервал 1 с, затем обратно.
 *
 * Примечание: проверка выполнялась расчётом длительностей импульсов и
 * компиляцией; на реальном стенде программа не запускалась.
 *============================================================================*/
#include <K1921VG015.h>
#include <stdint.h>
#include <system_k1921vg015.h>

/* ------------------------- Настраиваемые параметры ----------------------- */
#define SERVO_STEPS         30U         /* число шагов между крайними положениями */
#define STEP_DELAY_MS       1000U       /* интервал между шагами, мс */

#define SERVO_PWM_HZ        50U         /* частота ШИМ, Гц */
#define SERVO_PERIOD_US     20000U      /* период повторения импульсов, мкс */
#define SERVO_MIN_US        500U        /* крайнее левое положение, мкс */
#define SERVO_MAX_US        2500U       /* крайнее правое положение, мкс */

/* ------------------------- TMR1: задержка 1 мс --------------------------- */
static void Timer1_Init1ms(void)
{
    uint32_t period;

    RCU->CGCFGAPB_bit.TMR1EN  = 1U;
    RCU->RSTDISAPB_bit.TMR1EN = 1U;

    TMR1->CTRL_bit.MODE = 0U;
    TMR1->CTRL_bit.CLKSEL = 0U;
    TMR1->CTRL_bit.DIV = 3U;            /* SysClk / 8 */
    TMR1->CTRL_bit.CLR = 1U;
    TMR1->CTRL_bit.CLR = 0U;

    period = (SystemCoreClock / 8U / 1000U);
    if (period == 0U) {
        period = 1U;
    }
    TMR1->CAPCOM[0].VAL = (uint16_t)(period - 1U);

    TMR1->IC_bit.CAP0 = 1U;
    TMR1->CTRL_bit.MODE = 1U;
}

static void delay_ms(uint32_t ms)
{
    while (ms-- > 0U) {
        while (TMR1->RIS_bit.CAP0 == 0U) {
            /* ожидание 1 мс */
        }
        TMR1->IC_bit.CAP0 = 1U;
    }
}

/* ------------------------- TMR32: аппаратный ШИМ ------------------------- */
static uint32_t Servo_TicksFromUs(uint32_t us)
{
    /* TMR32 тактируется от SysClk без предделителя. */
    return (SystemCoreClock / 1000000U) * us;
}

static void Servo_PWM_Init(void)
{
    uint32_t period_ticks;
    uint32_t start_ticks;

    /* GPIOC.1 -> TMR32_OUT1 (альтернативная функция 1) */
    RCU->CGCFGAHB_bit.GPIOCEN  = 1U;
    RCU->RSTDISAHB_bit.GPIOCEN = 1U;
    GPIOC->ALTFUNCNUM_bit.PIN1 = 1U;
    GPIOC->ALTFUNCSET = (1U << 1);
    GPIOC->OUTENSET   = (1U << 1);

    RCU->CGCFGAPB_bit.TMR32EN  = 1U;
    RCU->RSTDISAPB_bit.TMR32EN = 1U;

    TMR32->CTRL_bit.MODE = 0U;          /* остановить */
    TMR32->CTRL_bit.CLKSEL = 0U;        /* SysClk */
    TMR32->CTRL_bit.DIV = 0U;           /* без предделителя */
    TMR32->CTRL_bit.CLR = 1U;
    TMR32->CTRL_bit.CLR = 0U;

    period_ticks = SystemCoreClock / SERVO_PWM_HZ;
    TMR32->CAPCOM[0].VAL = period_ticks - 1U;

    /* OUTMODE = 7 (Reset/Set): высокий уровень от начала периода до
       совпадения с CAPCOM[1].VAL. Длительность импульса = CAPCOM[1].VAL + 1. */
    TMR32->CAPCOM[1].CTRL_bit.CAP     = 0U;
    TMR32->CAPCOM[1].CTRL_bit.OUTMODE = 7U;

    start_ticks = Servo_TicksFromUs(SERVO_MIN_US);
    TMR32->CAPCOM[1].VAL = start_ticks - 1U;

    TMR32->CTRL_bit.MODE = 1U;          /* счёт вверх до CAPCOM[0] */
}

static void Servo_SetPosition(uint32_t step)
{
    uint32_t pulse_us;
    uint32_t pulse_ticks;

    if (step > SERVO_STEPS) {
        step = SERVO_STEPS;
    }

    /* Линейное изменение длительности от 0,5 до 2,5 мс. */
    pulse_us = SERVO_MIN_US
             + ((SERVO_MAX_US - SERVO_MIN_US) * step) / SERVO_STEPS;
    pulse_ticks = Servo_TicksFromUs(pulse_us);

    TMR32->CAPCOM[1].VAL = pulse_ticks - 1U;
}

/* ------------------------- Основная программа --------------------------- */
int main(void)
{
    uint32_t step;

    SystemInit();
    SystemCoreClockUpdate();

    Timer1_Init1ms();
    Servo_PWM_Init();

    while (1) {
        /* Влево -> вправо: 30 шагов, 31 положение. */
        for (step = 0U; step <= SERVO_STEPS; step++) {
            Servo_SetPosition(step);
            delay_ms(STEP_DELAY_MS);
        }

        /* Вправо -> влево: 30 шагов, без повторного удержания правого края. */
        for (step = SERVO_STEPS; step-- > 0U; ) {
            Servo_SetPosition(step);
            delay_ms(STEP_DELAY_MS);
        }
    }

    return 0;
}
