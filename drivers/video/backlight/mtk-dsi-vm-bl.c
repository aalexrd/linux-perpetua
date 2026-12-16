// SPDX-License-Identifier: GPL-2.0-only
/*
 * MediaTek DSI video-mode DCS (0x51) backlight driver.
 */

#include <linux/backlight.h>
#include <linux/bitops.h>
#include <linux/gpio/consumer.h>
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/platform_device.h>
#include <linux/property.h>

#define DSI_START		0x000
#define DSI_START_VM_CMD	BIT(16)

#define DSI_INTSTA		0x00c
#define DSI_INTSTA_VM_CMD_DONE	BIT(5)

#define DSI_VM_CMD_CON		0x130
#define DSI_VM_CMD_EN		BIT(0)
#define DSI_VM_LONG_PKT		BIT(1)
#define DSI_VM_TS_VFP_EN	BIT(5)
#define DSI_VM_TYPE_LONG_WRITE	0x39
#define DSI_VM_LEN_3		3

#define DSI_VM_CMD_DATA0	0x134
#define MIPI_DCS_SET_BRIGHTNESS	0x51

#define MTK_DSI_BL_DEFAULT_MAX	2047

struct mtk_dsi_vm_bl {
	void __iomem *base;
	struct gpio_desc *enable_gpio;
	struct mutex lock;
};

static int mtk_dsi_vm_bl_send_dcs(struct mtk_dsi_vm_bl *bl, u16 level)
{
	u32 con, st, ista, data;
	int ret;

	con = readl(bl->base + DSI_VM_CMD_CON);
	con = (con & 0xfc) | DSI_VM_CMD_EN | DSI_VM_LONG_PKT;
	if (!(con & 0x3c))
		con |= DSI_VM_TS_VFP_EN;
	con |= (DSI_VM_TYPE_LONG_WRITE << 8) | (DSI_VM_LEN_3 << 16);
	writel(con, bl->base + DSI_VM_CMD_CON);

	data = MIPI_DCS_SET_BRIGHTNESS |
	       (((u32)(level >> 8) & 0xff) << 8) |
	       (((u32)level & 0xff) << 16);
	writel(data, bl->base + DSI_VM_CMD_DATA0);

	/* Toggle VM_CMD_START without clearing DSI_START bit 0. */
	st = readl(bl->base + DSI_START);
	writel(st & ~DSI_START_VM_CMD, bl->base + DSI_START);
	writel(st | DSI_START_VM_CMD, bl->base + DSI_START);

	ret = readl_poll_timeout_atomic(bl->base + DSI_INTSTA, ista,
					ista & DSI_INTSTA_VM_CMD_DONE,
					10, 50000);
	if (!ret)
		writel(ista & ~DSI_INTSTA_VM_CMD_DONE,
		       bl->base + DSI_INTSTA);

	return ret;
}

static int mtk_dsi_vm_bl_update_status(struct backlight_device *bd)
{
	struct mtk_dsi_vm_bl *bl = bl_get_data(bd);
	int brightness = backlight_get_brightness(bd);
	int ret;

	mutex_lock(&bl->lock);

	if (brightness > 0 && bl->enable_gpio)
		gpiod_set_value_cansleep(bl->enable_gpio, 1);

	ret = mtk_dsi_vm_bl_send_dcs(bl, clamp_val(brightness, 0, U16_MAX));

	if (brightness == 0 && bl->enable_gpio)
		gpiod_set_value_cansleep(bl->enable_gpio, 0);

	mutex_unlock(&bl->lock);

	return ret;
}

static const struct backlight_ops mtk_dsi_vm_bl_ops = {
	.options = BL_CORE_SUSPENDRESUME,
	.update_status = mtk_dsi_vm_bl_update_status,
};

static int mtk_dsi_vm_bl_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct backlight_properties props = {
		.type = BACKLIGHT_RAW,
	};
	struct mtk_dsi_vm_bl *bl;
	struct backlight_device *bd;
	u32 max_brightness = MTK_DSI_BL_DEFAULT_MAX;
	u32 brightness;

	bl = devm_kzalloc(dev, sizeof(*bl), GFP_KERNEL);
	if (!bl)
		return -ENOMEM;

	mutex_init(&bl->lock);

	bl->base = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(bl->base))
		return PTR_ERR(bl->base);

	bl->enable_gpio = devm_gpiod_get_optional(dev, "enable",
						  GPIOD_OUT_HIGH);
	if (IS_ERR(bl->enable_gpio))
		return dev_err_probe(dev, PTR_ERR(bl->enable_gpio),
				     "failed to get enable GPIO\n");

	device_property_read_u32(dev, "max-brightness", &max_brightness);
	if (!max_brightness || max_brightness > U16_MAX)
		return -EINVAL;

	brightness = max_brightness;
	if (device_property_read_u32(dev, "default-brightness", &brightness))
		device_property_read_u32(dev, "default-brightness-level",
					 &brightness);
	brightness = min(brightness, max_brightness);

	props.max_brightness = max_brightness;
	props.brightness = brightness;

	bd = devm_backlight_device_register(dev, dev_name(dev), dev, bl,
					    &mtk_dsi_vm_bl_ops, &props);
	if (IS_ERR(bd))
		return dev_err_probe(dev, PTR_ERR(bd),
				     "failed to register backlight\n");

	platform_set_drvdata(pdev, bd);
	backlight_update_status(bd);

	return 0;
}

static const struct of_device_id mtk_dsi_vm_bl_of_match[] = {
	{ .compatible = "mediatek,mt6765-dsi-backlight" },
	{ }
};
MODULE_DEVICE_TABLE(of, mtk_dsi_vm_bl_of_match);

static struct platform_driver mtk_dsi_vm_bl_driver = {
	.driver = {
		.name = "mtk-dsi-vm-bl",
		.of_match_table = mtk_dsi_vm_bl_of_match,
	},
	.probe = mtk_dsi_vm_bl_probe,
};
module_platform_driver(mtk_dsi_vm_bl_driver);

MODULE_DESCRIPTION("MediaTek DSI video-mode DCS backlight driver");
MODULE_AUTHOR("Alvaro Rojas <alvaro.rojas.delgado@gmail.com>");
MODULE_LICENSE("GPL");
