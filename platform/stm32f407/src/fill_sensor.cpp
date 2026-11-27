#include "stm32f407/fill_sensor.hpp"

#include <algorithm>
#include <cstdlib>

extern "C" {
#include "FreeRTOS.h"
#include "task.h"
}

#include "stm32f4xx_hal.h"

namespace {

constexpr configSTACK_DEPTH_TYPE fill_sensor_stack_depth = 256U;
constexpr UBaseType_t fill_sensor_task_priority = tskIDLE_PRIORITY + 1U;
constexpr TickType_t poll_period = pdMS_TO_TICKS(250U);
constexpr std::uint32_t adc_samples_per_reading = 8U;
constexpr std::uint32_t adc_max_value = 4095U;
constexpr std::uint32_t adc_channel_pa3 = 3U;

// External status LEDs (free pins on GL Starter Kit P6 / Discovery P1).
constexpr std::uint16_t green_led_pin = GPIO_PIN_14; // PB14 (P1 pin 38)
constexpr std::uint16_t red_led_pin = GPIO_PIN_15;   // PB15 (P1 pin 39)
// Onboard STM32F407-DISC1 red LED LD5 mirrors the full-bin alert.
constexpr std::uint16_t onboard_red_led_pin = GPIO_PIN_14; // PD14

} // namespace

namespace stm32f407 {

FillSensor::FillSensor(std::uint8_t full_threshold_percent)
    : full_threshold_percent_(full_threshold_percent)
{
}

bool FillSensor::add_fill_level_listener(IFillLevelListener& listener, std::uint8_t threshold)
{
    configASSERT(!started_);
    configASSERT(threshold >= 1U);

    if (subscription_count_ == subscriptions_.size()) {
        return false;
    }

    subscriptions_[subscription_count_] = Subscription{&listener, threshold, std::nullopt};
    ++subscription_count_;
    return true;
}

bool FillSensor::start()
{
    configASSERT(!started_);

    configure_hardware();
    if (xTaskCreate(task_entry,
                    "fill_sensor",
                    fill_sensor_stack_depth,
                    this,
                    fill_sensor_task_priority,
                    nullptr) != pdPASS) {
        return false;
    }

    started_ = true;
    return true;
}

void FillSensor::task_entry(void* context)
{
    static_cast<FillSensor*>(context)->run();
}

void FillSensor::configure_hardware()
{
    // PA3 -> Analog input (ADC1_IN3) for 3.3 V potentiometer wiper.
    __HAL_RCC_GPIOA_CLK_ENABLE();
    GPIO_InitTypeDef adc_gpio{};
    adc_gpio.Pin = GPIO_PIN_3;
    adc_gpio.Mode = GPIO_MODE_ANALOG;
    adc_gpio.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(GPIOA, &adc_gpio);

    // PB14 (external green LED) and PB15 (external red LED).
    __HAL_RCC_GPIOB_CLK_ENABLE();
    GPIO_InitTypeDef ext_led_gpio{};
    ext_led_gpio.Pin = green_led_pin | red_led_pin;
    ext_led_gpio.Mode = GPIO_MODE_OUTPUT_PP;
    ext_led_gpio.Pull = GPIO_NOPULL;
    ext_led_gpio.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(GPIOB, &ext_led_gpio);
    HAL_GPIO_WritePin(GPIOB, green_led_pin | red_led_pin, GPIO_PIN_RESET);

    // PD14 (onboard Discovery red LED LD5).
    __HAL_RCC_GPIOD_CLK_ENABLE();
    GPIO_InitTypeDef onboard_led_gpio{};
    onboard_led_gpio.Pin = onboard_red_led_pin;
    onboard_led_gpio.Mode = GPIO_MODE_OUTPUT_PP;
    onboard_led_gpio.Pull = GPIO_NOPULL;
    onboard_led_gpio.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(GPIOD, &onboard_led_gpio);
    HAL_GPIO_WritePin(GPIOD, onboard_red_led_pin, GPIO_PIN_RESET);

    // Enable ADC1: PCLK2 (84 MHz) / 4 = 21 MHz, 12-bit, single conversion on CH3,
    // 480-cycle sample time for clean readings from a 10 kOhm potentiometer.
    __HAL_RCC_ADC1_CLK_ENABLE();
    ADC123_COMMON->CCR = (ADC123_COMMON->CCR & ~ADC_CCR_ADCPRE_Msk) | ADC_CCR_ADCPRE_0;
    ADC1->CR1 = 0U;
    ADC1->CR2 = ADC_CR2_ADON;
    ADC1->SMPR2 = (ADC1->SMPR2 & ~ADC_SMPR2_SMP3_Msk) | (7U << ADC_SMPR2_SMP3_Pos);
    ADC1->SQR1 = 0U;
    ADC1->SQR3 = adc_channel_pa3;
}

std::uint16_t FillSensor::read_adc_raw()
{
    ADC1->SR = 0U;
    ADC1->CR2 |= ADC_CR2_SWSTART;
    while ((ADC1->SR & ADC_SR_EOC) == 0U) {
    }
    return static_cast<std::uint16_t>(ADC1->DR & 0x0FFFU);
}

std::uint8_t FillSensor::read_fill_percent()
{
    std::uint32_t sum = 0U;
    for (std::uint32_t sample = 0U; sample < adc_samples_per_reading; ++sample) {
        sum += read_adc_raw();
    }
    const std::uint32_t average = sum / adc_samples_per_reading;
    const std::uint32_t percent = (average * 100U + (adc_max_value / 2U)) / adc_max_value;
    return static_cast<std::uint8_t>(std::min<std::uint32_t>(percent, 100U));
}

void FillSensor::update_status_leds(std::uint8_t fill_percent)
{
    const bool full = fill_percent >= full_threshold_percent_;
    HAL_GPIO_WritePin(GPIOB, green_led_pin, full ? GPIO_PIN_RESET : GPIO_PIN_SET);
    HAL_GPIO_WritePin(GPIOB, red_led_pin, full ? GPIO_PIN_SET : GPIO_PIN_RESET);
    HAL_GPIO_WritePin(GPIOD, onboard_red_led_pin, full ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

void FillSensor::report(std::uint8_t fill_percent)
{
    for (std::size_t index = 0U; index < subscription_count_; ++index) {
        Subscription& sub = subscriptions_[index];
        if (!sub.reported.has_value() ||
            std::abs(static_cast<int>(fill_percent) - static_cast<int>(*sub.reported)) >=
                static_cast<int>(sub.threshold)) {
            sub.reported = fill_percent;
            sub.listener->on_fill_level_changed(fill_percent);
        }
    }
}

void FillSensor::run()
{
    for (;;) {
        const std::uint8_t fill_percent = read_fill_percent();
        update_status_leds(fill_percent);
        report(fill_percent);
        vTaskDelay(poll_period);
    }
}

} // namespace stm32f407
