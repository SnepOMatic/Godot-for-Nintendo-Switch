/**************************************************************************/
/*  switch_dynres.h                                                       */
/**************************************************************************/
/* Switch port: dynamic resolution. Each frame the 3D render scale moves  */
/* between a ceiling and a floor to hold a frame rate, from the root      */
/* viewport's GPU render time (deko3d timestamp queries).                 */
/*                                                                        */
/* The control law is Ounce2NX's live scene size (include/o2n/livesize.h, */
/* MIT, https://github.com/traumzip/Ounce2NX): a few frames in a row over */
/* the budget step down at once as far as the load says, more frames in a */
/* row with time to spare step up the same way, at least one step; after  */
/* a step, the readings of frames still in flight (made at the old scale) */
/* are ignored. GPU time is taken to follow the pixel count (scale^2).    */
/*                                                                        */
/* Pure: no engine dependencies, so it can be tested on a PC.             */
/**************************************************************************/

#pragma once

#include <math.h>
#include <stdint.h>

// In percent of the frame budget: over it (SWITCH_DYNRES_OVER_N frames in a
// row step down), with time to spare (SWITCH_DYNRES_UNDER_N in a row, half a
// second at 30 fps, step up), and the load a step aims for.
#define SWITCH_DYNRES_OVER 95.0f
#define SWITCH_DYNRES_UNDER 80.0f
#define SWITCH_DYNRES_AIM 85.0f
#define SWITCH_DYNRES_OVER_N 3
#define SWITCH_DYNRES_UNDER_N 15
// Frames whose GPU time is read back after the frame that changed the scale
// but that were made before it (Godot's frame queue plus the readback delay).
#define SWITCH_DYNRES_HOLD 4
// One step: 2.5% of the width and height (32x18 of 1280x720, as Ounce2NX).
#define SWITCH_DYNRES_STEP 0.025f

struct SwitchDynRes {
	float max_scale = 1.0f; // The ceiling (also the start).
	float min_scale = 0.5f; // The floor.
	float scale = 1.0f; // Now.
	int over = 0; // Frames over the budget in a row.
	int under = 0; // Frames with time to spare in a row.
	int hold = 0; // Readings still to ignore after a step.
	uint32_t downs = 0;
	uint32_t ups = 0;
};

inline void switch_dynres_init(SwitchDynRes *d, float p_max, float p_min) {
	*d = SwitchDynRes();
	d->max_scale = p_max;
	d->min_scale = p_min < p_max ? p_min : p_max;
	d->scale = p_max;
}

// The nearest step at or below p (steps counted down from the ceiling).
inline float _switch_dynres_quantize(const SwitchDynRes *d, float p) {
	const float down = ceilf((d->max_scale - p) / SWITCH_DYNRES_STEP - 0.0001f);
	return d->max_scale - down * SWITCH_DYNRES_STEP;
}

// One frame. p_gpu_ms: the GPU time of a recent frame (<= 0: none yet);
// p_budget_ms: the time one frame may take at the target rate. True when the
// scale changed (read it from d->scale).
inline bool switch_dynres_note(SwitchDynRes *d, double p_gpu_ms, double p_budget_ms) {
	if (p_gpu_ms <= 0.0 || p_budget_ms <= 0.0 || d->max_scale <= d->min_scale) {
		return false;
	}
	if (d->hold > 0) {
		d->hold--;
		return false;
	}
	const float load = (float)(p_gpu_ms / p_budget_ms * 100.0);
	// The scale at which the load would be the aim (pixels ~ scale^2).
	const float aim_scale = d->scale * sqrtf(SWITCH_DYNRES_AIM / (load > 1.0f ? load : 1.0f));
	float next = d->scale;
	if (load > SWITCH_DYNRES_OVER) {
		d->under = 0;
		if (++d->over < SWITCH_DYNRES_OVER_N) {
			return false;
		}
		d->over = 0;
		next = _switch_dynres_quantize(d, aim_scale); // At or below the aim.
		if (next > d->scale - SWITCH_DYNRES_STEP * 0.5f) {
			next = d->scale - SWITCH_DYNRES_STEP; // At least one step.
		}
	} else if (load < SWITCH_DYNRES_UNDER) {
		d->over = 0;
		if (++d->under < SWITCH_DYNRES_UNDER_N) {
			return false;
		}
		d->under = 0;
		next = _switch_dynres_quantize(d, aim_scale);
		if (next < d->scale + SWITCH_DYNRES_STEP * 0.5f) {
			next = d->scale + SWITCH_DYNRES_STEP;
		}
	} else {
		d->over = 0;
		d->under = 0;
		return false;
	}
	if (next < d->min_scale) {
		next = d->min_scale;
	}
	if (next > d->max_scale) {
		next = d->max_scale;
	}
	if (fabsf(next - d->scale) < SWITCH_DYNRES_STEP * 0.5f) {
		return false; // Already at the floor or the ceiling.
	}
	if (next < d->scale) {
		d->downs++;
	} else {
		d->ups++;
	}
	d->scale = next;
	d->hold = SWITCH_DYNRES_HOLD;
	return true;
}
