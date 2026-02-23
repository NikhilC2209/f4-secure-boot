#include "main.h"
#include "stm32f4xx.h"
#include "boot_jump.h"

#define APP_ADDR 0x08004000U
#define SRAM_START 0x20000000U
#define SRAM_END   0x20020000U

typedef void (*pFunction)(void);

int app_is_valid(void)
{
    uint32_t msp = *(volatile uint32_t*)APP_ADDR;
    uint32_t reset = *(volatile uint32_t*)(APP_ADDR + 4U);

    if ((msp < SRAM_START) || (msp > SRAM_END)) return 0;

    if ((reset & 0xFF000000U) != 0x08000000U) return 0;
    if ((reset & 0x1U) == 0U) return 0;

    return 1;
}

void jump_to_app(void)
{
    uint32_t app_msp   = *(volatile uint32_t*)APP_ADDR;
    uint32_t app_reset = *(volatile uint32_t*)(APP_ADDR + 4U);

    __disable_irq();

    HAL_RCC_DeInit();
    HAL_DeInit();

    SysTick->CTRL = 0;
    SysTick->LOAD = 0;
    SysTick->VAL  = 0;

    for (int i = 0; i < 8; i++) {
        NVIC->ICER[i] = 0xFFFFFFFFU;
        NVIC->ICPR[i] = 0xFFFFFFFFU;
    }

    SCB->VTOR = APP_ADDR;
    __DSB();
    __ISB();

    __set_MSP(app_msp);
    __set_CONTROL(0U);
    __set_BASEPRI(0U);
    __set_PRIMASK(0U);
    __set_FAULTMASK(0U);
    __DSB();
    __ISB();
    ((pFunction)app_reset)();

    while (1) {}
}
