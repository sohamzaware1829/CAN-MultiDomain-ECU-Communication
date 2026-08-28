#include "ti_msp_dl_config.h"
#include <stdint.h>
#include <stdbool.h>

/* ── ADXL345 defines ─────────────────────────────── */
#define ADXL345_ADDR        0x53
#define ADXL345_DEVID       0x00
#define ADXL345_POWER_CTL   0x2D
#define ADXL345_DATA_FORMAT 0x31
#define ADXL345_BW_RATE     0x2C
#define ADXL345_DATAX0      0x32
#define I2C_TIMEOUT         100000

/* ── ADC12_0 defines (Channel 2 / PA25 — proven working) ── */
#define ADC12_0_INST                                                       ADC0
#define ADC12_0_INST_INT_IRQN                                   (ADC0_INT_IRQn)
#define ADC12_0_ADCMEM_0                                    DL_ADC12_MEM_IDX_0
#define ADC12_0_ADCMEM_0_REF                    DL_ADC12_REFERENCE_VOLTAGE_VDDA
#define GPIO_ADC12_0_C2_PORT                                            GPIOA
#define GPIO_ADC12_0_C2_PIN                                    DL_GPIO_PIN_25

/* ── CAN TX message objects ──────────────────────── */
DL_MCAN_TxBufElement txMsg;      // Accelerometer frame (ID=1) — unchanged
DL_MCAN_TxBufElement txMsgPot;   // Potentiometer frame (ID=2)

/* ── ADC interrupt-driven state ──────────────────── */
volatile bool gCheckADC = false;
volatile uint16_t gAdcResult = 0;

/* ── UART print ──────────────────────────────────── */
void UART_print(const char *str) {
    while (*str)
        DL_UART_Main_transmitDataBlocking(UART0, (uint8_t)*str++);
}

void UART_printHex(uint32_t val) {
    char buf[11] = "0x00000000";
    for (int i = 9; i >= 2; i--) {
        uint8_t nib = val & 0xF;
        buf[i] = (nib < 10) ? ('0' + nib) : ('A' + nib - 10);
        val >>= 4;
    }
    UART_print(buf);
}

/* ── Print a signed 16-bit integer as decimal text ── */
void UART_printInt(int16_t val) {
    char buf[7];
    int i = 0;
    bool neg = false;

    if (val < 0) { neg = true; val = -val; }
    if (val == 0) buf[i++] = '0';

    while (val > 0) {
        buf[i++] = '0' + (val % 10);
        val /= 10;
    }
    if (neg) buf[i++] = '-';

    while (i > 0) {
        DL_UART_Main_transmitDataBlocking(UART0, (uint8_t)buf[--i]);
    }
}

/* ── I2C Bus Recovery ────────────────────────────────
   Manually toggles SCL (PB2) for up to 9 clock pulses to
   force a stuck slave to release SDA (PB3), then issues a
   STOP condition. Must run BEFORE SYSCFG_DL_init(), since
   it temporarily takes over the pins as plain GPIO. ─────── */
void I2C_BusRecovery(void) {
    DL_GPIO_initDigitalOutput(IOMUX_PINCM15); // PB2 = SCL
    DL_GPIO_initDigitalInput(IOMUX_PINCM16);  // PB3 = SDA

    DL_GPIO_enableOutput(GPIOB, DL_GPIO_PIN_2);
    DL_GPIO_setPins(GPIOB, DL_GPIO_PIN_2); // idle high

    for (int i = 0; i < 9; i++) {
        if (DL_GPIO_readPins(GPIOB, DL_GPIO_PIN_3)) break;

        DL_GPIO_clearPins(GPIOB, DL_GPIO_PIN_2); // SCL low
        delay_cycles(160);
        DL_GPIO_setPins(GPIOB, DL_GPIO_PIN_2);   // SCL high
        delay_cycles(160);
    }

    DL_GPIO_initDigitalOutput(IOMUX_PINCM16); // SDA as output now
    DL_GPIO_enableOutput(GPIOB, DL_GPIO_PIN_3);
    DL_GPIO_clearPins(GPIOB, DL_GPIO_PIN_3);  // SDA low
    delay_cycles(160);
    DL_GPIO_setPins(GPIOB, DL_GPIO_PIN_2);    // SCL high
    delay_cycles(160);
    DL_GPIO_setPins(GPIOB, DL_GPIO_PIN_3);    // SDA high -> STOP condition
    delay_cycles(160);
}

/* ── I2C helpers ─────────────────────────────────── */
static bool waitIdle(void) {
    uint32_t t = I2C_TIMEOUT;
    while (t--) {
        uint32_t st = DL_I2C_getControllerStatus(I2C_0_INST);
        if (st & DL_I2C_CONTROLLER_STATUS_ERROR) return false;
        if (st & DL_I2C_CONTROLLER_STATUS_IDLE)  return true;
    }
    return false;
}

bool ADXL345_WriteReg(uint8_t reg, uint8_t data) {
    uint32_t t = I2C_TIMEOUT;
    while ((DL_I2C_getControllerStatus(I2C_0_INST) &
            DL_I2C_CONTROLLER_STATUS_BUSY_BUS) && t--);
    if (!t) return false;
    DL_I2C_flushControllerTXFIFO(I2C_0_INST);
    DL_I2C_fillControllerTXFIFO(I2C_0_INST, &reg,  1);
    DL_I2C_fillControllerTXFIFO(I2C_0_INST, &data, 1);
    DL_I2C_startControllerTransfer(
        I2C_0_INST, ADXL345_ADDR,
        DL_I2C_CONTROLLER_DIRECTION_TX, 2);
    return waitIdle();
}

bool ADXL345_ReadRegs(uint8_t reg, uint8_t *buf, uint8_t len) {
    uint32_t t;

    t = I2C_TIMEOUT;
    while ((DL_I2C_getControllerStatus(I2C_0_INST) &
            DL_I2C_CONTROLLER_STATUS_BUSY_BUS) && t--);
    if (!t) { UART_print("FAIL: bus never free (P1a)\r\n"); return false; }

    DL_I2C_flushControllerTXFIFO(I2C_0_INST);
    DL_I2C_fillControllerTXFIFO(I2C_0_INST, &reg, 1);

    DL_I2C_startControllerTransfer(
        I2C_0_INST, ADXL345_ADDR,
        DL_I2C_CONTROLLER_DIRECTION_TX, 1);

    if (!waitIdle()) {
        UART_print("FAIL P1b (TX addr/reg NACK or timeout)\r\n");
        return false;
    }

    delay_cycles(160);

    DL_I2C_startControllerTransfer(
        I2C_0_INST, ADXL345_ADDR,
        DL_I2C_CONTROLLER_DIRECTION_RX, len);

    for (uint8_t i = 0; i < len; i++) {
        t = I2C_TIMEOUT;
        while (DL_I2C_isControllerRXFIFOEmpty(I2C_0_INST)) {
            if (!--t) { UART_print("FAIL: RX byte timeout\r\n"); return false; }
            if (DL_I2C_getControllerStatus(I2C_0_INST) &
                DL_I2C_CONTROLLER_STATUS_ERROR) { UART_print("FAIL: RX error flag\r\n"); return false; }
        }
        buf[i] = DL_I2C_receiveControllerData(I2C_0_INST);
    }

    return waitIdle();
}

bool ADXL345_Init(void) {
    uint8_t devid = 0;
    if (!ADXL345_ReadRegs(ADXL345_DEVID, &devid, 1)) return false;
    if (devid != 0xE5) return false;
    if (!ADXL345_WriteReg(ADXL345_DATA_FORMAT, 0x00)) return false;
    if (!ADXL345_WriteReg(ADXL345_BW_RATE,     0x0A)) return false;
    if (!ADXL345_WriteReg(ADXL345_POWER_CTL,   0x08)) return false;
    return true;
}

bool ADXL345_ReadXYZ(int16_t *x, int16_t *y, int16_t *z) {
    uint8_t raw[6];
    if (!ADXL345_ReadRegs(ADXL345_DATAX0, raw, 6)) return false;
    *x = (int16_t)((raw[1] << 8) | raw[0]);
    *y = (int16_t)((raw[3] << 8) | raw[2]);
    *z = (int16_t)((raw[5] << 8) | raw[4]);
    return true;
}

/* ── CAN send X,Y,Z packed in 6 bytes ───────────── */
void CAN_sendXYZ(int16_t x, int16_t y, int16_t z) {
    txMsg.id  = ((uint32_t)1) << 18;
    txMsg.rtr = 0;
    txMsg.xtd = 0;
    txMsg.esi = 0;
    txMsg.dlc = 6;
    txMsg.brs = 0;
    txMsg.fdf = 0;
    txMsg.efc = 0;
    txMsg.mm  = 0;

    txMsg.data[0] = (uint8_t)(x & 0xFF);
    txMsg.data[1] = (uint8_t)(x >> 8);
    txMsg.data[2] = (uint8_t)(y & 0xFF);
    txMsg.data[3] = (uint8_t)(y >> 8);
    txMsg.data[4] = (uint8_t)(z & 0xFF);
    txMsg.data[5] = (uint8_t)(z >> 8);

    DL_MCAN_writeMsgRam(CANFD0, DL_MCAN_MEM_TYPE_BUF, 0, &txMsg);
    DL_MCAN_TXBufAddReq(CANFD0, 0);
}

/* ── Read potentiometer via ADC (interrupt-driven, proven pattern) ── */
uint16_t ADC_ReadPot(void) {
    gCheckADC = false;
    DL_ADC12_startConversion(ADC12_0_INST);

    uint32_t timeout = 1000000;
    while (!gCheckADC) {
        if (--timeout == 0) {
            UART_print("ADC TIMEOUT (interrupt-driven)\r\n");
            return 0xFFFF;
        }
    }

    gAdcResult = DL_ADC12_getMemResult(ADC12_0_INST, ADC12_0_ADCMEM_0);
    DL_ADC12_enableConversions(ADC12_0_INST);   // re-arm for next conversion

    return gAdcResult;
}

void ADC12_0_INST_IRQHandler(void) {
    switch (DL_ADC12_getPendingInterrupt(ADC12_0_INST)) {
        case DL_ADC12_IIDX_MEM0_RESULT_LOADED:
            gCheckADC = true;
            break;
        default:
            break;
    }
}

/* ── CAN send potentiometer value, ID=2, buffer index 1 ── */
void CAN_sendPot(uint16_t potVal) {
    txMsgPot.id  = ((uint32_t)2) << 18;   // Different ID from accelerometer (ID=1)
    txMsgPot.rtr = 0;
    txMsgPot.xtd = 0;
    txMsgPot.esi = 0;
    txMsgPot.dlc = 2;                     // 2 bytes for a 12-bit value
    txMsgPot.brs = 0;
    txMsgPot.fdf = 0;
    txMsgPot.efc = 0;
    txMsgPot.mm  = 0;

    txMsgPot.data[0] = (uint8_t)(potVal & 0xFF);
    txMsgPot.data[1] = (uint8_t)(potVal >> 8);

    DL_MCAN_writeMsgRam(CANFD0, DL_MCAN_MEM_TYPE_BUF, 1, &txMsgPot);  // buffer index 1
    DL_MCAN_TXBufAddReq(CANFD0, 1);
}

/* ── Main ────────────────────────────────────────── */
int main(void) {
    I2C_BusRecovery();   // Clear any stuck I2C bus BEFORE peripheral init
    SYSCFG_DL_init();

    NVIC_EnableIRQ(ADC12_0_INST_INT_IRQN);   // enable ADC interrupt

    delay_cycles(100000);

    UART_print("MSPM0 ADXL345 -> CAN Starting...\r\n");

    uint8_t retries = 10;
    while (retries-- && !ADXL345_Init())
        delay_cycles(320000);

    if (retries == 0) {
        UART_print("ADXL345 FAILED! Check wiring.\r\n");
        while (1);
    }

    UART_print("ADXL345 OK! Sending over CAN...\r\n");

    int16_t x, y, z;

    while (1) {
        if (ADXL345_ReadXYZ(&x, &y, &z)) {
            CAN_sendXYZ(x, y, z);
            UART_print("CAN sent: X=");
            UART_printInt(x);
            UART_print(" Y=");
            UART_printInt(y);
            UART_print(" Z=");
            UART_printInt(z);
            UART_print("\r\n");
        } else {
            UART_print("ADXL345 read error!\r\n");
        }

        uint16_t potValue = ADC_ReadPot();
        CAN_sendPot(potValue);
        UART_print("Pot ADC: ");
        UART_printInt((int16_t)potValue);
        UART_print("\r\n");

        delay_cycles(3200000); /* ~100ms */
    }
}