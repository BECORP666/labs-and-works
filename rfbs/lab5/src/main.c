/*==============================================================================
 * Лабораторная работа № 5 (РФБС)
 * Циклическое чтение данных с датчика MPU-9250 (магнитометр AK8963) по I2C,
 * вывод результатов через printf() с RETARGET (UART0, 115200 8N1).
 *
 * Плата: NIIET-DEV-K1921VG015 (К1921ВГ015).
 * I2C: SCL = PC12, SDA = PC13, 100 кГц.
 * Адреса: MPU-9250 0x68 (AD0 = 0), AK8963 0x0C.
 *
 * Магнитометр AK8963 доступен напрямую на шине I2C после включения режима
 * обхода (BYPASS_EN) в MPU-9250. Используется одиночное 16-битное измерение
 * (CNTL1 = 0x11), поэтому каждое значение читается в своём цикле.
 *
 * Код основан на примере НИИЭТ i2c_no_irq (опрос флага INT без прерываний).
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
#define MPU_REG_PWR_MGMT_1      0x6BU
#define MPU_REG_INT_PIN_CFG     0x37U
#define MPU_REG_USER_CTRL       0x6AU

#define AK_REG_WIA              0x00U
#define AK_REG_ST1              0x02U
#define AK_REG_HXL              0x03U
#define AK_REG_CNTL1            0x0AU
#define AK_REG_CNTL2            0x0BU
#define AK_REG_AS_AX           0x10U
#define AK_REG_AS_AY           0x11U
#define AK_REG_AS_AZ           0x12U
#define AK_REG_ST2              0x09U

/* ------------------------- Параметры ------------------------------------- */
#define I2C_TIMEOUT             300000U
#define I2C_FS_HZ               100000U
#define MAG_DELAY_MS            15U
#define LOOP_DELAY_MS           100U

/* Коды ошибок I2C */
#define I2C_OK                  0
#define I2C_ERR_TIMEOUT         (-1)
#define I2C_ERR_NACK            (-2)
#define I2C_ERR_STATE           (-3)
#define I2C_ERR_BUSY            (-4)
#define I2C_ERR_PARAM           (-5)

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

static void i2c_clear_int(void)
{
    /* Сброс флага INT; INTEN оставлен включённым, PLIC не задействован. */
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

/* ------------------------- Инициализация I2C ----------------------------- */
static void i2c_init(void)
{
    uint32_t freq_calc;

    /* PC12 = SCL, PC13 = SDA, альтернативная функция 1, открытый сток. */
    RCU->CGCFGAHB_bit.GPIOCEN  = 1U;
    RCU->RSTDISAHB_bit.GPIOCEN = 1U;

    GPIOC->ALTFUNCSET = GPIO_ALTFUNCSET_PIN12_Msk | GPIO_ALTFUNCSET_PIN13_Msk;
    GPIOC->ALTFUNCNUM_bit.PIN12 = 1U;
    GPIOC->ALTFUNCNUM_bit.PIN13 = 1U;
    GPIOC->OUTMODE_bit.PIN12 = 1U;      /* открытый сток */
    GPIOC->OUTMODE_bit.PIN13 = 1U;
    GPIOC->PULLMODE |= 0x3000U;         /* подтяжки к питанию */

    RCU->CGCFGAPB_bit.I2CEN  = 1U;
    RCU->RSTDISAPB_bit.I2CEN = 1U;

    /* Частота I2C: fSCL = SysClk / (4 * (SCLFRQ + 1)) при стандартном режиме. */
    freq_calc = SystemCoreClock / (4U * I2C_FS_HZ);
    I2C->CTL1_bit.SCLFRQ = freq_calc & 0x7FU;
    I2C->CTL3_bit.SCLFRQ = freq_calc >> 7U;

    I2C->CTL1_bit.ENABLE = 1U;
    I2C->CTL0_bit.INTEN  = 1U;
}

/* ------------------------- Блокирующие транзакции ------------------------ */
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
    if (mode != I2C_ST_MODE_STDONE) {
        return I2C_ERR_STATE;
    }
    return I2C_OK;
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
        if (mode != I2C_ST_MODE_MRADPA) {
            return I2C_ERR_STATE;
        }
    } else {
        if (mode != I2C_ST_MODE_MTADPA) {
            return I2C_ERR_STATE;
        }
    }
    return I2C_OK;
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
    if (mode != I2C_ST_MODE_MTDAPA) {
        return I2C_ERR_STATE;
    }
    return I2C_OK;
}

static int i2c_restart(void)
{
    uint8_t mode;
    int rc;

    /* Повторный START: установить START и сбросить INT. */
    I2C->CTL0 = I2C_CTL0_CLRST_Msk | I2C_CTL0_INTEN_Msk | I2C_CTL0_START_Msk;
    rc = i2c_wait_int(&mode);
    if (rc != I2C_OK) {
        return rc;
    }
    if (mode != I2C_ST_MODE_RSDONE) {
        return I2C_ERR_STATE;
    }
    return I2C_OK;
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

    if ((data == 0) || (len == 0U)) {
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

    /* После MRADPA флаг INT установлен; SCL удерживается в нуле. */
    for (i = 0U; (i < len) && (rc == I2C_OK); i++) {
        uint8_t nack = (i == (uint8_t)(len - 1U)) ? 1U : 0U;

        /* ACK = 0 для промежуточных байт, ACK = 1 для последнего (NACK). */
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

/* ------------------------- Обёртки MPU-9250 / AK8963 --------------------- */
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

/* ------------------------- Инициализация датчика ------------------------- */
static int sensor_init(float asa[3])
{
    uint8_t who;
    uint8_t wia;
    uint8_t asa_raw[3];
    int rc;
    uint8_t i;

    /* Сброс MPU-9250 и выход из спящего режима. */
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
    printf("MPU-9250 WHO_AM_I = 0x%02X (ожидается 0x71)\n", (unsigned)who);
    if (who != 0x71U) {
        return I2C_ERR_STATE;
    }

    /* Включаем обход встроенного I2C-моста: AK8963 виден на общей шине. */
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
    printf("AK8963 WIA = 0x%02X (ожидается 0x48)\n", (unsigned)wia);
    if (wia != 0x48U) {
        return I2C_ERR_STATE;
    }

    /* Программный сброс AK8963 и перевод в Power-down. */
    rc = ak_write_reg(AK_REG_CNTL2, 0x01U);   /* SRST = 1 */
    if (rc != I2C_OK) {
        return rc;
    }
    delay_ms(10U);

    rc = ak_write_reg(AK_REG_CNTL1, 0x00U);   /* Power-down */
    if (rc != I2C_OK) {
        return rc;
    }
    delay_ms(5U);

    /* Заводские коэффициенты чувствительности ASA: только в режиме Fuse ROM. */
    rc = ak_write_reg(AK_REG_CNTL1, 0x0FU);   /* Fuse ROM access mode */
    if (rc != I2C_OK) {
        return rc;
    }
    delay_ms(10U);

    rc = ak_read_regs(AK_REG_AS_AX, asa_raw, 3U);
    if (rc != I2C_OK) {
        return rc;
    }

    rc = ak_write_reg(AK_REG_CNTL1, 0x00U);    /* Power-down */
    if (rc != I2C_OK) {
        return rc;
    }
    delay_ms(5U);

    for (i = 0U; i < 3U; i++) {
        asa[i] = ((float)asa_raw[i] - 128.0f) * 0.5f / 128.0f + 1.0f;
    }

    printf("AK8963 ASA = 0x%02X, 0x%02X, 0x%02X (поправка учтена в расчёте)\n",
           (unsigned)asa_raw[0], (unsigned)asa_raw[1], (unsigned)asa_raw[2]);

    return I2C_OK;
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

    printf("\n=== РФБС, ЛР5: MPU-9250 / AK8963 по I2C ===\n");
    printf("SYSCLK = %lu Гц; I2C: SCL=PC12, SDA=PC13, %lu Гц\n",
           (unsigned long)SystemCoreClock, (unsigned long)I2C_FS_HZ);
    printf("MPU-9250 = 0x68, AK8963 = 0x0C, 16-битное одиночное измерение\n");

    i2c_init();

    rc = sensor_init(asa);
    if (rc != I2C_OK) {
        printf("Ошибка инициализации датчика: %d\n", rc);
        while (1) {
            delay_ms(1000U);
        }
    }

    while (1) {
        /* Запуск одиночного 16-битного измерения магнитометра. */
        rc = ak_write_reg(AK_REG_CNTL1, 0x11U);
        if (rc != I2C_OK) {
            printf("I2C: ошибка записи CNTL1: %d\n", rc);
            delay_ms(LOOP_DELAY_MS);
            continue;
        }

        delay_ms(MAG_DELAY_MS);

        /* ST1, HXL, HXH, HYL, HYH, HZL, HZH, ST2 */
        rc = ak_read_regs(AK_REG_ST1, buf, 8U);
        if (rc != I2C_OK) {
            printf("I2C: ошибка чтения AK8963: %d\n", rc);
            delay_ms(LOOP_DELAY_MS);
            continue;
        }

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

        /* 0,15 мкТл/МЗР (16 бит) с поправкой на ASA. */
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
