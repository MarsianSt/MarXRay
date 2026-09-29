#pragma once

#include "../../../xrCDB/xr_collide_defs.h"

#include <vector>

// BgfxCROS: honest port of the reference model hemi-cube
// (SourcesAXR/Layers/xrRender/LightTrack.h/.cpp, class CROS_impl) into the
// xrRenderBGFX layer, which does not link the xrRender module
// (bgfxHDR.cpp:249,:664), so the original class cannot be reused.
//
// What this reproduces 1:1 for get_hemi_cube():
//   LightTrack.h:61-62    hemi_cube[6] + hemi_cube_smooth[6] state
//   LightTrack.h:99-102   get_hemi_cube() returns hemi_cube_smooth,
//                         refreshed when Device.dwFrame changes
//   LightTrack.cpp:162-178 accum_hemi(): per-axis sign split into 6 faces
//   LightTrack.cpp:108-141 hdir[26] sample table (the active table)
//   LightTrack.cpp:387-425 calc_sky_hemi_value(): ps_r2_dhemi_count samples
//                         per update through ObjectSpace.RayTest rqtStatic
//                         at 50 m, accumulated with ps_r2_dhemi_sky_scale
//   LightTrack.cpp:55-71  add(): the track/Item bookkeeping, frame_touched
//   LightTrack.cpp:427-518 prepare_lights(): the lamp selection, the
//                         visibility trace with lt_inc/lt_dec and the
//                         energy filter, the energy sort
//   LightTrack.cpp:225-268 the lamp fold: hemi_cube_light + ps_r2_dhemi_light_scale
//                         + ps_r2_dhemi_light_flow + the 1/255 floors
//   LightTrack.cpp:299-338 smart_update() tick throttling
//   LightTrack.cpp:345-368 update_smooth() time lerp with ps_r2_lt_smooth
//
// Reference tunables (xrRender/xrRender_console.cpp:318-324) are local
// constants below: the xrRender module that owns them is not linked here,
// so live console values are unreachable; the defaults are used.
//
// STAGE 2 (this file): the cube is the reference's sky term plus the
// reference's lamp term. Deliberately NOT ported:
//   - calc_sun_value() (LightTrack.cpp:370-385): writes only the sun_value
//     scalar, never the cube; needs RImplementation.Lights: skipped.
//   - env/approximate (LightTrack.cpp:217-224): feeds the scalars
//     (approximate/luminocity), not the cube: skipped.
//   - prepare_lights()'s IRenderable gates (LightTrack.cpp:435-436, MODE &
//     TRACE_LIGHTS, renderable_ShadowGenerate/Receive): this layer's submit
//     path carries no IRenderable and no per-object mode, and its ROS is the
//     unconditional bgfxObjectSpecific (bgfxRenderInterface.h:145-157) whose
//     mode is the reference CROS_impl default TRACE_ALL (LightTrack.cpp:49),
//     so the reference takes its tracing branch for every model here too.
// The lamp set is the reference's own static one: prepare_lights() refills
// RImplementation.lstSpatial through g_SpatialSpace->q_box with
// STYPE_LIGHTSOURCEHEMI (LightTrack.cpp:442) and reads position, range,
// colour, attenuation0/1/2, falloff and flags.bStatic off the real light.
// The one substitution the missing data forces - what the visibility ray
// ignores - is documented at the function that needs it in the .cpp.
// Instances are per submitted object (the reference keeps one CROS_impl per
// ROS); the registry below replaces the ROS storage this layer may not touch
// (bgfxRenderInterface.h:151,:255, held by distort-build).

enum BgfxCROSFace
{
    BGFX_CROS_POS_X = 0, // CROS_impl::CUBE_FACE_POS_X (LightTrack.h:18)
    BGFX_CROS_POS_Y = 1, // CROS_impl::CUBE_FACE_POS_Y (LightTrack.h:19)
    BGFX_CROS_POS_Z = 2, // CROS_impl::CUBE_FACE_POS_Z (LightTrack.h:20)
    BGFX_CROS_NEG_X = 3, // CROS_impl::CUBE_FACE_NEG_X (LightTrack.h:21)
    BGFX_CROS_NEG_Y = 4, // CROS_impl::CUBE_FACE_NEG_Y (LightTrack.h:22)
    BGFX_CROS_NEG_Z = 5, // CROS_impl::CUBE_FACE_NEG_Z (LightTrack.h:23)
    BGFX_CROS_NUM_FACES = 6
};

class CObject;
class light;

class bgfxCROS
{
public:
    // Reference CROS_impl::Item (LightTrack.h:27-33) and CROS_impl::Light
    // (LightTrack.h:34-38), member for member. `source` is the REAL R4 light
    // (port/light.h): the reference reaches its lights through
    // ISpatial/dcast_Light (LightTrack.cpp:448), and so does this port.
    struct Item
    {
        u32 frame_touched; // LightTrack.h:28
        light* source; // LightTrack.h:29
        collide::ray_cache cache; // LightTrack.h:30
        float test; // LightTrack.h:31, range (-1 no .. 1 yes)
        float energy; // LightTrack.h:32
    };
    struct Light
    {
        light* source; // LightTrack.h:35
        float energy; // LightTrack.h:36
        Fcolor color; // LightTrack.h:37
    };

public:
    bgfxCROS();

    // Reference CROS_impl::update_smooth(O) (r2.h:196 / r4.h:263): refresh the
    // smoothed cube when the frame changed. xform/vis replace
    // O->renderable.xform + O->renderable.visual->getVisData()
    // (LightTrack.cpp:196-198).
    void update_object(const Fmatrix& xform, const vis_data& vis, CObject* object);

    // Reference CROS_impl::get_hemi_cube() (LightTrack.h:99-102).
    const float* get_hemi_cube() const { return hemi_cube_smooth; }
    const float* get_raw_cube() const { return hemi_cube; }
    float get_hemi_value() const { return hemi_value; }
    s32 get_result_count() const { return result_count; }
    s32 get_light_count() const { return (s32)lights.size(); }
    s32 get_track_count() const { return (s32)track.size(); }

private:
    static void accum_hemi(float* cube, const Fvector& dir, float scale);
    void add(light* source); // LightTrack.cpp:55-71
    void prepare_lights(const Fvector& position, CObject* object, float radius); // LightTrack.cpp:427-518
    void accum_lamp_hemi(const Fvector& position); // LightTrack.cpp:225-268
    void calc_sky_hemi_value(const Fvector& position);
    void update(const Fvector& position, CObject* object);
    void update_smooth(const Fvector& position, CObject* object);
    void smart_update(const Fvector& position, CObject* object);


private:
    u32 dwFrame;
    u32 dwFrameSmooth;

    std::vector<Item> track; // LightTrack.h:46
    std::vector<Light> lights; // LightTrack.h:47

    bool result[26]; // lt_hemisamples (LightTrack.h:11)
    collide::ray_cache cache[26]; // LightTrack.h:50
    s32 result_count; // LightTrack.h:52
    u32 result_iterator; // LightTrack.h:53

    s32 ticks_to_update; // LightTrack.h:73
    s32 sky_rays_uptodate; // LightTrack.h:74
    Fvector last_position; // LightTrack.h:72
    // The reference's prepare_lights re-reads the tracked object's own
    // vis_data (LightTrack.cpp:432-433, vis.sphere.R) instead of taking it as
    // an argument; the port's update() chain does not carry the visual, so the
    // same value is handed down once from update_object().
    float vis_radius;

    float hemi_cube[BGFX_CROS_NUM_FACES]; // LightTrack.h:61
    float hemi_cube_smooth[BGFX_CROS_NUM_FACES]; // LightTrack.h:62
    float hemi_value; // LightTrack.h:64
};

// Per-object registry (replaces the per-ROS storage). Keyed by the submitted
// root visual; erase on bgfxModelDelete. Returns the smoothed cube.
const float* bgfxCROSForSubmit(const void* key, const Fmatrix& xform, const vis_data& vis, CObject* object);
void bgfxCROSErase(const void* key);
