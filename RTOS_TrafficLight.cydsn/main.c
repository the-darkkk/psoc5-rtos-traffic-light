#include "project.h"
#include "FreeRTOS.h"
#include "task.h"
#include "FreeRTOS_PSoC.h"
#include <stdio.h>
#include <string.h>
#include <ctype.h>

/* Режими роботи */
#define MODE_OFF    0
#define MODE_ON     1
#define MODE_NIGHT  2

/* Фази денного циклу */
#define PH_GREEN        0
#define PH_GREEN_BLINK  1
#define PH_YELLOW       2
#define PH_RED          3

/* Тривалість кожної фази в кроках по 100 мс (200 = 20 с) */
const uint16 phaseTime[4] = { 200, 30, 30, 200 };

const char *modeName[3]  = { "OFF", "ON", "NIGHT" };
const char *phaseName[4] = { "GREEN", "GREEN_BLINK", "YELLOW", "RED" };

/* Спільні змінні між завданнями */
volatile uint8  mode     = MODE_ON;   /* команду пишуть UART і кнопка, читає PhaseTask */
volatile uint8  phase    = PH_GREEN;  /* поточна фаза, пише PhaseTask */
volatile uint16 timeLeft = 200;       /* скільки лишилось до кінця фази, кроки 100 мс */

void PhaseTask(void *p);
void LightTask(void *p);
void ButtonTask(void *p);
void UartTask(void *p);
void SetLeds(uint8 red, uint8 yellow, uint8 green);


int main(void)
{
    CyGlobalIntEnable;
    FreeRTOS_Init();          /* обробники переривань для FreeRTOS */
    UART_Start();
    Pin_Btn_Write(1);         /* вмикає підтяжку кнопки до 1 */

    /*          функція     ім'я      стек  параметр пріоритет */
    xTaskCreate(PhaseTask,  "Phase",  256,  NULL,    3,  NULL);
    xTaskCreate(LightTask,  "Light",  256,  NULL,    2,  NULL);
    xTaskCreate(ButtonTask, "Button", 256,  NULL,    2,  NULL);
    xTaskCreate(UartTask,   "UART",   512,  NULL,    1,  NULL);

    vTaskStartScheduler();    /* запуск планувальника */
    for (;;) {}
}


/* Зміна фаз кожні 100 мс */
void PhaseTask(void *p)
{
    TickType_t lastWake = xTaskGetTickCount();
    uint8 lastMode = mode;
    (void)p;

    for (;;)
    {
        if (mode != lastMode)            /* прийшла нова команда */
        {
            lastMode = mode;
            phase    = PH_GREEN;         /* після ON цикл починається з зеленого */
            timeLeft = phaseTime[PH_GREEN];
        }
        else if (mode == MODE_ON)        /* денний режим: відлік часу фази */
        {
            timeLeft--;
            if (timeLeft == 0)
            {
                phase    = (phase + 1) % 4;    /* наступна фаза: 0->1->2->3->0 */
                timeLeft = phaseTime[phase];
            }
        }

        vTaskDelayUntil(&lastWake, pdMS_TO_TICKS(100));
    }
}


/* Індикація на світлодіодах, кожні 100 мс */
void LightTask(void *p)
{
    TickType_t lastWake = xTaskGetTickCount();
    (void)p;

    for (;;)
    {
        /* blink = 1 пів секунди, 0 пів секунди -> миготіння 1 Гц */
        uint8 blink = (xTaskGetTickCount() / 500) % 2;

        if (mode == MODE_OFF)
            SetLeds(0, 0, 0);
        else if (mode == MODE_NIGHT)
            SetLeds(0, blink, 0);                        /* миготливий жовтий */
        else if (phase == PH_GREEN)
            SetLeds(0, 0, 1);
        else if (phase == PH_GREEN_BLINK)
            SetLeds(0, 0, blink);
        else if (phase == PH_YELLOW)
            SetLeds(0, 1, 0);
        else
            SetLeds(1, 0, 0);                            /* PH_RED */

        vTaskDelayUntil(&lastWake, pdMS_TO_TICKS(100));
    }
}

void SetLeds(uint8 red, uint8 yellow, uint8 green)
{
    Pin_Red_Write(red);
    Pin_Yellow_Write(yellow);
    Pin_Green_Write(green);
}


/* кнопка з антибрязкотом, кожні 10 мс 
 * Новий стан приймаємо, тільки якщо він тримається 5 опитувань поспіль (50 мс).
 * Натискання перемикає режим: ON -> NIGHT -> OFF -> ON
 */
void ButtonTask(void *p)
{
    TickType_t lastWake = xTaskGetTickCount();
    uint8 state = 1;      /* 1 = відпущена, 0 = натиснута (кнопка замикає на GND) */
    uint8 count = 0;
    (void)p;

    for (;;)
    {
        if (Pin_Btn_Read() != state)
        {
            count++;
            if (count >= 5)             /* стан стабільний 50 мс */
            {
                state = !state;
                count = 0;
                if (state == 0)         /* саме натиснули */
                {
                    if (mode == MODE_ON)         mode = MODE_NIGHT;
                    else if (mode == MODE_NIGHT) mode = MODE_OFF;
                    else                         mode = MODE_ON;
                }
            }
        }
        else
        {
            count = 0;                  /* брязкіт: стан повернувся, починаємо заново */
        }

        vTaskDelayUntil(&lastWake, pdMS_TO_TICKS(10));
    }
}


/* uart */
void UartTask(void *p)
{
    TickType_t lastWake = xTaskGetTickCount();
    char  cmd[16];
    uint8 len = 0;
    char  text[64];
    (void)p;

    UART_PutString("\r\nA1.7 Traffic light. Commands: ON, OFF, NIGHT, STATUS\r\n");

    for (;;)
    {
        while (UART_GetRxBufferSize() > 0)       /* поки є прийняті символи */
        {
            char c = toupper(UART_ReadRxData());

            if (c == '\r' || c == '\n')          /* Enter: команда набрана */
            {
                cmd[len] = '\0';
                UART_PutString("\r\n");

                if (strcmp(cmd, "ON") == 0)
                {
                    mode = MODE_ON;
                    UART_PutString("OK ON\r\n");
                }
                else if (strcmp(cmd, "OFF") == 0)
                {
                    mode = MODE_OFF;
                    UART_PutString("OK OFF\r\n");
                }
                else if (strcmp(cmd, "NIGHT") == 0)
                {
                    mode = MODE_NIGHT;
                    UART_PutString("OK NIGHT\r\n");
                }
                else if (strcmp(cmd, "STATUS") == 0)
                {
                    if (mode == MODE_ON)
                        sprintf(text, "MODE=ON PHASE=%s LEFT=%d s\r\n",
                                phaseName[phase], (timeLeft + 9) / 10);
                    else
                        sprintf(text, "MODE=%s\r\n", modeName[mode]);
                    UART_PutString(text);
                }
                else if (len > 0)
                {
                    UART_PutString("Unknown command\r\n");
                }
                len = 0;                          /* готові до наступної команди */
            }
            else if (len < sizeof(cmd) - 1)       /* звичайний символ: додаємо в рядок */
            {
                cmd[len] = c;
                len++;
                UART_PutChar(c);                  /* ехо, щоб бачити, що друкуємо */
            }
        }

        vTaskDelayUntil(&lastWake, pdMS_TO_TICKS(10));
    }
}


/* Обробники помилок FreeRTOS (переповнення стека, нестача пам'яті) */
void vApplicationMallocFailedHook(void)
{
    for (;;) {}
}

void vApplicationStackOverflowHook(TaskHandle_t xTask, char *pcTaskName)
{
    (void)xTask;
    (void)pcTaskName;
    for (;;) {}
}

/* [] END OF FILE */