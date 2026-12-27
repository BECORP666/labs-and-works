/*==============================================================================
 * Лабораторная работа № 6 (РФБС)
 * Циклическое чтение данных с датчика MPU-9250 по SPI (магнитометр AK8963
 * через вспомогательный I2C-мост MPU-9250), вывод через printf() с RETARGET.
 *
 * Плата: NIIET-DEV-K1921VG015 (К1921ВГ015).
 * SPI0: SCK = PB0, MISO = PB2 (SPI0_RX), MOSI = PB3 (SPI0_TX),
 *       CS = PB1 (программный, активный низкий).
 * Частота SCK = 1 МГц, режим SPI mode 0 (CPOL=0, CPHA=0).
 *
 * Магнитометр AK8963 недоступен напрямую по SPI, поэтому используется
 * внутренний I2C-мастер MPU-9250 (I2C_MST_EN) и слейв I2C_SLV0:
 *   AK8963 = 0x0C, чтение/запись регистров через I2C_SLV0_ADDR/REG/CTRL/DO,
 *   результаты — в EXT_SENS_DATA_00.
 *
 * Код основан на примере НИИЭТ spi_w25q64 (SPI0, mode 0, PB0/PB1/PB2/PB3).
 * Примечание: проверка выполнялась компиляцией и анализом регистров; на
 * реальном датчике программа не запускалась, возможна корректировка задержек.
 *============================================================================*/
#include <K1921VG015.h>
#include <stdint.h>
#include <stdio.h>
#include <system_k1921vg015.h>
#include "retarget.h"

/* ------------------------- Адреса и регистры ----------------------------- */
#define MPU_ADDR                0x68U
#define AK_ADDR                 0x0CU

#define MPU_REG_WHO_AM_I        0x75U
#define MPU_REG_SMPLRT_DIV      0x19U
#define MPU_REG_CONFIG          0x1AU
#define MPU_REG_INT_PIN_CFG     0x37U
#define MPU_REG_I2C_MST_CTRL    0x24U
#define MPU_REG_I2C_SLV0_ADDR   0x25U
#define MPU_REG_I2C_SLV0_REG    0x26U
#define MPU_REG_I2C_SLV0_CTRL   0x27U
#define MPU_REG_EXT_SENS_DATA_00 0x49U
#define MPU_REG_I2C_MST_STATUS  0x36U
#define MPU_REG_I2C_SLV0_DO     0x63U
#define MPU_REG_USER_CTRL       0x6AU
#define MPU_REG_PWR_MGMT_1      0x6BU
#define MPU_REG_PWR_MGMT_2      0x6CU

#define AK_REG_WIA              0x00U
#define AK_REG_ST1              0x02U
#define AK_REG_HXL              0x03U
#define AK_REG_CNTL1            0x0AU
#define AK_REG_CNTL2            0x0BU
#define AK_REG_AS_AX            0x10U
#define AK_REG_AS_AY            0x11U
#define AK_REG_AS_AZ            0x12U
#define AK_REG_ST2              0x09U

/* ------------------------- Параметры ------------------------------------- */
#define SPI_CS_PIN              1U
#define SPI_CS_MASK             (1U << SPI_CS_PIN)
#define SPI_SCK_PIN             0U
#define SPI_MISO_PIN            2U
#define SPI_MOSI_PIN            3U
#define SPI_DIV1                8U          /* CPSDVSR */
#define SPI_DIV2                1U          /* SCR; 16 МГц/(8*2)=1 МГц */

#define AK_DELAY_MS             20U
#define LOOP_DELAY_MS           100U

/* ------------------------- Вспомогательные функции ----------------------- */
static void delay_ms(uint32_t ms)
{
    volatile uint32_t i;
    while (ms-- > 0U) {
        for (i = 0U; i < (SystemCoreClock / 1000U); i++) {
            __asm__ volatile ("nop");
        }
    }
}

static void delay_us(uint32_t us)
{
    volatile uint32_t i;
    while (us-- > 0U) {
        for (i = 0U; i < (SystemCoreClock / 1000000U); i++) {
            __asm__ volatile ("nop");
        }
    }
}

/* ------------------------- SPI0 ------------------------------------------ */
static void spi_init(void)
{
    RCU->CGCFGAHB_bit.GPIOBEN  = 1U;
    RCU->RSTDISAHB_bit.GPIOBEN = 1U;

    RCU->SPICLKCFG[0].SPICLKCFG_bit.RSTDIS = 0U;
    RCU->RSTDISAHB_bit.SPI0EN = 0U;
    RCU->CGCFGAHB_bit.SPI0EN  = 1U;
    RCU->RSTDISAHB_bit.SPI0EN = 1U;
    RCU->SPICLKCFG[0].SPICLKCFG_bit.CLKSEL = RCU_SPICLKCFG_CLKSEL_HSE;
    RCU->SPICLKCFG[0].SPICLKCFG_bit.CLKEN  = 1U;
    RCU->SPICLKCFG[0].SPICLKCFG_bit.RSTDIS = 1U;

    SPI0->CPSR_bit.CPSDVSR = SPI_DIV1;
    SPI0->CR0_bit.SCR  = SPI_DIV2;
    SPI0->CR0_bit.SPO  = 0U;            /* mode 0: CPOL = 0 */
    SPI0->CR0_bit.SPH  = 0U;            /* mode 0: CPHA = 0 */
    SPI0->CR0_bit.FRF  = 0U;            /* SPI */
    SPI0->CR0_bit.DSS  = 7U;            /* 8 бит */
    SPI0->CR1_bit.MS   = 0U;            /* мастер */

    /* PB0 = SCK, PB2 = MISO, PB3 = MOSI: альтернативная функция 1.
       PB1 = FSS/CS: обычный GPIO-выход, управляется программно. */
    GPIOB->ALTFUNCSET = GPIO_ALTFUNCSET_PIN0_Msk
                      | GPIO_ALTFUNCSET_PIN2_Msk
                      | GPIO_ALTFUNCSET_PIN3_Msk;
    GPIOB->ALTFUNCNUM_bit.PIN0 = 1U;
    GPIOB->ALTFUNCNUM_bit.PIN2 = 1U;
    GPIOB->ALTFUNCNUM_bit.PIN3 = 1U;
    GPIOB->ALTFUNCCLR = SPI_CS_MASK;
    GPIOB->OUTENSET   = SPI_CS_MASK;
    GPIOB->DATAOUTSET = SPI_CS_MASK;    /* CS = 1 (не выбран) */

    while (SPI0->SR_bit.RNE != 0U) {
        (void)SPI0->DR;                 /* очистить приёмный буфер */
    }

    SPI0->CR1_bit.SSE = 1U;
}

static uint8_t spi_xfer(uint8_t data)
{
    while (SPI0->SR_bit.TNF == 0U) {
        /* ожидание места в передающем буфере */
    }
    SPI0->DR = data;
    while (SPI0->SR_bit.RNE == 0U) {
        /* ожидание приёма */
    }
    return (uint8_t)SPI0->DR;
}

static void spi_select(void)
{
    GPIOB->DATAOUTCLR = SPI_CS_MASK;
    delay_us(2U);
}

static void spi_deselect(void)
{
    while (SPI0->SR_bit.BSY != 0U) {
        /* дождаться окончания сдвига */
    }
    GPIOB->DATAOUTSET = SPI_CS_MASK;
    delay_us(2U);
}

/* ------------------------- MPU-9250 по SPI ------------------------------- */
static void mpu_write_reg(uint8_t reg, uint8_t val)
{
    spi_select();
    (void)spi_xfer((uint8_t)(reg & 0x7FU));
    (void)spi_xfer(val);
    spi_deselect();
}

static void mpu_read_regs(uint8_t reg, uint8_t *buf, uint8_t len)
{
    uint8_t i;

    spi_select();
    (void)spi_xfer((uint8_t)(reg | 0x80U));
    for (i = 0U; i < len; i++) {
        buf[i] = spi_xfer(0x00U);
    }
    spi_deselect();
}

/* ------------------------- Доступ к AK8963 через AUX I2C ----------------- */
static void mpu_aux_write(uint8_t reg, uint8_t val)
{
    mpu_write_reg(MPU_REG_I2C_SLV0_ADDR, AK_ADDR);          /* запись */
    mpu_write_reg(MPU_REG_I2C_SLV0_REG, reg);
    mpu_write_reg(MPU_REG_I2C_SLV0_DO, val);
    mpu_write_reg(MPU_REG_I2C_SLV0_CTRL, 0x81U);            /* enable, 1 байт */
    delay_ms(AK_DELAY_MS);
    mpu_write_reg(MPU_REG_I2C_SLV0_CTRL, 0x00U);            /* выключить */
}

static void mpu_aux_read(uint8_t reg, uint8_t *buf, uint8_t len)
{
    mpu_write_reg(MPU_REG_I2C_SLV0_ADDR, (uint8_t)(0x80U | AK_ADDR));
    mpu_write_reg(MPU_REG_I2C_SLV0_REG, reg);
    mpu_write_reg(MPU_REG_I2C_SLV0_CTRL, (uint8_t)(0x80U | len));
    delay_ms(AK_DELAY_MS);
    mpu_read_regs(MPU_REG_EXT_SENS_DATA_00, buf, len);
    mpu_write_reg(MPU_REG_I2C_SLV0_CTRL, 0x00U);
}

/* ------------------------- Инициализация датчика ------------------------- */
static int sensor_init(float asa[3])
{
    uint8_t who;
    uint8_t wia;
    uint8_t asa_raw[3];
    uint8_t mst_status;
    uint8_t i;

    mpu_read_regs(MPU_REG_WHO_AM_I, &who, 1U);
    printf("MPU-9250 WHO_AM_I = 0x%02X (ожидается 0x71)\n", (unsigned)who);
    if (who != 0x71U) {
        return -1;
    }

    mpu_write_reg(MPU_REG_PWR_MGMT_1, 0x80U);   /* сброс */
    delay_ms(100U);
    mpu_write_reg(MPU_REG_PWR_MGMT_1, 0x01U);   /* PLL, выход из сна */
    mpu_write_reg(MPU_REG_PWR_MGMT_2, 0x00U);
    mpu_write_reg(MPU_REG_SMPLRT_DIV, 0x09U);   /* 1 кГц / 10 = 100 Гц */
    mpu_write_reg(MPU_REG_CONFIG, 0x03U);       /* DLPF 44 Гц */
    delay_ms(20U);

    /* В SPI-режиме: включить AUX I2C master и отключить основной I2C. */
    mpu_write_reg(MPU_REG_USER_CTRL, 0x30U);    /* I2C_MST_EN | I2C_IF_DIS */
    mpu_write_reg(MPU_REG_INT_PIN_CFG, 0x00U);  /* bypass выключен */
    mpu_write_reg(MPU_REG_I2C_MST_CTRL, 0x0DU); /* AUX I2C 400 кГц */
    delay_ms(10U);

    /* Проверка связи с AK8963 через AUX I2C. */
    mpu_aux_read(AK_REG_WIA, &wia, 1U);
    printf("AK8963 WIA = 0x%02X (ожидается 0x48)\n", (unsigned)wia);
    if (wia != 0x48U) {
        return -2;
    }

    /* Программный сброс AK8963 и перевод в Power-down. */
    mpu_aux_write(AK_REG_CNTL2, 0x01U);        /* SRST = 1 */
    delay_ms(20U);
    mpu_aux_write(AK_REG_CNTL1, 0x00U);
    delay_ms(20U);

    /* Заводские коэффициенты ASA. */
    mpu_aux_write(AK_REG_CNTL1, 0x0FU);        /* Fuse ROM access */
    delay_ms(20U);
    mpu_aux_read(AK_REG_AS_AX, asa_raw, 3U);
    mpu_aux_write(AK_REG_CNTL1, 0x00U);        /* Power-down */
    delay_ms(20U);

    for (i = 0U; i < 3U; i++) {
        asa[i] = ((float)asa_raw[i] - 128.0f) * 0.5f / 128.0f + 1.0f;
    }
    printf("AK8963 ASA = 0x%02X, 0x%02X, 0x%02X (поправка учтена в расчёте)\n",
           (unsigned)asa_raw[0], (unsigned)asa_raw[1], (unsigned)asa_raw[2]);

    mpu_read_regs(MPU_REG_I2C_MST_STATUS, &mst_status, 1U);
    printf("I2C_MST_STATUS = 0x%02X\n", (unsigned)mst_status);

    return 0;
}

/* ------------------------- Основная программа --------------------------- */
int main(void)
{
    uint8_t buf[8];
    float asa[3];
    int rc;
    int16_t raw_x;
    int16_t raw_y;
    int16_t raw_z;
    float bx;
    float by;
    float bz;
    int32_t bx100;
    int32_t by100;
    int32_t bz100;

    SystemInit();
    SystemCoreClockUpdate();
    retarget_init();

    printf("\n=== РФБС, ЛР6: MPU-9250 по SPI, магнитометр AK8963 через AUX I2C ===\n");
    printf("SYSCLK = %lu Гц; SPI0: SCK=PB0, MISO=PB2, MOSI=PB3, CS=PB1, 1 МГц, mode 0\n",
           (unsigned long)SystemCoreClock);
    printf("MPU-9250 = 0x68, AK8963 = 0x0C; одиночное 16-битное измерение\n");

    spi_init();

    rc = sensor_init(asa);
    if (rc != 0) {
        printf("Ошибка инициализации датчика: %d\n", rc);
        while (1) {
            delay_ms(1000U);
        }
    }

    while (1) {
        /* Запуск одиночного измерения AK8963 через AUX I2C. */
        mpu_aux_write(AK_REG_CNTL1, 0x11U);
        delay_ms(AK_DELAY_MS);

        /* ST1, HXL, HXH, HYL, HYH, HZL, HZH, ST2 */
        mpu_aux_read(AK_REG_ST1, buf, 8U);

        if ((buf[0] & 0x01U) == 0U) {
            printf("AK8963: данные не готовы (ST1=0x%02X)\n", (unsigned)buf[0]);
            delay_ms(LOOP_DELAY_MS);
            continue;
        }

        if ((buf[7] & 0x08U) != 0U) {
            printf("AK8963: переполнение магнитного поля (ST2=0x%02X)\n",
                   (unsigned)buf[7]);
            delay_ms(LOOP_DELAY_MS);
            continue;
        }

        raw_x = (int16_t)(((uint16_t)buf[2] << 8) | (uint16_t)buf[1]);
        raw_y = (int16_t)(((uint16_t)buf[4] << 8) | (uint16_t)buf[3]);
        raw_z = (int16_t)(((uint16_t)buf[6] << 8) | (uint16_t)buf[5]);

        bx = (float)raw_x * 0.15f * asa[0];
        by = (float)raw_y * 0.15f * asa[1];
        bz = (float)raw_z * 0.15f * asa[2];

        bx100 = (int32_t)(bx * 100.0f + ((bx >= 0.0f) ? 0.5f : -0.5f));
        by100 = (int32_t)(by * 100.0f + ((by >= 0.0f) ? 0.5f : -0.5f));
        bz100 = (int32_t)(bz * 100.0f + ((bz >= 0.0f) ? 0.5f : -0.5f));

        printf("ST1=0x%02X ST2=0x%02X raw=(%d,%d,%d) "
               "B(0.01 мкТл)=(%ld,%ld,%ld)\n",
               (unsigned)buf[0], (unsigned)buf[7],
               (int)raw_x, (int)raw_y, (int)raw_z,
               (long)bx100, (long)by100, (long)bz100);

        delay_ms(LOOP_DELAY_MS);
    }

    return 0;
}
