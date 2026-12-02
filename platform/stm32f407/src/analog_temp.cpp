#include "stm32f407/analog_temp.hpp"

#include <cmath>

namespace stm32f407 {

namespace {

constexpr std::size_t oversample_count = 16U;
constexpr std::uint32_t adc_timeout_ms = 20U;
constexpr float adc_full_scale = 4095.0F;
constexpr float default_vdda_volts = 3.0F; // STM32F407G-DISC1 typical VDD
// STM32F407 factory VREFINT calibration value measured at 3.30 V, 30 C (DS8626).
constexpr std::uintptr_t vrefint_cal_address = 0x1FFF7A2AU;
constexpr float vrefint_cal_vdda = 3.3F;

} // namespace

bool AnalogTempSensor::init()
{
    ready_ = false;

    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_ADC1_CLK_ENABLE();

    // PB1 = ADC1_IN9 (analog mode, no pull).
    GPIO_InitTypeDef gpio{};
    gpio.Pin = GPIO_PIN_1;
    gpio.Mode = GPIO_MODE_ANALOG;
    gpio.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(GPIOB, &gpio);

    // APB2 = 84 MHz, prescaler /4 -> ADCCLK = 21 MHz (<= 36 MHz max).
    hadc1_.Instance = ADC1;
    hadc1_.Init.ClockPrescaler = ADC_CLOCK_SYNC_PCLK_DIV4;
    hadc1_.Init.Resolution = ADC_RESOLUTION_12B;
    hadc1_.Init.ScanConvMode = DISABLE;
    hadc1_.Init.ContinuousConvMode = DISABLE;
    hadc1_.Init.DiscontinuousConvMode = DISABLE;
    hadc1_.Init.ExternalTrigConvEdge = ADC_EXTERNALTRIGCONVEDGE_NONE;
    hadc1_.Init.ExternalTrigConv = ADC_SOFTWARE_START;
    hadc1_.Init.DataAlign = ADC_DATAALIGN_RIGHT;
    hadc1_.Init.NbrOfConversion = 1U;
    hadc1_.Init.DMAContinuousRequests = DISABLE;
    hadc1_.Init.EOCSelection = ADC_EOC_SINGLE_CONV;

    if (HAL_ADC_Init(&hadc1_) != HAL_OK) {
        return false;
    }

    ready_ = true;
    return true;
}

bool AnalogTempSensor::sample_channel(std::uint32_t channel, std::uint32_t& out_avg)
{
    ADC_ChannelConfTypeDef cfg{};
    cfg.Channel = channel;
    cfg.Rank = 1U;
    cfg.SamplingTime = ADC_SAMPLETIME_480CYCLES; // Long sample time for 1k/0.1uF RC & VREFINT
    if (HAL_ADC_ConfigChannel(&hadc1_, &cfg) != HAL_OK) {
        return false;
    }

    std::uint32_t sum = 0U;
    for (std::size_t i = 0U; i < oversample_count; ++i) {
        if (HAL_ADC_Start(&hadc1_) != HAL_OK) {
            return false;
        }
        if (HAL_ADC_PollForConversion(&hadc1_, adc_timeout_ms) != HAL_OK) {
            (void)HAL_ADC_Stop(&hadc1_);
            return false;
        }
        sum += HAL_ADC_GetValue(&hadc1_);
        (void)HAL_ADC_Stop(&hadc1_);
    }

    out_avg = sum / oversample_count;
    return true;
}

std::optional<std::int16_t> AnalogTempSensor::voltage_to_tenths_c(float vout_volts) noexcept
{
    // Valid LM335Z + AD8605 range: -24 C (2.50 V) to 100 C (0.02 V).
    if (vout_volts < 0.015F || vout_volts > 2.60F) {
        return std::nullopt;
    }
    const float temp_c = 101.0F - (50.0F * vout_volts);
    if (temp_c < -25.0F || temp_c > 105.0F) {
        return std::nullopt;
    }
    return static_cast<std::int16_t>(std::lround(temp_c * 10.0F));
}

std::optional<std::int16_t> AnalogTempSensor::read_tenths_c()
{
    if (!ready_) {
        return std::nullopt;
    }

    // Measure internal VREFINT to derive true VDDA on the Discovery board.
    float vdda = default_vdda_volts;
    std::uint32_t vref_raw = 0U;
    const std::uint16_t vref_cal = *reinterpret_cast<const volatile std::uint16_t*>(vrefint_cal_address);
    if (vref_cal >= 1000U && vref_cal <= 2200U && sample_channel(ADC_CHANNEL_VREFINT, vref_raw) &&
        vref_raw >= 900U) {
        vdda = vrefint_cal_vdda * (static_cast<float>(vref_cal) / static_cast<float>(vref_raw));
        if (vdda < 2.4F || vdda > 3.6F) {
            vdda = default_vdda_volts;
        }
    }

    std::uint32_t pb1_raw = 0U;
    if (!sample_channel(ADC_CHANNEL_9, pb1_raw)) {
        return std::nullopt;
    }

    const float vout = (static_cast<float>(pb1_raw) * vdda) / adc_full_scale;
    return voltage_to_tenths_c(vout);
}

} // namespace stm32f407
