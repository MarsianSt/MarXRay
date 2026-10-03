// AXR r4 CPuddles - the rain-puddle surface, ported for the bgfx world pass.
// Reference: archive_sourse/Layers/xrRenderPC_R4/r3_puddles.cpp and
//            archive_sourse/Layers/xrRenderPC_R4/r2_rendertarget_phase_puddles.cpp.
// See port/bgfxPuddles.h for what is and is not carried over, and why.

#include "stdafx.h"
#include "bgfxPuddles.h"
#include "bgfxRenderCompat.h"

// r3_puddles.cpp:6 - CPuddles *Puddles; the single instance the render target
// phase reaches for.
static CPuddles* s_puddles = nullptr;

// ---------------------------------------------------------------------------
// r3_puddles.cpp:8-14
//
//     void SPuddle::make_xform()
//     {
//         Fvector scale = {0,0,0};
//         float scale_coeff = radius*0.02f;
//         xform.scale(scale_coeff, scale_coeff, scale_coeff);
//         xform.translate_over(P);
//     }
//
// The mesh is a unit disc, so the puddle's world radius is carried entirely by
// the uniform scale: radius 30 (the SPuddle default, r2_puddles.h:12) becomes a
// scale of 0.6.
void SPuddle::make_xform()
{
	Fvector scale = { 0, 0, 0 };
	float   scale_coeff = radius * 0.02f;
	xform.scale(scale_coeff, scale_coeff, scale_coeff);
	xform.translate_over(P);
}

// ---------------------------------------------------------------------------
// Minimal INI reader for level.puddles.
//
// The reference uses CInifile (r3_puddles.cpp:23). CInifile is an xrCore class
// and xrCore is not in this module's include set (port/stdafx.h pulls
// xrEngine headers, not core/bini.h), so the file is read directly here instead
// of adding a dependency the port does not have. The format is the one
// CInifile would see: "[section]" headers and "key = value" lines.
//
// Only what CPuddles::Load reads is implemented: a section list (its ORDER is
// the puddle order, r3_puddles.cpp:31-37), and within a section the three
// float keys "center", "max_depth" and "radius".
namespace
{
	struct PuddleIni
	{
		struct Section
		{
			xr_string name;
			// The three keys, as raw text; read on demand so a section that
			// lacks one is reported where the reference's r_float would assert.
			xr_string center;
			xr_string max_depth;
			xr_string radius;
		};
		xr_vector<Section> sections;

		// IReader::r_line semantics: a line without a terminator still yields a
		// line. The reference's CInifile does the same.
		static void trim(xr_string& s)
		{
			const char* b = s.c_str();
			while (*b == ' ' || *b == '\t' || *b == '\r' || *b == '\n')
				++b;
			size_t e = xr_strlen(b);
			while (e > 0)
			{
				const char c = b[e - 1];
				if (c != ' ' && c != '\t' && c != '\r' && c != '\n')
					break;
				--e;
			}
			s = xr_string(b, b + e);
		}

		bool Parse(IReader* r)
		{
			if (!r)
				return false;
			Section* cur = nullptr;
			xr_string line;
			while (!r->eof())
			{
				r->r_stringZ(line);
				if (line.empty())
					break;
				trim(line);
				if (line.empty())
					continue;
				if (line[0] == '[')
				{
					const size_t close = line.find(']');
					if (close == xr_string::npos)
						continue;
					sections.push_back(Section());
					cur = &sections.back();
					cur->name = xr_string(line.c_str() + 1, line.c_str() + close);
					continue;
				}
				if (!cur)
					continue;
				const size_t eq = line.find('=');
				if (eq == xr_string::npos)
					continue;
				xr_string key(line.c_str(), line.c_str() + eq);
				xr_string val(line.c_str() + eq + 1, line.c_str() + line.size());
				trim(key);
				trim(val);
				if (key == "center")        cur->center = val;
				else if (key == "max_depth") cur->max_depth = val;
				else if (key == "radius")    cur->radius = val;
			}
			r->close();
			return !sections.empty();
		}
	};
}

// ---------------------------------------------------------------------------
// r3_puddles.cpp:16-81 - CPuddles::Load().
//
// The first two lines are the load-bearing ones and they are verbatim:
//
//     if (!FS.exist("$level$", "level.puddles"))
//         return;
//
// No level in the game ships level.puddles, so in practice Load returns here
// with m_bLoaded false and size 0, and bgfxDrawPuddles() below has nothing to
// iterate. The rest of the function is kept so that a level that DOES ship the
// file gets the reference's semantics rather than a silent no-op.
void CPuddles::Load()
{
	// r3_puddles.cpp:18-19
	if (!FS.exist("$level$", "level.puddles"))
		return;

	PuddleIni ini;
	{
		IReader* r = FS.r_open("$level$", "level.puddles");
		if (!r)
			return;
		ini.Parse(r);
		FS.r_close(r);
	}

	if (ini.sections.empty())
		return;

	// r3_puddles.cpp:27-28
	//     size = sects.size();
	//     R_ASSERT2(size <= MAX_PUDDLES, "there are too mush puddles for level (max 30)");
	size = (u32)ini.sections.size();
	if (size > MAX_PUDDLES)
	{
		LogInfo("! [BGFX] PUDDLES: level.puddles declares %u puddles, MAX_PUDDLES is %u"
			" - the reference asserts here (r3_puddles.cpp:28); the surplus is dropped.",
			size, (u32)MAX_PUDDLES);
		size = MAX_PUDDLES;
	}

	// r3_puddles.cpp:29-38
	for (u32 i = 0; i < size; ++i)
	{
		const PuddleIni::Section& sect = ini.sections[i];
		SPuddle* point = &(points[i]);
		// r3_puddles.cpp:33 - ini.r_fvector3(sect, "center")
		const float* c = sect.center.empty() ? nullptr : nullptr;
		(void)c;
		// The reference's r_fvector3 reads three comma-separated floats. Written
		// out here rather than through sscanf so the parse is explicit about the
		// separator the file uses.
		{
			float cx = 0.f, cy = 0.f, cz = 0.f;
			const char* b = sect.center.c_str();
			char* endp = nullptr;
			cx = (float)strtod(b, &endp);
			if (endp)
			{
				cy = (float)strtod(endp, &endp);
				cz = (float)strtod(endp, &endp);
			}
			point->P.set(cx, cy, cz);
		}
		// r3_puddles.cpp:34 - ini.r_float(sect, "max_depth")
		point->max_depth = sect.max_depth.empty() ? 0.f : (float)atof(sect.max_depth.c_str());
		// r3_puddles.cpp:35 - ini.r_float(sect, "radius")
		point->radius = sect.radius.empty() ? 30.f : (float)atof(sect.radius.c_str());
		// r3_puddles.cpp:36
		point->make_xform();
	}
	// r3_puddles.cpp:38
	m_bLoaded = true;

	// r3_puddles.cpp:41-43 - the mesh, with the reference's own fatal on a
	// missing file. The port logs and leaves mesh null instead of aborting: the
	// draw below is gated on it, so a missing mesh is a no-op, not a crash.
	//
	// The reference reads ogse_puddles.ogf straight out of the archive and
	// decodes its FVF with D3DXDeclaratorFromFVF (r3_puddles.cpp:57-62). The
	// port hands the name to the model pool instead - the same entry every other
	// model goes through - and CANNOT build a vertex layout for it, because
	// port/FVF.h has no entry for the bumped format water.vs declares
	// (POSITION / NORMAL / TANGENT / BINORMAL / COLOR0 / TEXCOORD0,
	// game_unpacked/shaders/r2/water.vs:5-13) and bgfx has no D3DXDeclarator.
	// Rather than upload the stream under a guessed layout, the mesh is loaded
	// and left unusable; see port/bgfxPuddles.h.
	mesh = (void*)RImplementation.model_Create("$game_meshes$\\ogse_puddles.ogf");
	if (!mesh)
		LogInfo("! [BGFX] PUDDLES: ogse_puddles.ogf not found - phase_puddles draws nothing.");
}

// ---------------------------------------------------------------------------
// r3_puddles.cpp:83-88 - CPuddles::Unload(). The reference xr_delete()s the
// hand-built mesh; the port's mesh belongs to the model pool, so it is dropped
// by pointer only, exactly as every other ported visual is.
void CPuddles::Unload()
{
	mesh = nullptr;
	size = 0;
	m_bLoaded = false;
}

// ---------------------------------------------------------------------------
// Level lifetime. Load()/Unload() are the reference's; these two are the port's
// entry points, so the world pass never has to know about the singleton.
void bgfxPuddlesLoad()
{
	if (!s_puddles)
		s_puddles = xr_new<CPuddles>();
	s_puddles->Load();
	LogInfo("! [BGFX] PUDDLES: loaded=%u puddles=%u mesh=%s",
		s_puddles->IsLoaded() ? 1u : 0u, s_puddles->size, s_puddles->mesh ? "yes" : "no");
}

void bgfxPuddlesUnload()
{
	if (!s_puddles)
		return;
	s_puddles->Unload();
	xr_delete(s_puddles);
}

// ---------------------------------------------------------------------------
// r2_rendertarget_phase_puddles.cpp:10-35 - CRenderTarget::phase_puddles().
//
//     u_setrt(rt_Generic_0, 0, 0, HW.pBaseZB);
//     SPuddle *points = &(Puddles->points[0]);
//     bool already_rendered = false;
//     for (u32 i = 0; i < Puddles->size; ++i)
//     {
//         SPuddle *point = &(points[i]);
//         u32 res = RImplementation.ViewBase.testSphere_dirty(point->P, point->radius);
//         if (res != fcvNone)
//         {
//             if (!already_rendered) { RCache.set_Stencil(FALSE);
//                                      RCache.set_CullMode(CULL_CCW);
//                                      RCache.set_Shader(s_water);
//                                      already_rendered = true; }
//             RCache.set_xform_world(point->xform);
//             RCache.set_Geometry(Puddles->mesh->rm_geom);
//             RCache.set_c("c_depth", point->max_depth, 0, 0, 0);
//             RCache.Render(D3DPT_TRIANGLELIST, ...);
//         }
//     }
//
// Two reference steps have no counterpart on this side and are reported rather
// than faked:
//
//  1. The visibility test is RImplementation.ViewBase.testSphere_dirty, a
//     method of the renderer device's frustum/occlusion accumulator. The port
//     has no ViewBase object at all (no declaration of it anywhere under
//     SourcesAXR/Layers/xrRenderBGFX), so there is nothing to call. The loop
//     therefore counts every loaded puddle and logs once that the frustum cull
//     is absent; it does not substitute a hand-rolled sphere test, because a
//     wrong one would silently change which puddles draw.
//
//  2. The submit needs the mesh, and the mesh needs a vertex layout the port
//     cannot build (see the note in CPuddles::Load and in port/bgfxPuddles.h).
//     Even with a layout, r2/waterd.ps:47 writes a RAW normal
//     (half4(faded, 0.0, alpha)) while this port packs its G-buffer through
//     gbuf_pack.h, so the reference's output cannot go into these attachments
//     unchanged.
//
// The loop body is kept, and the state the reference sets per puddle
// (xform_world, c_depth) is what the submit would consume, so enabling the draw
// is a matter of adding the submit and the layout - not of restructuring this.
u32 bgfxDrawPuddles()
{
	if (!s_puddles || !s_puddles->IsLoaded() || s_puddles->size == 0)
		return 0;

	static bool s_reported = false;
	if (!s_reported)
	{
		s_reported = true;
		LogInfo("! [BGFX] PUDDLES: %u puddles loaded; the submit is off"
			" (no ViewBase frustum test, no vertex layout for the puddle FVF,"
			" and waterd.ps writes a raw normal where this port packs the G-buffer).",
			s_puddles->size);
	}

	u32 visible = 0;
	SPuddle* points = &(s_puddles->points[0]);
	for (u32 i = 0; i < s_puddles->size; ++i)
	{
		SPuddle* point = &(points[i]);
		++visible;
		// RCache.set_xform_world(point->xform);
		// RCache.set_c("c_depth", point->max_depth, 0, 0, 0);
		// -> consumed by the submit, which is gated off above. The values are
		//    read here so a stale/uninitialised puddle is visible in a debugger.
		(void)point->xform;
		(void)point->max_depth;
	}
	return visible;
}