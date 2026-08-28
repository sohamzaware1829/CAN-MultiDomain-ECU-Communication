// TM4C CAN Rx


#include <stdint.h>
#include <stdbool.h>
#include "inc/hw_memmap.h"
#include "inc/hw_can.h"
#include "inc/hw_ints.h"
#include "inc/hw_types.h"
#include "driverlib/can.h"
#include "driverlib/gpio.h"
#include "driverlib/pin_map.h"
#include "driverlib/sysctl.h"
#include "driverlib/uart.h"
#include "driverlib/pwm.h"
#include "utils/uartstdio.h"

/* ── Servo PWM config (M0PWM0 on PB6, 50Hz) ──────────────── */
#define PWM_FREQUENCY       50
#define SERVO_MIN_PULSE     1250   /* pulse width at 0 degrees */
#define SERVO_MAX_PULSE     2500   /* pulse width at 180 degrees */
#define SERVO_MAX_ANGLE     180

/* ── Buzzer config (PD6) ──────────────────────────────────── */
#define TAP_THRESHOLD        40
#define TAP_COOLDOWN_LOOPS   15000

void UARTInit(void)
{
    SysCtlPeripheralEnable(SYSCTL_PERIPH_GPIOA);
    SysCtlPeripheralEnable(SYSCTL_PERIPH_UART0);
    GPIOPinConfigure(GPIO_PA0_U0RX);
    GPIOPinConfigure(GPIO_PA1_U0TX);
    GPIOPinTypeUART(GPIO_PORTA_BASE, GPIO_PIN_0 | GPIO_PIN_1);
    UARTStdioConfig(0, 115200, SysCtlClockGet());
}

void ServoInit(void)
{
    SysCtlPeripheralEnable(SYSCTL_PERIPH_PWM0);
    SysCtlPeripheralEnable(SYSCTL_PERIPH_GPIOB);

    GPIOPinConfigure(GPIO_PB6_M0PWM0);
    GPIOPinTypePWM(GPIO_PORTB_BASE, GPIO_PIN_6);

    SysCtlPWMClockSet(SYSCTL_PWMDIV_64);
    PWMGenConfigure(PWM0_BASE, PWM_GEN_0, PWM_GEN_MODE_DOWN);
    PWMGenPeriodSet(PWM0_BASE, PWM_GEN_0, 25000);

    PWMPulseWidthSet(PWM0_BASE, PWM_OUT_0,
        (SERVO_MIN_PULSE + SERVO_MAX_PULSE) / 2);

    PWMOutputState(PWM0_BASE, PWM_OUT_0_BIT, true);
    PWMGenEnable(PWM0_BASE, PWM_GEN_0);
}

/* Sets servo to a specific angle (0-180) and returns the angle for printing */
uint32_t ServoSetAngle(uint16_t adcVal)
{
    /* Map 12-bit ADC (0-4095) to angle (0-180 degrees) */
    uint32_t angle = ((uint32_t)adcVal * SERVO_MAX_ANGLE) / 4095;

    uint32_t pulse = SERVO_MIN_PULSE +
        (angle * (SERVO_MAX_PULSE - SERVO_MIN_PULSE)) / SERVO_MAX_ANGLE;

    PWMPulseWidthSet(PWM0_BASE, PWM_OUT_0, pulse);

    return angle;
}

void BuzzerInit(void)
{
    SysCtlPeripheralEnable(SYSCTL_PERIPH_GPIOD);
    GPIOPinTypeGPIOOutput(GPIO_PORTD_BASE, GPIO_PIN_6);
    GPIOPinWrite(GPIO_PORTD_BASE, GPIO_PIN_6, 0);
}

void BuzzerSingleBeep(void)
{
    GPIOPinWrite(GPIO_PORTD_BASE, GPIO_PIN_6, GPIO_PIN_6);
    SysCtlDelay(SysCtlClockGet() / 3 / 8);
    GPIOPinWrite(GPIO_PORTD_BASE, GPIO_PIN_6, 0);
}

int main(void)
{
    tCANMsgObject sCANMessageAccel;
    tCANMsgObject sCANMessagePot;
    uint8_t ui8AccelData[6];
    uint8_t ui8PotData[2];

    SysCtlClockSet(SYSCTL_SYSDIV_2_5 | SYSCTL_USE_PLL |
                   SYSCTL_OSC_MAIN | SYSCTL_XTAL_16MHZ);

    UARTInit();
    UARTprintf("CAN Receiver Starting...\n");

    ServoInit();
    BuzzerInit();

    SysCtlPeripheralEnable(SYSCTL_PERIPH_CAN0);
    SysCtlPeripheralEnable(SYSCTL_PERIPH_GPIOE);

    GPIOPinConfigure(GPIO_PE4_CAN0RX);
    GPIOPinConfigure(GPIO_PE5_CAN0TX);
    GPIOPinTypeCAN(GPIO_PORTE_BASE, GPIO_PIN_4 | GPIO_PIN_5);

    CANInit(CAN0_BASE);
    CANBitRateSet(CAN0_BASE, SysCtlClockGet(), 500000);
    CANEnable(CAN0_BASE);

    sCANMessageAccel.ui32MsgID = 1;
    sCANMessageAccel.ui32MsgIDMask = 0x7FF;
    sCANMessageAccel.ui32Flags = MSG_OBJ_RX_INT_ENABLE | MSG_OBJ_USE_ID_FILTER;
    sCANMessageAccel.ui32MsgLen = 6;
    sCANMessageAccel.pui8MsgData = ui8AccelData;
    CANMessageSet(CAN0_BASE, 1, &sCANMessageAccel, MSG_OBJ_TYPE_RX);

    sCANMessagePot.ui32MsgID = 2;
    sCANMessagePot.ui32MsgIDMask = 0x7FF;
    sCANMessagePot.ui32Flags = MSG_OBJ_RX_INT_ENABLE | MSG_OBJ_USE_ID_FILTER;
    sCANMessagePot.ui32MsgLen = 2;
    sCANMessagePot.pui8MsgData = ui8PotData;
    CANMessageSet(CAN0_BASE, 2, &sCANMessagePot, MSG_OBJ_TYPE_RX);

    UARTprintf("Waiting for CAN messages...\n");

    int16_t prevX = 0, prevY = 0, prevZ = 0;
    bool firstReading = true;
    uint32_t tapCooldown = 0;

    while (1)
    {
        uint32_t status = CANStatusGet(CAN0_BASE, CAN_STS_CONTROL);

        if (status & CAN_STATUS_BUS_OFF) {
            UARTprintf("BUS OFF! Re-initializing CAN...\n");
            CANInit(CAN0_BASE);
            CANBitRateSet(CAN0_BASE, SysCtlClockGet(), 500000);
            CANEnable(CAN0_BASE);
            CANMessageSet(CAN0_BASE, 1, &sCANMessageAccel, MSG_OBJ_TYPE_RX);
            CANMessageSet(CAN0_BASE, 2, &sCANMessagePot, MSG_OBJ_TYPE_RX);
        }

        /* Check accelerometer frame (object 1) */
        if (CANStatusGet(CAN0_BASE, CAN_STS_NEWDAT) & (1 << 0))
        {
            sCANMessageAccel.ui32MsgLen = 6;
            sCANMessageAccel.pui8MsgData = ui8AccelData;
            CANMessageGet(CAN0_BASE, 1, &sCANMessageAccel, true);

            int16_t x = (int16_t)((ui8AccelData[1] << 8) | ui8AccelData[0]);
            int16_t y = (int16_t)((ui8AccelData[3] << 8) | ui8AccelData[2]);
            int16_t z = (int16_t)((ui8AccelData[5] << 8) | ui8AccelData[4]);

            UARTprintf("Received: X=%d Y=%d Z=%d\n", x, y, z);

            if (!firstReading && tapCooldown == 0) {
                int32_t dx = (int32_t)x - (int32_t)prevX;
                int32_t dy = (int32_t)y - (int32_t)prevY;
                int32_t dz = (int32_t)z - (int32_t)prevZ;

                if (dx < 0) dx = -dx;
                if (dy < 0) dy = -dy;
                if (dz < 0) dz = -dz;

                int32_t maxDelta = dx;
                if (dy > maxDelta) maxDelta = dy;
                if (dz > maxDelta) maxDelta = dz;

                if (maxDelta > TAP_THRESHOLD) {
                    UARTprintf("POTHOLE/BUMP DETECTED! (delta=%d) Beep!\n", (int)maxDelta);
                    BuzzerSingleBeep();
                    tapCooldown = TAP_COOLDOWN_LOOPS;
                }
            }
            prevX = x; prevY = y; prevZ = z;
            firstReading = false;
        }

        /* Check potentiometer frame (object 2) */
        if (CANStatusGet(CAN0_BASE, CAN_STS_NEWDAT) & (1 << 1))
        {
            sCANMessagePot.ui32MsgLen = 2;
            sCANMessagePot.pui8MsgData = ui8PotData;
            CANMessageGet(CAN0_BASE, 2, &sCANMessagePot, true);

            uint16_t potVal = (uint16_t)((ui8PotData[1] << 8) | ui8PotData[0]);
            uint32_t angle = ServoSetAngle(potVal);

            UARTprintf("Steering angle: %d degrees\n", (int)angle);
        }

        if (tapCooldown > 0) tapCooldown--;

        static uint32_t counter = 0;
        if (++counter > 500000) {
            UARTprintf("Status: 0x%08X  RXErr:%d TXErr:%d\n",
                       status,
                       (status >> 8) & 0xFF,
                       (status >> 16) & 0xFF);
            counter = 0;
        }
    }
}