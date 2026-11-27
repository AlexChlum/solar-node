#include "drv8833_control.h"

#include <zephyr/drivers/gpio.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/atomic.h>

LOG_MODULE_REGISTER(drv8833_control, LOG_LEVEL_INF);

/* ESPander J13 header mapping:
 * - IO5  (J13 pin 5, CS)   -> DRV8833 SLP  (HIGH = active, LOW = sleep)
 * - IO18 (J13 pin 3, CLK)  -> DRV8833 AIN1 (and BIN1 if paralleled)
 * - IO19 (J13 pin 1, MISO) -> DRV8833 AIN2 (and BIN2 if paralleled)
 */
#define DRV8833_SLP_PIN   5
#define DRV8833_AIN1_PIN  18
#define DRV8833_AIN2_PIN  19

/* 4 ms per half-cycle -> 8 ms full period (125 Hz alternation).
 * Adjust DRV8833_HALF_PERIOD_MS for slower blink or faster alternation. */
#define DRV8833_HALF_PERIOD_MS 4

static const struct device *const gpio0_dev = DEVICE_DT_GET(DT_NODELABEL(gpio0));

static atomic_t lights_enabled = ATOMIC_INIT(0);
static atomic_t polarity_state = ATOMIC_INIT(0);

static void drv8833_set_outputs_locked(bool pol_a)
{
	if (pol_a) {
		/* Polarity A: AIN1 = HIGH, AIN2 = LOW */
		gpio_pin_set(gpio0_dev, DRV8833_AIN2_PIN, 0);
		gpio_pin_set(gpio0_dev, DRV8833_AIN1_PIN, 1);
	} else {
		/* Polarity B: AIN1 = LOW, AIN2 = HIGH */
		gpio_pin_set(gpio0_dev, DRV8833_AIN1_PIN, 0);
		gpio_pin_set(gpio0_dev, DRV8833_AIN2_PIN, 1);
	}
}

static void drv8833_park_outputs_low(void)
{
	gpio_pin_set(gpio0_dev, DRV8833_AIN1_PIN, 0);
	gpio_pin_set(gpio0_dev, DRV8833_AIN2_PIN, 0);
}

/* Note: On ESP32, k_timer expiry can run in ISR context. Keep pin writes
 * fast and avoid logging inside the timer callback. */
static void drv8833_alt_timer_expiry(struct k_timer *timer)
{
	ARG_UNUSED(timer);

	if (!atomic_get(&lights_enabled)) {
		return;
	}

	int next_pol = atomic_get(&polarity_state) ? 0 : 1;
	atomic_set(&polarity_state, next_pol);
	drv8833_set_outputs_locked(next_pol != 0);
}

K_TIMER_DEFINE(drv8833_alt_timer, drv8833_alt_timer_expiry, NULL);

int drv8833_control_init(void)
{
	if (!device_is_ready(gpio0_dev)) {
		LOG_ERR("gpio0 device not ready");
		return -ENODEV;
	}

	int ret = gpio_pin_configure(gpio0_dev, DRV8833_SLP_PIN, GPIO_OUTPUT_INACTIVE);
	if (ret < 0) {
		LOG_ERR("Failed to configure SLP (IO%d): %d", DRV8833_SLP_PIN, ret);
		return ret;
	}

	ret = gpio_pin_configure(gpio0_dev, DRV8833_AIN1_PIN, GPIO_OUTPUT_INACTIVE);
	if (ret < 0) {
		LOG_ERR("Failed to configure AIN1 (IO%d): %d", DRV8833_AIN1_PIN, ret);
		return ret;
	}

	ret = gpio_pin_configure(gpio0_dev, DRV8833_AIN2_PIN, GPIO_OUTPUT_INACTIVE);
	if (ret < 0) {
		LOG_ERR("Failed to configure AIN2 (IO%d): %d", DRV8833_AIN2_PIN, ret);
		return ret;
	}

	atomic_set(&lights_enabled, 0);
	atomic_set(&polarity_state, 0);
	LOG_INF("DRV8833 control ready (SLP=IO%d, AIN1=IO%d, AIN2=IO%d, half-period=%dms)",
		DRV8833_SLP_PIN, DRV8833_AIN1_PIN, DRV8833_AIN2_PIN, DRV8833_HALF_PERIOD_MS);
	return 0;
}

int drv8833_control_set(bool on)
{
	if (!device_is_ready(gpio0_dev)) {
		return -ENODEV;
	}

	if (on) {
		if (atomic_cas(&lights_enabled, 0, 1)) {
			atomic_set(&polarity_state, 1);
			/* Wake DRV8833 via SLP, drive initial polarity, then start timer */
			gpio_pin_set(gpio0_dev, DRV8833_SLP_PIN, 1);
			drv8833_set_outputs_locked(true);
			k_timer_start(&drv8833_alt_timer,
				      K_MSEC(DRV8833_HALF_PERIOD_MS),
				      K_MSEC(DRV8833_HALF_PERIOD_MS));
			LOG_INF("DRV8833 LEDs ON (alternating every %d ms)", DRV8833_HALF_PERIOD_MS);
		}
	} else {
		if (atomic_cas(&lights_enabled, 1, 0)) {
			k_timer_stop(&drv8833_alt_timer);
			drv8833_park_outputs_low();
			/* Put DRV8833 into low-power sleep mode */
			gpio_pin_set(gpio0_dev, DRV8833_SLP_PIN, 0);
			LOG_INF("DRV8833 LEDs OFF (sleeping)");
		}
	}

	return 0;
}

bool drv8833_control_is_on(void)
{
	return atomic_get(&lights_enabled) != 0;
}