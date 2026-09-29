#pragma once

// Bridge so that ported xrRender files (which do `#include "stdafx.h"`)
// pull in the BGFX project's existing stdafx + our D3D-compat layer.

// In the original engine these come from xrEngine/stdafx.h; here we mimic the
// renderer-DLL build: imports from the engine exe (AdvancedXRay.exe).
#ifndef ENGINE_API
#define ENGINE_API __declspec(dllimport)
#endif
#ifndef ECORE_API
#define ECORE_API
#endif
#ifndef DLL_API
#define DLL_API
#endif

// _RELEASE normally comes from xrEngine/defines.h
#ifndef _RELEASE
#define _RELEASE(x) { if(x) { (x)->Release(); (x)=NULL; } }
#endif

// RENDER path macros (normally defined by the renderer's stdafx; see
// archive_renders_R1_R2/xrRenderPC_*/stdafx.h). We run the modern R4 path.
#ifndef R_R1
#define R_R1 1
#define R_R2 2
#define R_R3 3
#define R_R4 4
#define RENDER R_R4
#endif

#include "../stdafx.h"

// Engine-wide declaration blocks pulled by IGame_Persistent.h/Environment.h
// (DLL_Pure, ref_sound, IEventReceiver). These are dependencies that the
// original code gets from xrEngine/stdafx.h without needing <d3d9.h>.
#include "../../../xrEngine/EngineAPI.h"   // DLL_Pure
#include "../../../xrcdb/xrXRC.h"          // CDB::MODEL used by xrSound/sound.h
#include "../../../xrSound/sound.h"        // ref_sound / ref_sound_data_ptr
#include "../../../xrEngine/EventAPI.h"    // IEventReceiver
#include "../../../xrParticles/psystem.h"  // PAPI::Particle + particle callbacks
#include "../../../xrEngine/defines.h"      // ShadowOfChernobylMode (x_ray.cpp), ClearSkyMode

#include "xrD3DDefs.h"
#include "R_Backend.h"
#include "FVF.h"

// IRender_Light / IRender_Sector / ViewPort / ref_light (xrEngine/Render.h)
// for the ported light database (port/light.h, port/Light_DB.h).
#include "../../../xrEngine/Render.h"

// R2FLAG_* and ps_r2_* / ps_r__* console variables (ECORE_API externs) used
// by port/light.cpp, Light_DB.cpp, light_smapvis.cpp, light_GI.cpp.
// Definitions live in bgfxRenderCompat.cpp (the xrRender module is not built).
#include "../../../Layers/xrRender/xrRender_console.h"

// RDEVICE normally comes from xrEngine/device.h (pulls in the real
// CRenderDevice declaration). Must come AFTER ../stdafx.h so that _BCL
// (from xrCore.h) is already defined when pure.h is processed.
#include "../../../xrEngine/device.h"

// Engine globals the ported light code reads (the reference gets them from
// the engine PCH): g_pGamePersistent, g_pGameLevel.
#include "../../../xrEngine/IGame_Persistent.h"
#include "../../../xrEngine/IGame_Level.h"

// ID3D* placeholder classes for the ported shader headers below
// (sh_atomic.h, tss_def.h). New light TUs include only this stdafx first.
#include "bgfxVisualTypes.h"

// Breaks the light.h<->Light_Package.h include cycle: Light_Package.h:3 pulls
// light.h before `class light_Package` is declared, and light.h:7 pulls the
// package back (one file on case-insensitive filesystems), so no include
// order can satisfy both — light.h:169 needs the name declared. A forward
// declaration is behavior-neutral and keeps the ported files byte-identical.
class light_Package;

// Real R4 light database. ORDER IS LOAD-BEARING, do not reorder or split:
// with the forward declaration above, Light_Package.h first lets the nested
// include skip via #pragma once, so class light is declared before the
// package body uses it. Past this point all direct includes of these headers
// are no-ops via their guards.
#include "Light_Package.h"
#include "light.h"
#include "Light_DB.h"