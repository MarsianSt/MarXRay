#pragma once

// Define module name for async logger
#define LOG_MODULE "BGFX"

#ifndef ENGINE_API
#define ENGINE_API __declspec(dllimport)
#endif
#ifndef ECORE_API
#define ECORE_API
#endif
#ifndef DLL_API
#define DLL_API
#endif

// Include engine headers (C++17)
#include "../../xrCore/xrCore.h"

#include "..\..\Include\xrRender\RenderFactory.h"
#include "..\..\Include\xrRender\RenderDeviceRender.h"
#include "..\..\Include\xrRender\FontRender.h"
#include "..\..\Include\xrRender\UIShader.h"
#include "..\..\Include\xrRender\ConsoleRender.h"
#include "..\..\Include\xrRender\DebugRender.h"
#include "..\..\Include\xrRender\EnvironmentRender.h"
#include "..\..\Include\xrRender\particles_systems_library_interface.hpp"
#include "..\..\Include\xrRender\LensFlareRender.h"
#include "..\..\Include\xrRender\RainRender.h"
#include "..\..\Include\xrRender\ThunderboltRender.h"
#include "..\..\Include\xrRender\ThunderboltDescRender.h"
#include "..\..\Include\xrRender\StatGraphRender.h"
#include "..\..\Include\xrRender\StatsRender.h"
#include "..\..\Include\xrRender\WallMarkArray.h"
#include "..\..\Include\xrRender\UISequenceVideoItem.h"
#include "..\..\Include\xrRender\ObjectSpaceRender.h"

#include "../../Include/xrAPI/xrAPI.h"

// Engine-wide declaration blocks (the reference gets these from the engine
// PCH; renderer TUs that pull ported headers need them too — e.g. Render.h
// -> Environment.h needs ref_sound). Same set as port/stdafx.h, paths
// adjusted (this file lives one level higher).
#include "../../xrEngine/EngineAPI.h"   // DLL_Pure
#include "../../xrcdb/xrXRC.h"          // CDB::MODEL used by xrSound/sound.h
#include "../../xrSound/sound.h"        // ref_sound / ref_sound_data_ptr
#include "../../xrEngine/EventAPI.h"    // IEventReceiver
#include "../../xrParticles/psystem.h"  // PAPI::Particle + particle callbacks
#include "../../xrEngine/defines.h"      // ShadowOfChernobylMode, ClearSkyMode

// D3D-compat layer for all TUs (the port has no d3d9.h/d3d11.h; the reference
// gets these from the engine PCH). xrD3DDefs.h pulls bgfxVisualTypes.h itself
// plus the texture-object aliases (ID3DTexture2D etc.) that ported shader
// headers (Shader.h -> sh_texture.h/sh_rt.h, sh_atomic.h, tss_def.h) need.
// Last so every TU sees them regardless of its own include order.
#include "port/xrD3DDefs.h"
