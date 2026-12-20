#include "dither-cpu-render.h"
#include "dither-worker.h"
#include "../obs-utils.h"

#include <math.h>

void dither_cpu_invalidate(dither_filter_data_t *filter)
{
	filter->diffusion_generation++;
	filter->diffusion_ready = false;
	filter->diffusion_staged = false;
}

void dither_cpu_stop_worker(dither_filter_data_t *filter)
{
	dither_worker_destroy(filter->diffusion_worker);
	filter->diffusion_worker = NULL;
}

/* Must be invoked with the OBS graphics context active. This only releases GPU
 * resources and the render-owned upload buffer; resizing never joins a worker. */
void dither_cpu_destroy(dither_filter_data_t *filter)
{
	if (filter->diffusion_prepass)
		gs_texrender_destroy(filter->diffusion_prepass);
	if (filter->diffusion_stage)
		gs_stagesurface_destroy(filter->diffusion_stage);
	if (filter->diffusion_texture)
		gs_texture_destroy(filter->diffusion_texture);
	bfree(filter->diffusion_output);
	filter->diffusion_prepass = NULL;
	filter->diffusion_stage = NULL;
	filter->diffusion_texture = NULL;
	filter->diffusion_output = NULL;
	filter->diffusion_width = filter->diffusion_height = 0;
	dither_cpu_invalidate(filter);
}

static bool ensure_target(dither_filter_data_t *filter, int w, int h)
{
	if (filter->diffusion_width == w && filter->diffusion_height == h && filter->diffusion_prepass &&
	    filter->diffusion_stage && filter->diffusion_texture && filter->diffusion_output)
		return true;
	dither_cpu_destroy(filter);
	size_t bytes = (size_t)w * h * 4;
	filter->diffusion_prepass = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
	filter->diffusion_stage = gs_stagesurface_create(w, h, GS_RGBA);
	filter->diffusion_texture = gs_texture_create(w, h, GS_RGBA, 1, NULL, GS_DYNAMIC);
	filter->diffusion_output = bmalloc(bytes);
	if (!filter->diffusion_prepass || !filter->diffusion_stage || !filter->diffusion_texture ||
	    !filter->diffusion_output) {
		dither_cpu_destroy(filter);
		return false;
	}
	filter->diffusion_width = w;
	filter->diffusion_height = h;
	return true;
}

static void stage_frame(dither_filter_data_t *filter, gs_texture_t *source, gs_effect_t *effect, int w, int h,
			uint32_t frame)
{
	if (filter->param_diffusion_prepass)
		gs_effect_set_float(filter->param_diffusion_prepass, 1.f);
	gs_texrender_reset(filter->diffusion_prepass);
	set_render_parameters();
	set_blending_parameters();
	bool began = gs_texrender_begin(filter->diffusion_prepass, w, h);
	if (began) {
		struct vec4 transparent = {0.f, 0.f, 0.f, 0.f};
		gs_clear(GS_CLEAR_COLOR, &transparent, 1.f, 0);
		gs_ortho(0.f, (float)w, 0.f, (float)h, -100.f, 100.f);
		while (gs_effect_loop(effect, filter->monochromatic ? "DrawMonoSource" : "DrawColorSource"))
			gs_draw_sprite(source, 0, w, h);
		gs_texrender_end(filter->diffusion_prepass);
	}
	gs_blend_state_pop();
	if (filter->param_diffusion_prepass)
		gs_effect_set_float(filter->param_diffusion_prepass, 0.f);
	if (!began)
		return;

	gs_texture_t *corrected = gs_texrender_get_texture(filter->diffusion_prepass);
	if (!corrected)
		return;
	gs_stage_texture(filter->diffusion_stage, corrected);
	filter->diffusion_stage_frame = frame;
	filter->diffusion_staged = true;
}

static void submit_staged_frame(dither_filter_data_t *filter, int w, int h)
{
	filter->diffusion_staged = false;
	uint8_t *mapped = NULL;
	uint32_t stride = 0;
	if (!gs_stagesurface_map(filter->diffusion_stage, &mapped, &stride))
		return;
	dither_worker_submit_palette(filter->diffusion_worker, mapped, stride, w, h,
				     filter->palette_id == RETRO_PALETTE_NONE ? filter->color_steps : 1,
				     filter->dither_type - DITHER_TYPE_FLOYD + 1, filter->diffusion_generation,
				     filter->palette_id == RETRO_PALETTE_NONE ? NULL : &filter->palette,
				     filter->palette_metric, filter->serpentine, filter->diffusion_strength);
	gs_stagesurface_unmap(filter->diffusion_stage);
}

bool dither_cpu_render(dither_filter_data_t *filter, base_filter_data_t *base, gs_texture_t *source,
		       gs_effect_t *effect)
{
	if (!source || !effect || !base->width || !base->height || !filter->param_processed_image ||
	    (filter->palette_id != RETRO_PALETTE_NONE && filter->palette.count < 2))
		return false;

	/* Explicit 1024 logical pixel cap prevents runaway per-frame CPU work at
	 * 4K. Both axes are scaled by the same effective pixel size. */
	float effective = fmaxf(fmaxf(filter->dither_size, 1.f),
				fmaxf((float)base->width / 1024.f, (float)base->height / 1024.f));
	int w = (int)ceilf((float)base->width / effective);
	int h = (int)ceilf((float)base->height / effective);
	if (w < 1 || h < 1 || w > 1024 || h > 1024 || !ensure_target(filter, w, h))
		return false;

	if (filter->diffusion_source_width != base->width || filter->diffusion_source_height != base->height) {
		filter->diffusion_source_width = base->width;
		filter->diffusion_source_height = base->height;
		dither_cpu_invalidate(filter);
	}
	if (!filter->diffusion_worker)
		filter->diffusion_worker = dither_worker_create();
	if (!filter->diffusion_worker)
		return false;

	// Only the render thread touches graphics resources. The worker owns
	// its CPU buffers and never blocks this path waiting for diffusion.
	if (dither_worker_take(filter->diffusion_worker, filter->diffusion_output, w, h,
			       filter->diffusion_generation)) {
		gs_texture_set_image(filter->diffusion_texture, filter->diffusion_output, w * 4, false);
		filter->diffusion_ready = true;
	}
	// Map only a capture from an earlier video tick. Keep at most one
	// staged frame while the worker is occupied; never queue an unbounded backlog.
	if (filter->diffusion_staged && filter->diffusion_stage_frame != base->frame &&
	    dither_worker_idle(filter->diffusion_worker))
		submit_staged_frame(filter, w, h);
	if (!filter->diffusion_staged)
		stage_frame(filter, source, effect, w, h, base->frame);
	if (!filter->diffusion_ready)
		return false;

	gs_effect_set_texture(filter->param_processed_image, filter->diffusion_texture);
	set_render_parameters();
	set_blending_parameters();
	if (!gs_texrender_begin(base->output_texrender, base->width, base->height)) {
		gs_blend_state_pop();
		return false;
	}
	gs_ortho(0.f, (float)base->width, 0.f, (float)base->height, -100.f, 100.f);
	while (gs_effect_loop(effect, "DrawDiffused"))
		gs_draw_sprite(filter->diffusion_texture, 0, base->width, base->height);
	gs_texrender_end(base->output_texrender);
	gs_blend_state_pop();
	return true;
}
