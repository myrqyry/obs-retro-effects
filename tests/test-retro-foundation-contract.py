#!/usr/bin/env python3
"""Source contracts for small OBS filter fixes; real render smoke tests supplement these."""
from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[1]

def source(path):
    return (ROOT / path).read_text()

class RetroFoundationContract(unittest.TestCase):
    def test_bloom_allocates_its_own_struct(self):
        self.assertIn("bzalloc(sizeof(bloom_data_t))", source("src/blur/bloom.c"))

    def test_blur_and_bloom_are_not_created_for_every_filter(self):
        c = source("src/obs-retro-effects-filter.c")
        create = c.split("static void *retro_effects_filter_create(obs_data_t *settings, obs_source_t *source)\n{", 1)[1].split("\n}", 1)[0]
        self.assertNotIn("blur_create(filter)", create)
        self.assertNotIn("bloom_create(filter)", create)
        for name in ("blur", "bloom"):
            destroy = source(f"src/blur/{name}.c").split(f"void {name}_destroy(", 1)[1].split("\n}", 1)[0]
            self.assertIn(f"if (!filter->{name}_data)", destroy)

    def test_vhs_wrinkle_default_and_unset_match_live_key(self):
        c = source("src/filters/vhs.c")
        self.assertIn('obs_data_set_default_double(settings, "vhs_wrinkle_occurrence", 10.0)', c)
        self.assertIn('obs_data_unset_user_value(settings, "vhs_wrinkle_occurrence")', c)
        self.assertIn('obs_data_unset_user_value(settings, "vhs_wrinkle_occurrence_prob")', c)

    def test_ntsc_saturation_uses_its_own_parameter_guard(self):
        c = source("src/filters/ntsc.c")
        self.assertRegex(c, r'if\s*\(filter->param_decode_saturation\)\s*\{\s*gs_effect_set_float\(filter->param_decode_saturation,')

    def test_scanlines_sawtooth_is_implemented_and_selected(self):
        c = source("src/filters/scan-lines.c")
        shader = source("data/shaders/scan-lines.effect")
        self.assertIn("case SCANLINES_PROFILE_SAWTOOTH:", c)
        self.assertIn('"DrawSawtooth"', c)
        self.assertIn("float4 sawtoothImage(", shader)
        self.assertRegex(shader, r'technique\s+DrawSawtooth\b')

    def test_scanlines_intensity_defaults_and_resets(self):
        c = source("src/filters/scan-lines.c")
        self.assertRegex(c, r'obs_data_set_default_double\(settings, "scanlines_intensity",\s*\d+(?:\.\d+)?\)')
        self.assertIn('obs_data_unset_user_value(settings, "scanlines_intensity")', c)

    def test_dither_diffusion_defaults_match_live_keys(self):
        c = source("src/filters/dither.c")
        self.assertIn('obs_data_set_default_bool(settings, "dither_serpentine", false)', c)
        self.assertRegex(c, r'obs_data_set_default_double\(settings, "dither_diffusion_strength",\s*1\.0\)')
        self.assertIn('obs_data_unset_user_value(settings, "dither_serpentine")', c)
        self.assertIn('obs_data_unset_user_value(settings, "dither_diffusion_strength")', c)

    def test_direct_effect_outputs_preserve_input_texrender_format(self):
        for name in ("analog-glitch", "cathode-boot", "chromatic-aberration", "codec", "crt", "dither",
                     "digital-glitch", "interlace", "ntsc", "posterize", "scan-lines", "vhs"):
            c = source(f"src/filters/{name}.c")
            self.assertRegex(
                c,
                r"create_or_reset_texrender_format\(\s*base->output_texrender,\s*&base->output_texrender_format,\s*"
                r"base->input_texrender_format\)",
                name,
            )
            self.assertNotIn("create_or_reset_texrender(base->output_texrender)", c, name)

    def test_texrender_swaps_preserve_format_tracking(self):
        for name in ("frame-skip", "posterize"):
            c = source(f"src/filters/{name}.c")
            self.assertIn("base->input_texrender_format = format_tmp;", c, name)
        c = source("src/filters/interlace.c")
        self.assertIn("filter->buffer_texrender_format = format_tmp;", c)
        for name in ("bloom-f", "crt", "matrix-rain"):
            c = source(f"src/filters/{name}.c")
            self.assertIn("data->bloom_data->output_format = format_tmp;", c, name)

    def test_bloom_blur_pipeline_preserves_format(self):
        bloom = source("src/blur/bloom.c")
        self.assertRegex(bloom, r"create_or_reset_texrender_format\(\s*bloom_data->brightness_threshold_buffer")
        self.assertRegex(bloom, r"create_or_reset_texrender_format\(\s*bloom_data->output")
        blur = source("src/blur/blur.c")
        self.assertIn("kawase_levels_format", blur)
        self.assertRegex(blur, r"create_or_reset_texrender_format\(\s*data->blur_output")
        for path in ("src/blur/bloom.h", "src/blur/blur.h", "src/filters/crt.h", "src/filters/matrix-rain.h"):
            self.assertIn("enum gs_color_format", source(path), path)

    def test_filters_use_shared_shader_cache(self):
        expected = {f"src/filters/{name}.c" for name in (
            "analog-glitch", "cathode-boot", "chromatic-aberration", "codec", "crt", "digital-glitch",
            "dither", "interlace", "matrix-rain", "ntsc", "posterize", "scan-lines", "vhs")}
        expected |= {"src/blur/bloom.c", "src/blur/blur.c", "src/obs-retro-effects-filter.c"}
        for path in sorted(expected):
            c = source(path)
            self.assertIn("retro_effect_cache_acquire(", c, path)
            self.assertIn("retro_effect_cache_release(", c, path)
            self.assertNotIn("gs_effect_create(", c, path)
            self.assertNotIn("gs_effect_destroy(", c, path)
        utils = source("src/obs-utils.c")
        self.assertNotIn("load_shader_effect", utils)

    def test_posterize_failed_source_render_passes_through(self):
        c = source("src/filters/posterize.c")
        mapped = c.split("source_texture = rendered ?", 1)[1].split("set_render_parameters();", 1)[0]
        self.assertIn("if (!source_texture)", mapped)

    def test_posterize_reuses_render_target_and_releases_resources(self):
        c = source("src/filters/posterize.c")
        h = source("src/filters/posterize.h")
        self.assertIn("gs_texrender_t *color_source_render;", h)
        self.assertIn("gs_texrender_reset(filter->color_source_render)", c)
        self.assertIn("gs_texrender_destroy(data->color_source_render)", c)
        self.assertIn("dstr_free(&data->color_source_name)", c)
        self.assertNotIn("gs_texrender_t *color_source_render = NULL", c)
        self.assertRegex(c, r'if\s*\(filter->color_source\)\s*\{\s*obs_weak_source_release\(filter->color_source\)')

if __name__ == "__main__":
    unittest.main()
