#ifndef AT32M412_416_CONF_H
#define AT32M412_416_CONF_H

#ifdef __cplusplus
extern "C" {
#endif

#ifndef HEXT_VALUE
#define HEXT_VALUE ((uint32_t)24000000U)
#endif

#define HEXT_STARTUP_TIMEOUT ((uint16_t)0x3000U)
#define HICK_VALUE           ((uint32_t)8000000U)
#define LEXT_VALUE           ((uint32_t)32768U)

#define CRM_MODULE_ENABLED
#define DMA_MODULE_ENABLED
#define FLASH_MODULE_ENABLED
#define GPIO_MODULE_ENABLED
#define MISC_MODULE_ENABLED
#define PWC_MODULE_ENABLED
#define SPI_MODULE_ENABLED
#define USART_MODULE_ENABLED

#include "at32m412_416_crm.h"
#include "at32m412_416_dma.h"
#include "at32m412_416_flash.h"
#include "at32m412_416_gpio.h"
#include "at32m412_416_misc.h"
#include "at32m412_416_pwc.h"
#include "at32m412_416_spi.h"
#include "at32m412_416_usart.h"

#ifdef __cplusplus
}
#endif

#endif
