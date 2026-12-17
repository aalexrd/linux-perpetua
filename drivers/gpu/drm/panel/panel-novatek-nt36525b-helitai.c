// SPDX-License-Identifier: GPL-2.0-only
/*
 * Novatek NT36525B BOE Helitai 720x1600 MIPI-DSI video-mode panel driver
 */

#include <linux/backlight.h>
#include <linux/delay.h>
#include <linux/device-id/of.h>
#include <linux/gpio/consumer.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/regulator/consumer.h>

#include <drm/drm_mipi_dsi.h>
#include <drm/drm_modes.h>
#include <drm/drm_panel.h>
#include <drm/drm_probe_helper.h>
#include <video/mipi_display.h>

struct nt36525b_helitai {
	struct drm_panel panel;
	struct mipi_dsi_device *dsi;
	struct regulator *avdd;
	struct regulator *avee;
	struct gpio_desc *reset_gpio;
	struct gpio_desc *bl_en_gpio;
	struct backlight_device *backlight;
};

static inline struct nt36525b_helitai *
to_nt36525b_helitai(struct drm_panel *panel)
{
	return container_of(panel, struct nt36525b_helitai, panel);
}

static const struct drm_display_mode nt36525b_helitai_mode = {
	.clock = 87000,
	.hdisplay = 720,
	.hsync_start = 720 + 85,
	.hsync_end = 720 + 85 + 4,
	.htotal = 720 + 85 + 4 + 86,
	.vdisplay = 1600,
	.vsync_start = 1600 + 10,
	.vsync_end = 1600 + 10 + 2,
	.vtotal = 1600 + 10 + 2 + 8,
	.width_mm = 68,
	.height_mm = 151,
};

static int nt36525b_helitai_set_bl(struct nt36525b_helitai *ctx, u16 brightness)
{
	u8 payload[2] = { (brightness >> 8) & 0x07, brightness & 0xff };
	int ret;

	if (brightness > 0 && ctx->bl_en_gpio)
		gpiod_set_value_cansleep(ctx->bl_en_gpio, 1);

	ret = mipi_dsi_dcs_write(ctx->dsi, MIPI_DCS_SET_DISPLAY_BRIGHTNESS,
				 payload, sizeof(payload));

	if (brightness == 0 && ctx->bl_en_gpio)
		gpiod_set_value_cansleep(ctx->bl_en_gpio, 0);

	return ret < 0 ? ret : 0;
}

static int nt36525b_helitai_bl_update_status(struct backlight_device *bl)
{
	struct nt36525b_helitai *ctx = bl_get_data(bl);

	return nt36525b_helitai_set_bl(ctx, backlight_get_brightness(bl));
}

static const struct backlight_ops nt36525b_helitai_bl_ops = {
	.update_status = nt36525b_helitai_bl_update_status,
};

static int nt36525b_helitai_prepare(struct drm_panel *panel)
{
	struct nt36525b_helitai *ctx = to_nt36525b_helitai(panel);
	struct mipi_dsi_multi_context dsi_ctx = { .dsi = ctx->dsi };
	int ret;

	ret = regulator_enable(ctx->avdd);
	if (ret < 0)
		return ret;
	usleep_range(2000, 3000);

	ret = regulator_enable(ctx->avee);
	if (ret < 0) {
		regulator_disable(ctx->avdd);
		return ret;
	}
	usleep_range(11000, 12000);

	if (ctx->reset_gpio) {
		gpiod_set_value_cansleep(ctx->reset_gpio, 1);
		usleep_range(10000, 11000);
		gpiod_set_value_cansleep(ctx->reset_gpio, 0);
		usleep_range(10000, 11000);
		gpiod_set_value_cansleep(ctx->reset_gpio, 1);
		usleep_range(10000, 11000);
		gpiod_set_value_cansleep(ctx->reset_gpio, 0);
		usleep_range(10000, 11000);
	}

	mipi_dsi_dcs_write_seq_multi(&dsi_ctx, 0xFF, 0x23);
	mipi_dsi_msleep(&dsi_ctx, 1);
	mipi_dsi_dcs_write_seq_multi(&dsi_ctx, 0xFB, 0x01);
	mipi_dsi_dcs_write_seq_multi(&dsi_ctx, 0x00, 0x68);
	mipi_dsi_dcs_write_seq_multi(&dsi_ctx, 0x07, 0x00);
	mipi_dsi_dcs_write_seq_multi(&dsi_ctx, 0x08, 0x01);
	mipi_dsi_dcs_write_seq_multi(&dsi_ctx, 0x09, 0x00);

	mipi_dsi_dcs_write_seq_multi(&dsi_ctx, 0xFF, 0x10);
	mipi_dsi_dcs_write_seq_multi(&dsi_ctx, 0xFB, 0x01);
	mipi_dsi_dcs_write_seq_multi(&dsi_ctx, 0x35, 0x00);
	mipi_dsi_dcs_write_seq_multi(&dsi_ctx, 0x51, 0x00, 0x00);
	mipi_dsi_dcs_write_seq_multi(&dsi_ctx, 0x53, 0x2C);
	mipi_dsi_dcs_write_seq_multi(&dsi_ctx, 0x55, 0x00);
	mipi_dsi_dcs_write_seq_multi(&dsi_ctx, 0x68, 0x02, 0x01);

	mipi_dsi_dcs_exit_sleep_mode_multi(&dsi_ctx);
	mipi_dsi_msleep(&dsi_ctx, 120);
	mipi_dsi_dcs_set_display_on_multi(&dsi_ctx);
	mipi_dsi_msleep(&dsi_ctx, 20);

	return dsi_ctx.accum_err;
}

static int nt36525b_helitai_unprepare(struct drm_panel *panel)
{
	struct nt36525b_helitai *ctx = to_nt36525b_helitai(panel);
	struct mipi_dsi_multi_context dsi_ctx = { .dsi = ctx->dsi };

	mipi_dsi_dcs_set_display_off_multi(&dsi_ctx);
	mipi_dsi_msleep(&dsi_ctx, 2);
	mipi_dsi_dcs_enter_sleep_mode_multi(&dsi_ctx);
	mipi_dsi_msleep(&dsi_ctx, 145);

	if (ctx->reset_gpio)
		gpiod_set_value_cansleep(ctx->reset_gpio, 1);

	usleep_range(5000, 6000);
	regulator_disable(ctx->avee);
	usleep_range(2000, 3000);
	regulator_disable(ctx->avdd);
	usleep_range(5000, 6000);

	return dsi_ctx.accum_err;
}

static int nt36525b_helitai_enable(struct drm_panel *panel)
{
	struct nt36525b_helitai *ctx = to_nt36525b_helitai(panel);

	return nt36525b_helitai_set_bl(ctx, backlight_get_brightness(ctx->backlight));
}

static int nt36525b_helitai_disable(struct drm_panel *panel)
{
	struct nt36525b_helitai *ctx = to_nt36525b_helitai(panel);

	return nt36525b_helitai_set_bl(ctx, 0);
}

static int nt36525b_helitai_get_modes(struct drm_panel *panel,
				      struct drm_connector *connector)
{
	return drm_connector_helper_get_modes_fixed(connector,
						    &nt36525b_helitai_mode);
}

static const struct drm_panel_funcs nt36525b_helitai_funcs = {
	.prepare = nt36525b_helitai_prepare,
	.enable = nt36525b_helitai_enable,
	.disable = nt36525b_helitai_disable,
	.unprepare = nt36525b_helitai_unprepare,
	.get_modes = nt36525b_helitai_get_modes,
};

static int nt36525b_helitai_probe(struct mipi_dsi_device *dsi)
{
	struct device *dev = &dsi->dev;
	struct backlight_properties props = {
		.type = BACKLIGHT_RAW,
		.max_brightness = 2047,
		.brightness = 1474,
	};
	struct nt36525b_helitai *ctx;
	int ret;

	ctx = devm_drm_panel_alloc(dev, struct nt36525b_helitai, panel,
				   &nt36525b_helitai_funcs,
				   DRM_MODE_CONNECTOR_DSI);
	if (IS_ERR(ctx))
		return PTR_ERR(ctx);

	ctx->dsi = dsi;
	mipi_dsi_set_drvdata(dsi, ctx);

	ctx->avdd = devm_regulator_get(dev, "avdd");
	if (IS_ERR(ctx->avdd))
		return dev_err_probe(dev, PTR_ERR(ctx->avdd),
				     "Failed to get avdd regulator\n");

	ctx->avee = devm_regulator_get(dev, "avee");
	if (IS_ERR(ctx->avee))
		return dev_err_probe(dev, PTR_ERR(ctx->avee),
				     "Failed to get avee regulator\n");

	ctx->reset_gpio = devm_gpiod_get_optional(dev, "reset", GPIOD_OUT_LOW);
	if (IS_ERR(ctx->reset_gpio))
		return dev_err_probe(dev, PTR_ERR(ctx->reset_gpio),
				     "Failed to get reset GPIO\n");

	ctx->bl_en_gpio = devm_gpiod_get_optional(dev, "bl-enable",
						  GPIOD_OUT_HIGH);
	if (IS_ERR(ctx->bl_en_gpio))
		return dev_err_probe(dev, PTR_ERR(ctx->bl_en_gpio),
				     "Failed to get bl-enable GPIO\n");

	dsi->lanes = 4;
	dsi->format = MIPI_DSI_FMT_RGB888;
	dsi->mode_flags = MIPI_DSI_MODE_VIDEO | MIPI_DSI_MODE_VIDEO_SYNC_PULSE |
			  MIPI_DSI_MODE_LPM;

	ctx->backlight = devm_backlight_device_register(dev, dev_name(dev),
							dev, ctx,
							&nt36525b_helitai_bl_ops,
							&props);
	if (IS_ERR(ctx->backlight))
		return dev_err_probe(dev, PTR_ERR(ctx->backlight),
				     "Failed to register backlight\n");

	ctx->panel.backlight = ctx->backlight;
	ctx->panel.prepare_prev_first = true;

	drm_panel_add(&ctx->panel);

	ret = devm_mipi_dsi_attach(dev, dsi);
	if (ret < 0) {
		drm_panel_remove(&ctx->panel);
		return dev_err_probe(dev, ret, "Failed to attach DSI\n");
	}

	return 0;
}

static void nt36525b_helitai_remove(struct mipi_dsi_device *dsi)
{
	struct nt36525b_helitai *ctx = mipi_dsi_get_drvdata(dsi);

	drm_panel_remove(&ctx->panel);
}

static const struct of_device_id nt36525b_helitai_of_match[] = {
	{ .compatible = "novatek,nt36525b-boe-helitai" },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, nt36525b_helitai_of_match);

static struct mipi_dsi_driver nt36525b_helitai_driver = {
	.probe = nt36525b_helitai_probe,
	.remove = nt36525b_helitai_remove,
	.driver = {
		.name = "panel-novatek-nt36525b-helitai",
		.of_match_table = nt36525b_helitai_of_match,
	},
};
module_mipi_dsi_driver(nt36525b_helitai_driver);

MODULE_DESCRIPTION("Novatek NT36525B BOE Helitai DSI panel driver");
MODULE_LICENSE("GPL");
