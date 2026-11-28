#ifndef TT_AO_TEST_HAL_H
#define TT_AO_TEST_HAL_H
#include <stdint.h>
typedef struct {
    uint32_t CR2;
} BusRegisters;
typedef struct {
    BusRegisters *Instance;
    uint16_t XferCount;
} I2C_HandleTypeDef;
typedef struct {
    uint32_t BSRR;
} MarkerPin;
typedef struct {
    uint32_t VAL, LOAD;
} Counter;
typedef unsigned HAL_StatusTypeDef;
enum { HAL_OK, HAL_BUSY, HAL_I2C_STATE_READY, HAL_I2C_ERROR_AF = 4, HAL_I2C_ERROR_NONE = 0 };
enum { I2C1_IRQn = 23 };
void HAL_NVIC_SetPriority(int, unsigned, unsigned);
void HAL_NVIC_EnableIRQ(int);
void HAL_NVIC_DisableIRQ(int);
extern MarkerPin *GPIOA;
extern Counter *SysTick;
extern uint32_t SystemCoreClock;
#define GPIO_PIN_6 (1U << 6)
#define I2C_CR2_START (1U << 13)
#define CLEAR_BIT(value, mask) ((value) &= ~(mask))
HAL_StatusTypeDef HAL_I2C_Master_Receive_IT(I2C_HandleTypeDef *, uint16_t, uint8_t *, uint16_t);
HAL_StatusTypeDef HAL_I2C_Master_Transmit_IT(I2C_HandleTypeDef *, uint16_t, uint8_t *, uint16_t);
void HAL_I2C_DeInit(I2C_HandleTypeDef *);
void HAL_I2C_Init(I2C_HandleTypeDef *);
void HAL_I2C_EV_IRQHandler(I2C_HandleTypeDef *);
void HAL_I2C_ER_IRQHandler(I2C_HandleTypeDef *);
unsigned HAL_I2C_GetState(I2C_HandleTypeDef *);
unsigned HAL_I2C_GetError(I2C_HandleTypeDef *);
#endif
