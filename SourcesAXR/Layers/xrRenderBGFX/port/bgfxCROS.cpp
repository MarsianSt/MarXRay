#include "stdafx.h"
#pragma hdrstop

#include "bgfxCROS.h"
#include "FBasicVisual.h"
#include "../bgfxRenderInterface.h"

#include "../../../xrEngine/IGame_Level.h"
#include "../../../xrEngine/device.h"

#include <unordered_map>
#include <algorithm>

// Tunables owned by the xrRender module (xrRender/xrRender_console.cpp:318-324).
// Not linked here, so the reference defaults are used.
static const float kDhemiSkyScale = 0.08f;
static const int kDhemiCount = 5;
static const float kLtSmooth = 1.f;

// Stage 2 constants. Same source as above (xrRender/xrRender_console.cpp:319-320
// and Layers/xrRender/LightTrack.h:9-10) - all three are the reference defaults.
static const float kDhemiLightScale = 0.2f; // ps_r2_dhemi_light_scale
static const float kDhemiLightFlow  = 0.1f; // ps_r2_dhemi_light_flow
static const float kLtInc           = 4.f;   // lt_inc, LightTrack.h:9
static const float kLtDec           = 2.f;   // lt_dec, LightTrack.h:10

// Sample directions (Layers/xrRender/LightTrack.cpp:108-141, active table).
static const float kHdir[26][3] =
{
	{-0.26287f,	0.52573f,	0.80902f	},
	{0.27639f,	0.44721f,	0.85065f	},
	{-0.95106f,	0.00000f,	0.30902f	},
	{-0.95106f,	0.00000f,	-0.30902f	},
	{0.58779f,	0.00000f,	-0.80902f	},
	{0.58779f,	0.00000f,	0.80902f	},

	{-0.00000f,	0.00000f,	1.00000f	},
	{0.52573f,	0.85065f,	0.00000f	},
	{-0.26287f,	0.52573f,	-0.80902f	},
	{-0.42533f,	0.85065f,	0.30902f	},
	{0.95106f,	0.00000f,	0.30902f	},
	{0.95106f,	0.00000f,	-0.30902f	},


	{0.00000f,	1.00000f,	0.00000f	},
	{-0.58779f,	0.00000f,	0.80902f	},
	{-0.72361f,	0.44721f,	0.52573f	},
	{-0.72361f,	0.44721f,	-0.52573f	},
	{-0.58779f,	0.00000f,	-0.80902f	},
	{0.16246f,	0.85065f,	-0.50000f	},

	{0.89443f,	0.44721f,	0.00000f	},
	{-0.85065f,	0.52573f,	-0.00000f	},
	{0.16246f,	0.85065f,	0.50000f	},
	{0.68819f,	0.52573f,	-0.50000f	},
	{0.27639f,	0.44721f,	-0.85065f	},
	{0.00000f,	0.00000f,	-1.00000f	},

	{-0.42533f,	0.85065f,	-0.30902f	},
	{0.68819f,	0.52573f,	0.50000f	},
};

// Tick throttling (Layers/xrRender/LightTrack.cpp:292-297).
static const s32 kUTFirstTimeMin = 1;
static const s32 kUTFirstTimeMax = 1;
static const s32 kUTPosChangedMin = 3;
static const s32 kUTPosChangedMax = 6;
static const s32 kUTIdleMin = 1000;
static const s32 kUTIdleMax = 2000;

bgfxCROS::bgfxCROS()
{
	dwFrame = u32(-1);
	dwFrameSmooth = u32(-1);
	result_count = 0;
	result_iterator = 0;
	result_sun = 0; // LightTrack.cpp:31
	hemi_value = 0.5f; // LightTrack.cpp:32
	hemi_smooth = 0.5f; // LightTrack.cpp:33
	sun_value = 0.2f; // LightTrack.cpp:34
	sun_smooth = 0.2f; // LightTrack.cpp:35
	approximate.set(0, 0, 0); // LightTrack.cpp:23
	for (size_t i = 0; i < BGFX_CROS_NUM_FACES; ++i)
		hemi_cube[i] = hemi_cube_smooth[i] = 0;
	last_position.set(0.0f, 0.0f, 0.0f);
  ticks_to_update = 0;
  sky_rays_uptodate = 0;
  vis_radius = 0.f;
  }

void bgfxCROS::accum_hemi(float* cube, const Fvector& dir, float scale)
{
	if (dir.x > 0)
		cube[BGFX_CROS_POS_X] += dir.x * scale;
	else
		cube[BGFX_CROS_NEG_X] -= dir.x * scale;

	if (dir.y > 0)
		cube[BGFX_CROS_POS_Y] += dir.y * scale;
	else
		cube[BGFX_CROS_NEG_Y] -= dir.y * scale;

	if (dir.z > 0)
		cube[BGFX_CROS_POS_Z] += dir.z * scale;
	else
		cube[BGFX_CROS_NEG_Z] -= dir.z * scale;
}

// Reference CROS_impl::add (LightTrack.cpp:55-71): the per-object track of the
// lamps that touched this object since it entered the sphere, with the frame
// stamp the visibility pass prunes on.
void bgfxCROS::add(light* source)
{
	for (size_t id = 0; id < track.size(); ++id)
	{
		if (source == track[id].source)
		{
			track[id].frame_touched = Device.dwFrame;
			return;
		}
	}

	Item L;
	L.frame_touched = Device.dwFrame;
	L.source = source;
	L.cache.verts[0].set(0, 0, 0);
	L.cache.verts[1].set(0, 0, 0);
	L.cache.verts[2].set(0, 0, 0);
	L.test = 0.f;
	L.energy = 0.f;
	track.push_back(L);
}

// Reference CROS_impl::prepare_lights (LightTrack.cpp:427-518).
void bgfxCROS::prepare_lights(const Fvector& position, CObject* object, float radius)
{
	if (!g_pGameLevel || !g_SpatialSpace)
		return;
	float dt = Device.fTimeDelta; // LightTrack.cpp:430

	// Select nearest lights (LightTrack.cpp:438-455): refill
	// RImplementation.lstSpatial through g_SpatialSpace->q_box with
	// STYPE_LIGHTSOURCEHEMI and admit the static lamps in range, verbatim.
	Fvector bb_size = { radius, radius, radius }; // LightTrack.cpp:439
	g_SpatialSpace->q_box(RImplementation.lstSpatial, 0, STYPE_LIGHTSOURCEHEMI, position, bb_size);
	for (u32 o_it = 0; o_it < RImplementation.lstSpatial.size(); ++o_it)
	{
		ISpatial* spatial = RImplementation.lstSpatial[o_it];
		light* source = (light*)(spatial->dcast_Light());
		VERIFY(source); // LightTrack.cpp:449, sanity check
		float R = radius + source->range; // LightTrack.cpp:450
		if (position.distance_to(source->position) < R // LightTrack.cpp:451
			&& source->flags.bStatic) // LightTrack.cpp:453
			add(source);
	}

	// Trace visibility (LightTrack.cpp:458-498).
	lights.clear();
	for (s32 id = 0; id < s32(track.size()); id++)
	{
		// remove untouched lights
		if (track[id].frame_touched != Device.dwFrame)
		{
			track.erase(track.begin() + id);
			id--;
			continue;
		}

		// Trace visibility
		Fvector P, D;
		float amount = 0;
		light* xrL = track[id].source;
		Fvector& LP = xrL->position;
		P = position; // LightTrack.cpp:477, the R2 path samples the centre

		// point/spot
		float f = D.sub(P, LP).magnitude();
		// The reference excludes the tracked object from this ray
		// (LightTrack.cpp:482, _object = dynamic_cast<CObject*>(O)). The port's
		// submit path carries no such object: bgfxRenderCompat.cpp:2538 hands
		// over a CKinematics* reinterpreted as CObject*, and a world visual is
		// not a CObject at all, so passing it as the collider's ignore_object
		// would make the CDB dereference a foreign type. NULL is the same
		// stand-in the sky rays use (bgfxCROS.cpp, calc_sky_hemi_value), with
		// the same cost: the model may occlude itself, which reads slightly
		// darker than the reference.
		if (g_pGameLevel->ObjectSpace.RayTest(LP, D.div(f), f, collide::rqtStatic, &track[id].cache, NULL))
			amount -= kLtDec; // LightTrack.cpp:482
		else
			amount += kLtInc; // LightTrack.cpp:483
		track[id].test += amount * dt;
		clamp(track[id].test, -.5f, 1.f); // LightTrack.cpp:484
		track[id].energy = .9f * track[id].energy + .1f * track[id].test; // LightTrack.cpp:485

		// Select light
		float E = track[id].energy * xrL->color.intensity(); // LightTrack.cpp:488
		if (E > EPS)                                          // LightTrack.cpp:489
		{
			lights.push_back(Light());
			Light& L = lights.back();
			L.source = xrL;                                              // LightTrack.cpp:493
			L.color.mul_rgb(xrL->color, track[id].energy / 2);         // LightTrack.cpp:494
			L.energy = track[id].energy / 2;                             // LightTrack.cpp:495
			if (!xrL->flags.bStatic)                             // LightTrack.cpp:496
			{
				L.color.mul_rgb(.5f);
				L.energy *= .5f;
			}
		}
	}

	// Sort lights by importance - important for R1-shadows (LightTrack.cpp:515)
	std::sort(lights.begin(), lights.end(),
		[](const Light& L1, const Light& L2) { return L1.energy > L2.energy; });
	(void)object;
}

void bgfxCROS::calc_sky_hemi_value(const Fvector& position)
{
	if (!g_pGameLevel)
		return;
	sky_rays_uptodate += kDhemiCount;
	sky_rays_uptodate = std::min(sky_rays_uptodate, (s32)26);
	for (int it = 0; it < kDhemiCount; ++it)
	{
		u32 sample = 0;
		if (result_count < 26)
		{
			sample = result_count;
			result_count++;
		}
		else
		{
			sample = (result_iterator % 26);
			result_iterator++;
		}
		Fvector direction;
		direction.set(kHdir[sample][0], kHdir[sample][1], kHdir[sample][2]).normalize();
		// CObject* ignore is NULL: the port's submit path carries no
		// IRenderable, so there is no object to exclude (engine precedent for
		// a NULL ignore: xrEngine/CarInput.cpp:306). The reference excludes
		// the tracked object itself; self-occlusion therefore reads slightly
		// darker here. Stage 2 keeps the same stand-in for the lamp visibility
		// trace (prepare_lights), where the port's object argument is a
		// CKinematics* reinterpreted as CObject* and could not be handed to
		// the collider at all.
		result[sample] = !g_pGameLevel->ObjectSpace.RayTest(position, direction, 50.f, collide::rqtStatic, &cache[sample], NULL);
	}
	int _pass = 0;
	for (int it = 0; it < result_count; it++)
		if (result[it])
			_pass++;
	hemi_value = float(_pass) / float(result_count ? result_count : 1);
	hemi_value *= kDhemiSkyScale;
	for (int it = 0; it < result_count; it++)
	{
		if (result[it])
		{
			Fvector dir;
			accum_hemi(hemi_cube, dir.set(kHdir[it][0], kHdir[it][1], kHdir[it][2]), kDhemiSkyScale);
		}
	}
}

void bgfxCROS::update(const Fvector& position, CObject* object)
{
	if (dwFrame == Device.dwFrame)
		return;
	dwFrame = Device.dwFrame;
	for (size_t i = 0; i < BGFX_CROS_NUM_FACES; ++i)
		hemi_cube[i] = 0;
  bool bFirstTime = (0 == result_count);
  calc_sun_value(position, object);
  calc_sky_hemi_value(position);
  // The reference's call order is load-bearing (LightTrack.cpp:203): sun,
  // sky, then the lamps, all into the same cube, with the first-time snapshot
  // taken after them.
  prepare_lights(position, object, vis_radius);
  Fvector lacc = { 0, 0, 0 };
  accum_lamp_hemi(position, lacc);

  // Process ambient lighting and approximate average lighting
  // (LightTrack.cpp:215-227, :274-286). MODE is the reference default
  // TRACE_ALL (LightTrack.cpp:49), so all three TRACE_ branches below are
  // taken unconditionally - the same substitution calc_sun_value documents.
  // CEnvDescriptorMixer derives from CEnvDescriptor (Environment.h:258).
  CEnvDescriptor& desc = *g_pGamePersistent->Environment().CurrentEnv;
  Fvector accum = { desc.ambient.x, desc.ambient.y, desc.ambient.z };
  Fvector hemi = { desc.hemi_color.x, desc.hemi_color.y, desc.hemi_color.z };
  Fvector sun_ = { desc.sun_color.x, desc.sun_color.y, desc.sun_color.z };
  hemi.mul(hemi_smooth);
  accum.add(hemi);
  sun_.mul(sun_smooth);
  accum.add(sun_);
  accum.add(lacc);

  //clamp(hemi_value, 0.0f, 1.0f); //Possibly can change hemi value
  if (bFirstTime)
  {
	hemi_smooth = hemi_value; // LightTrack.cpp:281
	CopyMemory(hemi_cube_smooth, hemi_cube, BGFX_CROS_NUM_FACES * sizeof(float));
  }
  update_smooth(position, object);
  approximate = accum; // LightTrack.cpp:286
}

// LightTrack.cpp:225-268: the lamp term of the cube. lacc is the reference's
// loop-local accumulator (LightTrack.cpp:226, :251-253, :274) handed out so
// update() can fold it into approximate exactly once, as the reference does.
void bgfxCROS::accum_lamp_hemi(const Fvector& position, Fvector& lacc)
{
	lacc.set(0, 0, 0);
	float hemi_cube_light[BGFX_CROS_NUM_FACES] = { 0, 0, 0, 0, 0, 0 }; // LightTrack.cpp:228
	for (size_t lit = 0; lit < lights.size(); lit++)
	{
		light* L = lights[lit].source;
		float d = L->position.distance_to(position); // LightTrack.cpp:232

		// LightTrack.cpp:235-236 verbatim, the bStatic weight included.
		float a = (1 / (L->attenuation0 + L->attenuation1 * d + L->attenuation2 * d * d) - d * L->falloff)
			* (L->flags.bStatic ? 1.f : 2.f);
		a = (a > 0) ? a : 0.0f; // LightTrack.cpp:236

		Fvector dir;
		dir.sub(L->position, position);
		dir.normalize_safe(); // LightTrack.cpp:240

		// multiply intensity on attenuation and accumulate result in hemi cube face
		float koef = (lights[lit].color.r + lights[lit].color.g + lights[lit].color.b) / 3.0f * a
			* kDhemiLightScale; // LightTrack.cpp:243-244
		accum_hemi(hemi_cube_light, dir, koef); // LightTrack.cpp:246

		lacc.x += lights[lit].color.r * a; // LightTrack.cpp:251-253
		lacc.y += lights[lit].color.g * a;
		lacc.z += lights[lit].color.b * a;
	}

	const float minHemiValue = 1 / 255.f; // LightTrack.cpp:256
	float hemi_light = (lacc.x + lacc.y + lacc.z) / 3.0f * kDhemiLightScale; // LightTrack.cpp:258
	hemi_value += hemi_light; // LightTrack.cpp:260
	hemi_value = std::max(hemi_value, minHemiValue); // LightTrack.cpp:261

	for (size_t i = 0; i < BGFX_CROS_NUM_FACES; ++i)
	{
		// LightTrack.cpp:265, NUM_FACES/2 == 3
		hemi_cube[i] += hemi_cube_light[i] * (1 - kDhemiLightFlow)
			+ kDhemiLightFlow * hemi_cube_light[(i + BGFX_CROS_NUM_FACES / 2) % BGFX_CROS_NUM_FACES];
		hemi_cube[i] = std::max(hemi_cube[i], minHemiValue); // LightTrack.cpp:266
	}
}

void bgfxCROS::smart_update(const Fvector& position, CObject* object)
{
	--ticks_to_update;
	if (ticks_to_update <= 0)
	{
    update(position, object);
    last_position = position;
		if (result_count < 26)
			ticks_to_update = ::Random.randI(kUTFirstTimeMin, kUTFirstTimeMax + 1);
		else if (sky_rays_uptodate < 26)
			ticks_to_update = ::Random.randI(kUTPosChangedMin, kUTPosChangedMax + 1);
		else
			ticks_to_update = ::Random.randI(kUTIdleMin, kUTIdleMax + 1);
	}
	else
	{
		if (!last_position.similar(position, 0.15f))
		{
			sky_rays_uptodate = 0;
      update(position, object);
      last_position = position;
			if (result_count < 26)
				ticks_to_update = ::Random.randI(kUTFirstTimeMin, kUTFirstTimeMax + 1);
			else
				ticks_to_update = ::Random.randI(kUTPosChangedMin, kUTPosChangedMax + 1);
		}
	}
}

void bgfxCROS::update_smooth(const Fvector& position, CObject* object)
{
	if (dwFrameSmooth == Device.dwFrame)
		return;
	dwFrameSmooth = Device.dwFrame;
  smart_update(position, object);
  // hemi & sun: update and smooth (LightTrack.cpp:344-368, R4 arm).
  // ps_r2_lt_smooth is kLtSmooth above (not linked, reference default).
  float l_f = Device.fTimeDelta * kLtSmooth;
  clamp(l_f, 0.f, 1.f);
  float l_i = 1.f - l_f;
  hemi_smooth = hemi_value * l_f + hemi_smooth * l_i; // LightTrack.cpp:362
  sun_smooth = sun_value * l_f + sun_smooth * l_i; // LightTrack.cpp:363
  for (size_t i = 0; i < BGFX_CROS_NUM_FACES; ++i)
	hemi_cube_smooth[i] = hemi_cube[i] * l_f + hemi_cube_smooth[i] * l_i;
}

// Calculates sun part of ambient occlusion (LightTrack.cpp:370-385, R4 arm).
// MODE is the reference default TRACE_ALL, so the TRACE_SUN branch is taken
// unconditionally; RImplementation.Lights is the ported CLight_DB
// (bgfxRenderCompat.h:77) whose sun_adapted the reference reads at :376.
void bgfxCROS::calc_sun_value(const Fvector& position, CObject* object)
{
	light* sun = (light*)RImplementation.Lights.sun_adapted._get();
	if (--result_sun < 0)
	{
		result_sun += ::Random.randI(26 / 4, 26 / 2);
		Fvector direction;
		direction.set(sun->direction).invert().normalize();
		sun_value = !(g_pGameLevel->ObjectSpace.RayTest(position, direction, 500.f, collide::rqtBoth, &cache_sun, object)) ? 1.f : 0.f;
	}
}

void bgfxCROS::update_object(const Fmatrix& xform, const vis_data& vis, CObject* object)
{
	if (!g_pGameLevel)
		return;
  Fvector position;
  xform.transform_tiny(position, vis.sphere.P);
  position.y += .3f * vis.sphere.R;
  vis_radius = vis.sphere.R; // LightTrack.cpp:433, read by prepare_lights
  if (dwFrameSmooth != Device.dwFrame)
  update_smooth(position, object);
}

namespace
{
std::unordered_map<const void*, bgfxCROS>& cros_registry()
{
	static std::unordered_map<const void*, bgfxCROS> registry;
	return registry;
}
}

const float* bgfxCROSForSubmit(const void* key, const Fmatrix& xform, const vis_data& vis, CObject* object)
{
	if (!key)
		return nullptr;
    bgfxCROS& cros = cros_registry()[key];
    cros.update_object(xform, vis, object);

    // Diagnostics: whether the sky hemi actually resolved or the cube is still
    // the neutral fallback decides the scene ambient, and the two are impossible
    // to tell apart on screen - a flat white cube and a real one both read as
    // "some ambient". One line per session, after the first full update.
    // lamps/track are the stage-2 counts (LightTrack.cpp:463-498): a cube that
    // carries a lamp term is the only way to see prepare_lights run at all,
    // since the fold itself leaves no other trace.
    static int s_diagLogged = 0;
    if (s_diagLogged < 4)
    {
        const float* c = cros.get_hemi_cube();
        LogInfo("[BGFX][diag] CROS cube: smooth=[%.3f %.3f %.3f %.3f %.3f %.3f] "
                "hemi_value=%.4f rays_done=%d lamps=%d track=%d raw=[%.3f %.3f %.3f %.3f %.3f %.3f]",
            c[0], c[1], c[2], c[3], c[4], c[5],
            (double)cros.get_hemi_value(), (int)cros.get_result_count(),
            (int)cros.get_light_count(), (int)cros.get_track_count(),
            (double)cros.get_raw_cube()[0], (double)cros.get_raw_cube()[1],
            (double)cros.get_raw_cube()[2], (double)cros.get_raw_cube()[3],
            (double)cros.get_raw_cube()[4], (double)cros.get_raw_cube()[5]);
        ++s_diagLogged;
    }

    // One line, the first frame that actually folds a lamp into the cube: the
    // stage-2 term has no other visible trace, and a selection that silently
    // never passes (empty registry, every lamp out of range) would read on
    // screen exactly like the sky-only cube of stage 1.
    static int s_lampLogged = 0;
    if (s_lampLogged < 3 && cros.get_light_count() > 0)
    {
        s_lampLogged++;
        const float* r = cros.get_raw_cube();
        LogInfo("[BGFX][diag] CROS lamps: selected=%d track=%d hemi_value=%.4f raw=[%.3f %.3f %.3f %.3f %.3f %.3f]",
            (int)cros.get_light_count(), (int)cros.get_track_count(),
            (double)cros.get_hemi_value(),
            (double)r[0], (double)r[1], (double)r[2], (double)r[3], (double)r[4], (double)r[5]);
    }

    return cros.get_hemi_cube();
}

void bgfxCROSErase(const void* key)
{
	if (!key)
		return;
	cros_registry().erase(key);
}
