/*
 * Minimal i.MX8M PWM driver for the DEBIX Model A M7.
 *
 * The Zephyr fsl,imx27-pwm driver (pwm_imx.c) depends on i.MX6/7 specific
 * clock helpers (device_imx.h / get_pwm_clock_freq) that do not exist for
 * i.MX8M.  This driver programs the same PWM IP directly and enables the
 * PWM clock gate in the CCM, which the generic driver does not do.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/device.h>
#include <zephyr/kernel.h>
#include <zephyr/drivers/pinctrl.h>
#include <zephyr/drivers/pwm.h>
#include <zephyr/dt-bindings/pwm/pwm.h>
#include <zephyr/sys/util.h>

#if defined(CONFIG_PWM)

#define DT_DRV_COMPAT fsl_imx27_pwm

#define PWM_REG(addr) (*(volatile uint32_t *)(uintptr_t)(addr))

#define PWM_CR_OFF   0x00
#define PWM_SAR_OFF  0x0C
#define PWM_PR_OFF   0x10

#define PWM_CR_EN        (1U << 0)
#define PWM_CR_SWR       (1U << 3)
#define PWM_CR_PRESC(x)  (((x) & 0xFFFU) << 4)
#define PWM_CR_CLKSRC(x) (((x) & 0x3U) << 16)
#define PWM_CR_DBGEN     (1U << 22)
#define PWM_CR_WAITEN    (1U << 23)
#define PWM_CR_DOZEN     (1U << 24)

#define DEBIX_CCM_BASE  0x30380000UL
#define CCM_CCGR_SET(n) PWM_REG(DEBIX_CCM_BASE + 0x4000 + (n) * 0x10 + 4)
#define CCM_ROOT_SET(n) PWM_REG(DEBIX_CCM_BASE + 0x8000 + (n) * 0x80 + 4)

struct debix_pwm_config {
	uintptr_t base;
	uint32_t clock_hz;
	uint16_t prescaler;
	const struct pinctrl_dev_config *pincfg;
};

struct debix_pwm_data {
	uint32_t period_cycles;
};

static void debix_pwm_clock_enable(uintptr_t base)
{
	uint32_t gate;
	uint32_t root;

	switch (base) {
	case 0x30660000U:
		gate = 40U;	/* kCLOCK_Pwm1 */
		root = 103U;	/* kCLOCK_Pwm1ClkRoot */
		break;
	case 0x30670000U:
		gate = 41U;	/* kCLOCK_Pwm2 */
		root = 104U;	/* kCLOCK_Pwm2ClkRoot */
		break;
	case 0x30680000U:
		gate = 42U;	/* kCLOCK_Pwm3 */
		root = 105U;	/* kCLOCK_Pwm3ClkRoot */
		break;
	case 0x30690000U:
		gate = 43U;	/* kCLOCK_Pwm4 */
		root = 106U;	/* kCLOCK_Pwm4ClkRoot */
		break;
	default:
		return;
	}

	/* Root mux defaults to OSC24M on these boards, so clock_hz = 24 MHz. */
	CCM_ROOT_SET(root) = 1U;
	CCM_CCGR_SET(gate) = 3U;
}

static int debix_pwm_set_cycles(const struct device *dev, uint32_t channel,
				uint32_t period_cycles, uint32_t pulse_cycles,
				pwm_flags_t flags)
{
	const struct debix_pwm_config *cfg = dev->config;
	struct debix_pwm_data *data = dev->data;
	uintptr_t base = cfg->base;

	if (channel != 0U || flags != 0U) {
		return -ENOTSUP;
	}
	if (period_cycles < 3U || period_cycles > 0xFFFFU) {
		return -EINVAL;
	}
	if (pulse_cycles > period_cycles) {
		pulse_cycles = period_cycles;
	}

	/*
	 * Re-apply the pin mux on every update: machine.Pin() may have taken the
	 * pad over as a GPIO in the meantime, and the PWM device is only
	 * initialised once at boot.
	 */
	(void)pinctrl_apply_state(cfg->pincfg, PINCTRL_STATE_DEFAULT);

	/* Clear the sample FIFO before changing the period. */
	PWM_REG(base + PWM_CR_OFF) = PWM_CR_SWR;
	for (int i = 0; i < 100; i++) {
		if ((PWM_REG(base + PWM_CR_OFF) & PWM_CR_SWR) == 0U) {
			break;
		}
		k_msleep(1);
	}

	PWM_REG(base + PWM_SAR_OFF) = pulse_cycles;
	PWM_REG(base + PWM_PR_OFF) = period_cycles - 2U;
	data->period_cycles = period_cycles;

	PWM_REG(base + PWM_CR_OFF) = PWM_CR_EN | PWM_CR_PRESC(cfg->prescaler) |
				     PWM_CR_CLKSRC(2) | PWM_CR_DBGEN |
				     PWM_CR_WAITEN | PWM_CR_DOZEN;

	return 0;
}

static int debix_pwm_get_cycles_per_sec(const struct device *dev,
					uint32_t channel, uint64_t *cycles)
{
	const struct debix_pwm_config *cfg = dev->config;

	if (channel != 0U) {
		return -ENOTSUP;
	}

	*cycles = (uint64_t)cfg->clock_hz >> cfg->prescaler;

	return 0;
}

static int debix_pwm_init(const struct device *dev)
{
	const struct debix_pwm_config *cfg = dev->config;
	int err;

	err = pinctrl_apply_state(cfg->pincfg, PINCTRL_STATE_DEFAULT);
	if (err < 0) {
		return err;
	}

	debix_pwm_clock_enable(cfg->base);
	PWM_REG(cfg->base + PWM_CR_OFF) = 0U;

	return 0;
}

#define DEBIX_PWM_INIT(n)							\
	PINCTRL_DT_INST_DEFINE(n);						\
	static const struct debix_pwm_config debix_pwm_config_##n = {		\
		.base = DT_INST_REG_ADDR(n),					\
		.clock_hz = 24000000U,						\
		.prescaler = DT_INST_PROP(n, prescaler),			\
		.pincfg = PINCTRL_DT_INST_DEV_CONFIG_GET(n),			\
	};									\
	static struct debix_pwm_data debix_pwm_data_##n;			\
	static const struct pwm_driver_api debix_pwm_api_##n = {		\
		.set_cycles = debix_pwm_set_cycles,				\
		.get_cycles_per_sec = debix_pwm_get_cycles_per_sec,		\
	};									\
	DEVICE_DT_INST_DEFINE(n, debix_pwm_init, NULL,				\
			      &debix_pwm_data_##n, &debix_pwm_config_##n,	\
			      POST_KERNEL, CONFIG_PWM_INIT_PRIORITY,		\
			      &debix_pwm_api_##n);

DT_INST_FOREACH_STATUS_OKAY(DEBIX_PWM_INIT)

#endif /* CONFIG_PWM */

