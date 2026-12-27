/*==============================================================================
 * Курсовая работа по дисциплине «Расширение функциональности беспилотных
 * систем», вариант 9.
 *
 * Задание:
 *   датчик 2 — MPU-9250, магнитное поле;
 *   фильтр 6 — медианный фильтр;
 *   действие 2 — вывод результата на 8 семисегментных индикаторов TM1638.
 *   Для магнитометра нужно рассчитать угол между измеренным значением и
 *   направлением магнитного поля для г. Воронеж.
 *
 * Плата: NIIET-DEV-K1921VG015 (К1921ВГ015).
 * MPU-9250: I2C, SCL = PC12, SDA = PC13, адрес 0x68; AK8963 — 0x0C.
 * TM1638: CLK = PA8, DIO = PA9, STB = PA10.
 * UART0: PA1 (TX), PA0 (RX), 115200 8N1 — для отладочного printf().
 *
 * Оси датчика при проверке: X — на север, Y — на восток, Z — вверх
 * (плата лежит горизонтально, датчик сверху). Для местной системы NED
 * (север, восток, вниз) ось Z инвертируется: MAG_Z_SIGN = -1.
 *
 * Направление магнитного поля для Воронежа взято по IGRF-14 на 27.12.2026
 * для точки 51.67 с.ш., 39.19 в.д.: склонение +10.44°, наклонение +69.05°
 * (вниз). Подробности — в отчёте.
 *
 * Примечание: проверка выполнялась сборкой и расчётами; на реальной плате
 * программа не запускалась.
 *============================================================================*/
#include <K1921VG015.h>
#include <stdint.h>
#include <stdio.h>
#include <math.h>
#include <system_k1921vg015.h>
#include "retarget.h"

/* ------------------------- Адреса и регистры ----------------------------- */
#define MPU_ADDR                0x68U
#define AK_ADDR                 0x0CU

#define MPU_REG_WHO_AM_I        0x75U
#define MPU_REG_PWR_MGMT_1      0x6BU
#define MPU_REG_INT_PIN_CFG     0x37U
#define MPU_REG_USER_CTRL       0x6AU

#define AK_REG_WIA              0x00U
#define AK_REG_ST1              0x02U
#define AK_REG_CNTL1            0x0AU
#define AK_REG_CNTL2            0x0BU
#define AK_REG_AS_AX            0x10U
#define AK_REG_ST2              0x09U

/* ------------------------- Параметры ------------------------------------- */
#define I2C_TIMEOUT             300000U
#define I2C_FS_HZ               100000U
#define MAG_DELAY_MS            15U
#define LOOP_DELAY_MS           100U

/* IGRF-14, Воронеж, 27.12.2026 */
#define MAG_DECL_DEG            10.44f
#define MAG_INCL_DEG            69.05f
#define PI_F                    3.14159265f

/* Оси датчика: X — север, Y — восток, Z — вверх; для NED Z инвертируется. */
#define MAG_X_SIGN              1.0f
#define MAG_Y_SIGN              1.0f
#define MAG_Z_SIGN              (-1.0f)

/* ------------------------- TM1638 --------------------------------------- */
#define TM_CLK_PIN              8U
#define TM_DIO_PIN              9U
#define TM_STB_PIN              10U
#define TM_CLK_MSK              (1U << TM_CLK_PIN)
#define TM_DIO_MSK              (1U << TM_DIO_PIN)
#define TM_STB_MSK              (1U << TM_STB_PIN)
#define TM_LINES_MSK            (TM_CLK_MSK | TM_DIO_MSK | TM_STB_MSK)

/* ------------------------- Коды ошибок I2C ------------------------------- */
#define I2C_OK                  0
#define I2C_ERR_TIMEOUT         (-1)
#define I2C_ERR_NACK            (-2)
#define I2C_ERR_STATE           (-3)
#define I2C_ERR_BUSY            (-4)
#define I2C_ERR_PARAM           (-5)

/* ------------------------- Задержки -------------------------------------- */
static void delay_ms(uint32_t ms)
{
    volatile uint32_t i;
    while (ms-- > 0U) {
        for (i = 0U; i < (SystemCoreClock / 1000U); i++) {
            __asm__ volatile ("nop");
        }
    }
}

static void tm_delay_us(uint32_t us)
{
    volatile uint32_t n = us * (SystemCoreClock / 1000000U) / 4U;
    while (n-- > 0U) {
    }
}

/* ------------------------- I2C: блокирующие операции --------------------- */
static void i2c_clear_int(void)
{
    I2C->CTL0 = I2C_CTL0_CLRST_Msk | I2C_CTL0_INTEN_Msk;
}

static int i2c_wait_int(uint8_t *mode)
{
    uint32_t timeout = I2C_TIMEOUT;
    while (timeout-- > 0U) {
        if (I2C->ST_bit.INT != 0U) {
            *mode = (uint8_t)I2C->ST_bit.MODE;
            return I2C_OK;
        }
    }
    return I2C_ERR_TIMEOUT;
}

static int i2c_wait_free(void)
{
    uint32_t timeout = I2C_TIMEOUT;
    while (timeout-- > 0U) {
        if (I2C->CST_bit.BB == 0U) {
            return I2C_OK;
        }
    }
    return I2C_ERR_TIMEOUT;
}

static void i2c_init(void)
{
    uint32_t freq_calc;

    RCU->CGCFGAHB_bit.GPIOCEN  = 1U;
    RCU->RSTDISAHB_bit.GPIOCEN = 1U;

    GPIOC->ALTFUNCSET = GPIO_ALTFUNCSET_PIN12_Msk | GPIO_ALTFUNCSET_PIN13_Msk;
    GPIOC->ALTFUNCNUM_bit.PIN12 = 1U;
    GPIOC->ALTFUNCNUM_bit.PIN13 = 1U;
    GPIOC->OUTMODE_bit.PIN12 = 1U;
    GPIOC->OUTMODE_bit.PIN13 = 1U;
    GPIOC->PULLMODE |= 0x3000U;

    RCU->CGCFGAPB_bit.I2CEN  = 1U;
    RCU->RSTDISAPB_bit.I2CEN = 1U;

    freq_calc = SystemCoreClock / (4U * I2C_FS_HZ);
    I2C->CTL1_bit.SCLFRQ = freq_calc & 0x7FU;
    I2C->CTL3_bit.SCLFRQ = freq_calc >> 7U;

    I2C->CTL1_bit.ENABLE = 1U;
    I2C->CTL0_bit.INTEN  = 1U;
}

static int i2c_start(void)
{
    uint8_t mode;
    int rc;

    rc = i2c_wait_free();
    if (rc != I2C_OK) {
        return rc;
    }
    I2C->CTL0 = I2C_CTL0_INTEN_Msk | I2C_CTL0_START_Msk;
    rc = i2c_wait_int(&mode);
    if (rc != I2C_OK) {
        return rc;
    }
    return (mode == I2C_ST_MODE_STDONE) ? I2C_OK : I2C_ERR_STATE;
}

static int i2c_send_addr(uint8_t dev, uint8_t read)
{
    uint8_t mode;
    int rc;

    I2C->SDA = (uint8_t)((dev << 1) | (read ? 1U : 0U));
    i2c_clear_int();
    rc = i2c_wait_int(&mode);
    if (rc != I2C_OK) {
        return rc;
    }
    if (mode == I2C_ST_MODE_MTADNA || mode == I2C_ST_MODE_MRADNA) {
        return I2C_ERR_NACK;
    }
    if (read) {
        return (mode == I2C_ST_MODE_MRADPA) ? I2C_OK : I2C_ERR_STATE;
    }
    return (mode == I2C_ST_MODE_MTADPA) ? I2C_OK : I2C_ERR_STATE;
}

static int i2c_send_data(uint8_t data)
{
    uint8_t mode;
    int rc;

    I2C->SDA = data;
    i2c_clear_int();
    rc = i2c_wait_int(&mode);
    if (rc != I2C_OK) {
        return rc;
    }
    if (mode == I2C_ST_MODE_MTDANA) {
        return I2C_ERR_NACK;
    }
    return (mode == I2C_ST_MODE_MTDAPA) ? I2C_OK : I2C_ERR_STATE;
}

static int i2c_restart(void)
{
    uint8_t mode;
    int rc;

    I2C->CTL0 = I2C_CTL0_CLRST_Msk | I2C_CTL0_INTEN_Msk | I2C_CTL0_START_Msk;
    rc = i2c_wait_int(&mode);
    if (rc != I2C_OK) {
        return rc;
    }
    return (mode == I2C_ST_MODE_RSDONE) ? I2C_OK : I2C_ERR_STATE;
}

static int i2c_stop(void)
{
    I2C->CTL0 = I2C_CTL0_CLRST_Msk | I2C_CTL0_INTEN_Msk | I2C_CTL0_STOP_Msk;
    return i2c_wait_free();
}

static int i2c_write_reg(uint8_t dev, uint8_t reg,
                         const uint8_t *data, uint8_t len)
{
    uint8_t i;
    int rc;

    rc = i2c_start();
    if (rc == I2C_OK) {
        rc = i2c_send_addr(dev, 0U);
    }
    if (rc == I2C_OK) {
        rc = i2c_send_data(reg);
    }
    for (i = 0U; (i < len) && (rc == I2C_OK); i++) {
        rc = i2c_send_data(data[i]);
    }
    (void)i2c_stop();
    return rc;
}

static int i2c_read_reg(uint8_t dev, uint8_t reg, uint8_t *data, uint8_t len)
{
    uint8_t mode;
    uint8_t i;
    int rc;

    if (data == 0 || len == 0U) {
        return I2C_ERR_PARAM;
    }

    rc = i2c_start();
    if (rc == I2C_OK) {
        rc = i2c_send_addr(dev, 0U);
    }
    if (rc == I2C_OK) {
        rc = i2c_send_data(reg);
    }
    if (rc == I2C_OK) {
        rc = i2c_restart();
    }
    if (rc == I2C_OK) {
        rc = i2c_send_addr(dev, 1U);
    }

    for (i = 0U; (i < len) && (rc == I2C_OK); i++) {
        uint8_t nack = (i == (uint8_t)(len - 1U)) ? 1U : 0U;

        I2C->CTL0 = I2C_CTL0_CLRST_Msk | I2C_CTL0_INTEN_Msk
                  | (nack ? I2C_CTL0_ACK_Msk : 0U);
        rc = i2c_wait_int(&mode);
        if (rc != I2C_OK) {
            break;
        }
        if (mode != (nack ? I2C_ST_MODE_MRDANA : I2C_ST_MODE_MRDAPA)) {
            rc = I2C_ERR_STATE;
            break;
        }
        data[i] = (uint8_t)I2C->SDA;
    }

    (void)i2c_stop();
    return rc;
}

/* ------------------------- MPU-9250 / AK8963 ----------------------------- */
static int mpu_write_reg(uint8_t reg, uint8_t val)
{
    return i2c_write_reg(MPU_ADDR, reg, &val, 1U);
}

static int mpu_read_regs(uint8_t reg, uint8_t *buf, uint8_t len)
{
    return i2c_read_reg(MPU_ADDR, reg, buf, len);
}

static int ak_write_reg(uint8_t reg, uint8_t val)
{
    return i2c_write_reg(AK_ADDR, reg, &val, 1U);
}

static int ak_read_regs(uint8_t reg, uint8_t *buf, uint8_t len)
{
    return i2c_read_reg(AK_ADDR, reg, buf, len);
}

static int sensor_init(float asa[3])
{
    uint8_t who;
    uint8_t wia;
    uint8_t asa_raw[3];
    uint8_t i;
    int rc;

    rc = mpu_write_reg(MPU_REG_PWR_MGMT_1, 0x80U);
    if (rc != I2C_OK) {
        return rc;
    }
    delay_ms(100U);

    rc = mpu_write_reg(MPU_REG_PWR_MGMT_1, 0x00U);
    if (rc != I2C_OK) {
        return rc;
    }
    delay_ms(20U);

    rc = mpu_read_regs(MPU_REG_WHO_AM_I, &who, 1U);
    if (rc != I2C_OK) {
        return rc;
    }
    printf("MPU-9250 WHO_AM_I = 0x%02X (нужно 0x71)\n", (unsigned)who);
    if (who != 0x71U) {
        return I2C_ERR_STATE;
    }

    rc = mpu_write_reg(MPU_REG_USER_CTRL, 0x00U);
    if (rc != I2C_OK) {
        return rc;
    }
    rc = mpu_write_reg(MPU_REG_INT_PIN_CFG, 0x02U);
    if (rc != I2C_OK) {
        return rc;
    }
    delay_ms(10U);

    rc = ak_read_regs(AK_REG_WIA, &wia, 1U);
    if (rc != I2C_OK) {
        return rc;
    }
    printf("AK8963 WIA = 0x%02X (нужно 0x48)\n", (unsigned)wia);
    if (wia != 0x48U) {
        return I2C_ERR_STATE;
    }

    rc = ak_write_reg(AK_REG_CNTL2, 0x01U);
    if (rc != I2C_OK) {
        return rc;
    }
    delay_ms(10U);

    rc = ak_write_reg(AK_REG_CNTL1, 0x00U);
    if (rc != I2C_OK) {
        return rc;
    }
    delay_ms(5U);

    rc = ak_write_reg(AK_REG_CNTL1, 0x0FU);
    if (rc != I2C_OK) {
        return rc;
    }
    delay_ms(10U);

    rc = ak_read_regs(AK_REG_AS_AX, asa_raw, 3U);
    if (rc != I2C_OK) {
        return rc;
    }

    rc = ak_write_reg(AK_REG_CNTL1, 0x00U);
    if (rc != I2C_OK) {
        return rc;
    }
    delay_ms(5U);

    for (i = 0U; i < 3U; i++) {
        asa[i] = ((float)asa_raw[i] - 128.0f) * 0.5f / 128.0f + 1.0f;
    }
    printf("AK8963 ASA = 0x%02X, 0x%02X, 0x%02X\n",
           (unsigned)asa_raw[0], (unsigned)asa_raw[1], (unsigned)asa_raw[2]);
    return I2C_OK;
}

/* Одно измерение магнитометра. Возвращает 0 при успехе. */
static int read_mag(float *bx, float *by, float *bz, const float asa[3])
{
    uint8_t buf[8];
    int16_t rx, ry, rz;
    int rc;

    rc = ak_write_reg(AK_REG_CNTL1, 0x11U);
    if (rc != I2C_OK) {
        return rc;
    }
    delay_ms(MAG_DELAY_MS);

    rc = ak_read_regs(AK_REG_ST1, buf, 8U);
    if (rc != I2C_OK) {
        return rc;
    }
    if ((buf[0] & 0x01U) == 0U) {
        return -10;
    }
    if ((buf[7] & 0x08U) != 0U) {
        return -11;
    }
    if ((buf[7] & 0x10U) == 0U) {
        return -12;
    }

    rx = (int16_t)(((uint16_t)buf[2] << 8) | (uint16_t)buf[1]);
    ry = (int16_t)(((uint16_t)buf[4] << 8) | (uint16_t)buf[3]);
    rz = (int16_t)(((uint16_t)buf[6] << 8) | (uint16_t)buf[5]);

    *bx = (float)rx * 0.15f * asa[0] * MAG_X_SIGN;
    *by = (float)ry * 0.15f * asa[1] * MAG_Y_SIGN;
    *bz = (float)rz * 0.15f * asa[2] * MAG_Z_SIGN;
    return 0;
}

/* ------------------------- Медианный фильтр ------------------------------ */
static float bx_hist[3];
static float by_hist[3];
static float bz_hist[3];

static float median3f(float a, float b, float c)
{
    float t;

    if (a > b) { t = a; a = b; b = t; }
    if (b > c) { t = b; b = c; c = t; }
    if (a > b) { t = a; a = b; b = t; }
    return b;
}

static void filter_push(float x, float y, float z)
{
    bx_hist[2] = bx_hist[1];
    bx_hist[1] = bx_hist[0];
    bx_hist[0] = x;

    by_hist[2] = by_hist[1];
    by_hist[1] = by_hist[0];
    by_hist[0] = y;

    bz_hist[2] = bz_hist[1];
    bz_hist[1] = bz_hist[0];
    bz_hist[0] = z;
}

/* ------------------------- Угол к направлению поля ----------------------- */
static float angle_to_voronezh(float bx, float by, float bz)
{
    const float D = MAG_DECL_DEG * PI_F / 180.0f;
    const float I = MAG_INCL_DEG * PI_F / 180.0f;
    const float rn = cosf(I) * cosf(D);
    const float re = cosf(I) * sinf(D);
    const float rd = sinf(I);
    float norm = sqrtf(bx * bx + by * by + bz * bz);
    float dot;

    if (norm < 1.0f) {
        return -1.0f;
    }
    dot = (bx * rn + by * re + bz * rd) / norm;
    if (dot > 1.0f) {
        dot = 1.0f;
    }
    if (dot < -1.0f) {
        dot = -1.0f;
    }
    return acosf(dot) * 180.0f / PI_F;
}

/* ------------------------- TM1638 --------------------------------------- */
static void tm_gpio_init(void)
{
    RCU->CGCFGAHB_bit.GPIOAEN  = 1U;
    RCU->RSTDISAHB_bit.GPIOAEN = 1U;

    GPIOA->ALTFUNCCLR = TM_LINES_MSK;
    GPIOA->OUTENSET   = TM_LINES_MSK;
    GPIOA->DATAOUTSET = TM_LINES_MSK;   /* STB=1, CLK=1, DIO=1 */
}

static void tm_send_byte(uint8_t data)
{
    uint8_t i;

    for (i = 0U; i < 8U; i++) {
        GPIOA->DATAOUTCLR = TM_CLK_MSK;
        if ((data & (uint8_t)(1U << i)) != 0U) {
            GPIOA->DATAOUTSET = TM_DIO_MSK;
        } else {
            GPIOA->DATAOUTCLR = TM_DIO_MSK;
        }
        tm_delay_us(2U);
        GPIOA->DATAOUTSET = TM_CLK_MSK;
        tm_delay_us(2U);
    }
}

static void tm_send_command(uint8_t cmd)
{
    GPIOA->DATAOUTSET = TM_CLK_MSK | TM_DIO_MSK;
    GPIOA->DATAOUTCLR = TM_STB_MSK;
    tm_delay_us(2U);
    tm_send_byte(cmd);
    GPIOA->DATAOUTSET = TM_STB_MSK;
    tm_delay_us(5U);
}

static void tm_write_segments(const uint8_t seg[8])
{
    uint8_t i;

    tm_send_command(0x40U);             /* запись display RAM, автоинкремент */

    GPIOA->DATAOUTSET = TM_CLK_MSK | TM_DIO_MSK;
    GPIOA->DATAOUTCLR = TM_STB_MSK;
    tm_delay_us(2U);
    tm_send_byte(0xC0U);                /* адрес первого разряда */
    for (i = 0U; i < 8U; i++) {
        tm_send_byte(seg[i]);           /* сегменты разряда */
        tm_send_byte(0x00U);            /* LED-байт этого разряда */
    }
    GPIOA->DATAOUTSET = TM_STB_MSK;
    tm_delay_us(5U);

    tm_send_command(0x8FU);             /* включить, максимальная яркость */
}

static void tm_display_angle(float angle)
{
    static const uint8_t seg_digits[10] = {
        0x3FU, 0x06U, 0x5BU, 0x4FU, 0x66U,
        0x6DU, 0x7DU, 0x07U, 0x7FU, 0x6FU
    };
    uint8_t seg[8];
    int32_t val;
    int32_t whole;

    if (angle < 0.0f) {
        angle = 0.0f;
    }
    if (angle > 180.0f) {
        angle = 180.0f;
    }
    val = (int32_t)(angle * 100.0f + 0.5f);
    if (val > 18000) {
        val = 18000;
    }
    whole = val / 100;

    seg[0] = 0x00U;                     /* пустой разряд */
    seg[1] = (whole >= 100) ? seg_digits[(whole / 100) % 10] : 0x00U;
    seg[2] = (whole >= 10)  ? seg_digits[(whole / 10) % 10]  : 0x00U;
    seg[3] = (uint8_t)(seg_digits[whole % 10] | 0x80U);  /* точка */
    seg[4] = seg_digits[(val / 10) % 10];
    seg[5] = seg_digits[val % 10];
    seg[6] = 0x63U;                     /* символ градуса: a,b,f,g */
    seg[7] = 0x00U;

    tm_write_segments(seg);
}

static void tm_clear(void)
{
    static const uint8_t zero[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    tm_write_segments(zero);
}

/* ------------------------- Основная программа ---------------------------- */
int main(void)
{
    float asa[3];
    float bx, by, bz;
    float fx, fy, fz;
    float angle;
    uint8_t got;
    int rc;
    int32_t fx100, fy100, fz100, a100;

    SystemInit();
    SystemCoreClockUpdate();
    retarget_init();

    printf("\n=== Курсовая работа: MPU-9250, медианный фильтр, TM1638 ===\n");
    printf("Воронеж: склонение +10.44, наклонение +69.05 (IGRF-14)\n");

    i2c_init();
    rc = sensor_init(asa);
    if (rc != I2C_OK) {
        printf("Ошибка инициализации датчика: %d\n", rc);
        while (1) {
            delay_ms(1000U);
        }
    }

    tm_gpio_init();
    tm_clear();

    /* Набираем три отсчёта, чтобы медианный фильтр был готов. */
    got = 0U;
    while (got < 3U) {
        if (read_mag(&bx, &by, &bz, asa) == 0) {
            filter_push(bx, by, bz);
            got++;
        }
        delay_ms(50U);
    }

    while (1) {
        rc = read_mag(&bx, &by, &bz, asa);
        if (rc == 0) {
            filter_push(bx, by, bz);

            fx = median3f(bx_hist[0], bx_hist[1], bx_hist[2]);
            fy = median3f(by_hist[0], by_hist[1], by_hist[2]);
            fz = median3f(bz_hist[0], bz_hist[1], bz_hist[2]);

            angle = angle_to_voronezh(fx, fy, fz);
            if (angle >= 0.0f) {
                tm_display_angle(angle);

                fx100 = (int32_t)(fx * 100.0f + ((fx >= 0.0f) ? 0.5f : -0.5f));
                fy100 = (int32_t)(fy * 100.0f + ((fy >= 0.0f) ? 0.5f : -0.5f));
                fz100 = (int32_t)(fz * 100.0f + ((fz >= 0.0f) ? 0.5f : -0.5f));
                a100 = (int32_t)(angle * 100.0f + 0.5f);
                printf("B(0.01 мкТл)=(%ld,%ld,%ld) angle=%ld.%02ld\n",
                       (long)fx100, (long)fy100, (long)fz100,
                       (long)(a100 / 100), (long)(a100 % 100));
            }
        } else {
            printf("Ошибка чтения датчика: %d\n", rc);
        }

        delay_ms(LOOP_DELAY_MS);
    }

    return 0;
}
