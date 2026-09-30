#include "stdafx.h"
#pragma hdrstop

#include "bgfxDetails.h"
#include "DetailFormat.h"
#include "../bgfx_capi.h"
#include "../bgfxShaderCompiler.h"
#include "../bgfxUIShader.h"
#include "../bgfxUIProgram.h"
#include "bgfxHDR.h"

#include "../../../xrEngine/IGame_Level.h"
#include "../../../xrEngine/IGame_Persistent.h"
#include "../../../xrEngine/device.h"
#include "../../../xrEngine/environment.h"
#include "../../../xrEngine/defines.h"
#include "../../../xrEngine/gamemtllib.h"

#include <unordered_map>
#include <vector>
#include <algorithm>
#include <climits>
#include <cmath>

extern ENGINE_API Fvector4 ps_ssfx_grass_interactive;
extern ENGINE_API Fvector4 ps_ssfx_int_grass_params_1;
extern ENGINE_API int ps_ssfx_terrain_grass_align;
extern ENGINE_API float ps_ssfx_terrain_grass_slope;

namespace
{
	const u32	kMaxVertsPerSubmit	= 60000;
	const u32	kMaxIndicesPerSubmit	= 65532;
	// DetailManager_VS.cpp:52-53
	//   hw_BatchSize = (u32(HW.Caps.geometry.dwRegisters) - c_hdr) / c_size;  // c_hdr=10, c_size=4
	//   clamp(hw_BatchSize, 0, 64);
	// 256 vertex constant registers (D3D9/D3D10) give 61, and that is exactly the
	// size the reference shaders declare for the two per-batch stores,
	// deffer_grass.vs:8  exdata[61] and :14 array[61*4]. The reference also
	// flushes every hw_BatchSize blades (DetailManager_VS.cpp:297), so a submit
	// carries at most that many.
	const int	kMaxBatchInstances	= 61;
	const int	kMaxBenders		= 16;
	const int	kMaxObjects		= 16;
	const int	kMaxDecompressPerFrame	= 24;

	struct DetailVertexIn
	{
		Fvector	P;
		float	u, v;
	};

	struct DetailModel
	{
		flags32		flags;
		float		fMinScale;
		float		fMaxScale;
		u32		number_vertices;
		u32		number_indices;
		DetailVertexIn*	vertices;
		u16*		indices;
		Fbox		bv_bb;
		Fsphere		bv_sphere;
		xr_string	texture;

		DetailModel() : fMinScale(1.f), fMaxScale(1.f),
			number_vertices(0), number_indices(0), vertices(nullptr), indices(nullptr)
		{
			flags.zero();
			bv_bb.invalidate();
			bv_sphere.P.set(0, 0, 0);
			bv_sphere.R = 0.f;
		}
		~DetailModel()
		{
			if (vertices) xr_free(vertices);
			if (indices) xr_free(indices);
		}
	};

	struct SlotItem
	{
		Fmatrix	M;
		float	scale;
		float	c_hemi;
		float	c_sun;
		// Terrain normal of the blade, world space. deffer_grass.vs:97
		// float3 N = mul((float3x3)m_WV, data.xyz) with
		// data = exdata[i/4] = (Instance.normal.xyz, Instance.alpha)
		// (deffer_grass.vs:8, :24, :34), the CPU dumping it at
		// dx10DetailManager_VS.cpp:264
		//   c_ExData[dwBatch].set(Instance.normal.x, ..., Instance.alpha)
		// and DetailManager_Decompress.cpp:227, :242
		//   terrain_normal.mknormal(Tv[0], Tv[1], Tv[2]); Item.normal = terrain_normal
		Fvector	normal;
	};

	struct Decompressed
	{
		bool			empty;
		Fvector			center;
		float			radius;
		u8			partId[4];
		xr_vector<SlotItem>	items[4];

		Decompressed() : empty(true), radius(0.f)
		{
			center.set(0, 0, 0);
			partId[0] = partId[1] = partId[2] = partId[3] = DetailSlot::ID_Empty;
		}
	};

	// ---- state ----
	IReader*			s_fs		= nullptr;
	bool				s_loaded	= false;
	DetailHeader			s_header;
	xr_vector<DetailModel*>		s_objects;
	xr_vector<DetailSlot>		s_slots;
	int				s_dither[16][16];
	std::unordered_map<u64, Decompressed>	s_cache;
	xr_vector<u64>			s_pending;
	int				s_camSX		= INT_MIN;
	int				s_camSZ		= INT_MIN;
	u32				s_dmSize	= 0;
	float				s_dmFade	= 0.f;

	float				s_density	= 0.6f;
	float				s_detailScale	= 1.f;
	int				s_radius	= 49;

	// ---- bgfx program/uniforms ----
	bgfx_program_handle_t		s_prog		= BGFX_INVALID_HANDLE;
	bgfx_uniform_handle_t		s_sampler	= BGFX_INVALID_HANDLE;
	bgfx_uniform_handle_t		s_alphaCtrl	= BGFX_INVALID_HANDLE;
	bgfx_uniform_handle_t		s_array		= BGFX_INVALID_HANDLE;
	bgfx_uniform_handle_t		s_exdata		= BGFX_INVALID_HANDLE;
	bgfx_uniform_handle_t		s_grassParams	= BGFX_INVALID_HANDLE;
	// deffer_grass.vs:10-12 consts/wave/dir2D, DetailManager_VS.cpp:205-220.
	bgfx_uniform_handle_t		s_consts	= BGFX_INVALID_HANDLE;
	bgfx_uniform_handle_t		s_wave		= BGFX_INVALID_HANDLE;
	bgfx_uniform_handle_t		s_wind		= BGFX_INVALID_HANDLE;
	bgfx_uniform_handle_t		s_grassInt	= BGFX_INVALID_HANDLE;
	bgfx_uniform_handle_t		s_grassAlign	= BGFX_INVALID_HANDLE;
	bgfx_uniform_handle_t		s_bendersPos	= BGFX_INVALID_HANDLE;
	bgfx_uniform_handle_t		s_bendersSetup	= BGFX_INVALID_HANDLE;
	bgfx_uniform_handle_t		s_fogParams	= BGFX_INVALID_HANDLE;
	bgfx_uniform_handle_t		s_fogColor	= BGFX_INVALID_HANDLE;
	bgfx_vertex_layout_t		s_layoutDesc	= {};
	bgfx_vertex_layout_handle_t	s_layout	= BGFX_INVALID_HANDLE;
	bool				s_layoutReady	= false;

	struct TexEntry { xr_string name; bgfx_texture_handle_t handle; };
	xr_vector<TexEntry>		s_textures;

	// =========================================================================
	// decompression (mirror of DetailManager{,_Decompress}.cpp)
	// =========================================================================
	void bwdithermap(int levels, int magic[16][16])
	{
		static int magic4x4[4][4] =
		{
			{  0, 14,  3, 13 },
			{ 11,  5,  8,  6 },
			{ 12,  2, 15,  1 },
			{  7,  9,  4, 10 }
		};
		float N = 255.0f / (levels - 1);
		float magicfact = (N - 1) / 16;
		for (int i = 0; i < 4; i++)
			for (int j = 0; j < 4; j++)
				for (int k = 0; k < 4; k++)
					for (int l = 0; l < 4; l++)
						magic[4 * k + i][4 * l + j] =
						(int)(0.5 + magic4x4[i][j] * magicfact +
							(magic4x4[k][l] / 16.) * magicfact);
	}

	float Interpolate(float* base, u32 x, u32 y, u32 size)
	{
		float f = float(size);
		float fx = float(x) / f; float ifx = 1.f - fx;
		float fy = float(y) / f; float ify = 1.f - fy;
		float c01 = base[0] * ifx + base[1] * fx;
		float c23 = base[2] * ifx + base[3] * fx;
		float c02 = base[0] * ify + base[2] * fy;
		float c13 = base[1] * ify + base[3] * fy;
		float cx = ify * c01 + fy * c23;
		float cy = ifx * c02 + fx * c13;
		return (cx + cy) / 2;
	}

	bool InterpolateAndDither(float* alpha255, u32 x, u32 y, u32 sx, u32 sy, u32 size, int dither[16][16])
	{
		if (size == 0)
			return false;
		clamp(x, (u32)0, size - 1);
		clamp(y, (u32)0, size - 1);
		int c = iFloor(Interpolate(alpha255, x, y, size) + .5f);
		clamp(c, 0, 255);
		u32 row = (y + sy) % 16;
		u32 col = (x + sx) % 16;
		return c > dither[col][row];
	}

	DetailSlot& QueryDB(int sx, int sz)
	{
		static DetailSlot s_empty;
		int db_x = sx + s_header.offs_x;
		int db_z = sz + s_header.offs_z;
		if ((db_x >= 0) && (db_x < int(s_header.size_x)) &&
		    (db_z >= 0) && (db_z < int(s_header.size_z)))
		{
			u32 linear_id = u32(db_z) * s_header.size_x + u32(db_x);
			if (linear_id < s_slots.size())
				return s_slots[linear_id];
		}
		s_empty.w_id(0, DetailSlot::ID_Empty);
		s_empty.w_id(1, DetailSlot::ID_Empty);
		s_empty.w_id(2, DetailSlot::ID_Empty);
		s_empty.w_id(3, DetailSlot::ID_Empty);
		return s_empty;
	}

	bool RaycastGround(const Fvector& from, float bottomY, float& outY, Fvector& outN)
	{
		if (!g_pGameLevel)
			return false;
		Fvector dir;
		dir.set(0.f, -1.f, 0.f);
		float range = from.y - bottomY;
		if (range <= 0.f)
			return false;
		collide::rq_result RQ;
		if (!g_pGameLevel->ObjectSpace.RayPick(from, dir, range, collide::rqtStatic, RQ, nullptr))
			return false;

		outY = from.y - RQ.range;
		if (RQ.O)
			outN.set(0.f, 1.f, 0.f);
		else
		{
			CDB::TRI* T = g_pGameLevel->ObjectSpace.GetStaticTris() + RQ.element;
			Fvector* verts = g_pGameLevel->ObjectSpace.GetStaticVerts();
			outN.mknormal(verts[T->verts[0]], verts[T->verts[1]], verts[T->verts[2]]);
		}
		return true;
	}

	void DecompressSlot(int sx, int sz, Decompressed& D)
	{
		D.empty = true;
		DetailSlot& DS = QueryDB(sx, sz);
		if ((DS.id0 == DetailSlot::ID_Empty) && (DS.id1 == DetailSlot::ID_Empty) &&
		    (DS.id2 == DetailSlot::ID_Empty) && (DS.id3 == DetailSlot::ID_Empty))
			return;

		Fbox box;
		box.min.set(sx * DETAIL_SLOT_SIZE, DS.r_ybase(), sz * DETAIL_SLOT_SIZE);
		box.max.set(box.min.x + DETAIL_SLOT_SIZE, DS.r_ybase() + DS.r_yheight(), box.min.z + DETAIL_SLOT_SIZE);
		box.grow(EPS_L);
		box.getsphere(D.center, D.radius);

		float alpha255[4][4];
		for (int i = 0; i < 4; i++)
		{
			alpha255[i][0] = 255.f * float(DS.palette[i].a0) / 15.f;
			alpha255[i][1] = 255.f * float(DS.palette[i].a1) / 15.f;
			alpha255[i][2] = 255.f * float(DS.palette[i].a2) / 15.f;
			alpha255[i][3] = 255.f * float(DS.palette[i].a3) / 15.f;
		}

		float density = s_density;
		float jitter = density / 1.7f;
		u32 d_size = iCeil(DETAIL_SLOT_SIZE / density);
		if (d_size == 0)
			d_size = 1;
		svector<int, 4> selected;

		u32 p_rnd = u32(sx * sz);
		CRandom r_selection(0x12071980 ^ p_rnd);
		CRandom r_jitter(0x12071980 ^ p_rnd);
		CRandom r_yaw(0x12071980 ^ p_rnd);
		CRandom r_scale(0x12071980 ^ p_rnd);

		for (u32 z = 0; z <= d_size; z++)
		{
			for (u32 x = 0; x <= d_size; x++)
			{
				u32 shift_x = r_jitter.randI(16);
				u32 shift_z = r_jitter.randI(16);
				selected.clear();

				if ((DS.id0 != DetailSlot::ID_Empty) && InterpolateAndDither(alpha255[0], x, z, shift_x, shift_z, d_size, s_dither)) selected.push_back(0);
				if ((DS.id1 != DetailSlot::ID_Empty) && InterpolateAndDither(alpha255[1], x, z, shift_x, shift_z, d_size, s_dither)) selected.push_back(1);
				if ((DS.id2 != DetailSlot::ID_Empty) && InterpolateAndDither(alpha255[2], x, z, shift_x, shift_z, d_size, s_dither)) selected.push_back(2);
				if ((DS.id3 != DetailSlot::ID_Empty) && InterpolateAndDither(alpha255[3], x, z, shift_x, shift_z, d_size, s_dither)) selected.push_back(3);
				if (selected.empty())
					continue;

				u32 index = (selected.size() == 1) ? u32(selected[0]) : u32(selected[r_selection.randI(selected.size())]);
				u8 objId = DS.r_id(index);
				if (objId >= s_objects.size())
					continue;
				DetailModel& dobj = *s_objects[objId];

				float rx = (float(x) / float(d_size)) * DETAIL_SLOT_SIZE + box.min.x;
				float rz = (float(z) / float(d_size)) * DETAIL_SLOT_SIZE + box.min.z;

				Fvector itemP;
				itemP.set(rx + r_jitter.randFs(jitter), box.max.y, rz + r_jitter.randFs(jitter));

				Fvector normal;
				normal.set(0.f, 1.f, 0.f);
				float y = box.min.y - 5.f;
				float hitY;
				Fvector hitN;
				if (RaycastGround(itemP, box.min.y - 5.f, hitY, hitN))
				{
					y = hitY;
					normal = hitN;
				}

				Fvector down;
				down.set(0.f, -1.f, 0.f);
				float dotp = normal.dotproduct(down);
				if (dotp > -(1.0f - ::Random.randF(ps_ssfx_terrain_grass_slope * 0.8f, ps_ssfx_terrain_grass_slope)))
					continue;
				if (y < box.min.y)
					continue;

				itemP.y = y;

				SlotItem it;
				it.scale = r_scale.randF(dobj.fMinScale * 0.5f, dobj.fMaxScale * 0.9f);
				it.scale *= s_detailScale;
				it.M.rotateY(r_yaw.randF(0.f, PI_MUL_2));

				if (ps_ssfx_terrain_grass_align > 0)
				{
					Fmatrix curr = it.M;
					it.M.j.set(normal);
					Fvector::generate_orthonormal_basis(it.M.j, it.M.i, it.M.k);
					it.M.mulB_43(curr);
				}
				it.M.translate_over(itemP);
				it.c_hemi = DS.r_qclr(DS.c_hemi, 15);
				it.c_sun = DS.r_qclr(DS.c_dir, 15);
				// Item.normal = terrain_normal (DetailManager_Decompress.cpp:242)
				it.normal = normal;

				D.items[index].push_back(it);
				D.partId[index] = objId;
				D.empty = false;
			}
		}
	}

	// =========================================================================
	// cache
	// =========================================================================
	u64 SlotKey(int sx, int sz)
	{
		return (u64(u32(sx)) << 32) | u64(u32(sz));
	}

	void RebuildPending(int csx, int csz)
	{
		s_pending.clear();
		xr_vector<std::pair<float, u64> > tmp;
		int r = int(s_dmSize);
		for (int z = -r; z <= r; z++)
		{
			for (int x = -r; x <= r; x++)
			{
				u64 key = SlotKey(csx + x, csz + z);
				if (s_cache.find(key) != s_cache.end())
					continue;
				tmp.push_back(std::make_pair(float(x * x + z * z), key));
			}
		}
		std::sort(tmp.begin(), tmp.end());
		for (auto it = tmp.rbegin(); it != tmp.rend(); ++it)
			s_pending.push_back(it->second);	// nearest ends up at back()
	}

	void Update(int csx, int csz)
	{
		if (csx != s_camSX || csz != s_camSZ)
		{
			s_camSX = csx;
			s_camSZ = csz;
			RebuildPending(csx, csz);
		}

		int budget = kMaxDecompressPerFrame;
		while (budget-- > 0 && !s_pending.empty())
		{
			u64 key = s_pending.back();
			s_pending.pop_back();
			if (s_cache.find(key) != s_cache.end())
				continue;
			Decompressed& D = s_cache[key];
			DecompressSlot(int(key >> 32), int(key & 0xffffffff), D);
		}

		int limit = int(s_dmSize) + 2;
		for (auto it = s_cache.begin(); it != s_cache.end(); )
		{
			int sx = int(it->first >> 32);
			int sz = int(it->first & 0xffffffff);
			if (_abs(sx - csx) > limit || _abs(sz - csz) > limit)
				it = s_cache.erase(it);
			else
				++it;
		}
	}

	// =========================================================================
	// bgfx resources
	// =========================================================================
	bgfx_texture_handle_t TextureFor(const xr_string& name)
	{
		for (auto& e : s_textures)
			if (e.name == name)
				return e.handle;

		bgfx_texture_handle_t tex = BGFX_INVALID_HANDLE;
		unsigned int w = 0, h = 0;
		if (bgfxLoadWorldTexture(name.c_str(), tex, w, h) && bgfxIsValid(tex))
			LogInfo("[BGFX] Details tex '%s' %ux%u", name.c_str(), w, h);
		else
		{
			LogInfo("[BGFX] Details tex MISS '%s'", name.c_str());
			tex = BGFX_INVALID_HANDLE;
		}

		TexEntry e;
		e.name = name;
		e.handle = tex;
		s_textures.push_back(e);
		return tex;
	}

	bool EnsureProgram()
	{
		if (bgfxIsValid(s_prog))
			return true;

		if (!s_layoutReady)
		{
			bgfx_vertex_layout_begin(&s_layoutDesc, bgfx_get_renderer_type());
			bgfx_vertex_layout_add(&s_layoutDesc, BGFX_ATTRIB_POSITION, 3, BGFX_ATTRIB_TYPE_FLOAT, false, false);
			bgfx_vertex_layout_add(&s_layoutDesc, BGFX_ATTRIB_TEXCOORD0, 2, BGFX_ATTRIB_TYPE_FLOAT, false, false);
			// (frac, mid) of the reference v_detail.misc.zw
			// (common_iostructs.h:273  int4 misc : TEXCOORD0; // (u(Q),v(Q),frac,matrix-id)).
			// frac is the per-vertex fraction of the model bbox height
			// (DetailManager_VS.cpp:105  pV->t = QC(vP.y/(D.bv_bb.max.y-D.bv_bb.min.y))),
			// mid is the float4 index of the blade in the per-batch stores
			// (DetailManager_VS.cpp:96,106  mid = batch*c_size; pV->mid = short(mid)).
			bgfx_vertex_layout_add(&s_layoutDesc, BGFX_ATTRIB_TEXCOORD1, 2, BGFX_ATTRIB_TYPE_FLOAT, false, false);
			bgfx_vertex_layout_end(&s_layoutDesc);
			s_layout = bgfx_create_vertex_layout(&s_layoutDesc);
			s_layoutReady = true;
		}

		std::vector<u8> vsBlob, psBlob;
		if (!bgfxShaderCompileFile("deffer_grass_vs.sc", 'v', vsBlob) ||
		    !bgfxShaderCompileFile("deffer_grass_ps.sc", 'f', psBlob))
		{
			LogError("[BGFX] Grass program build failed");
			return false;
		}
		if (vsBlob.empty() || psBlob.empty())
			return false;

		bgfx_shader_handle_t vsh = bgfx_create_shader(bgfx_copy(vsBlob.data(), (u32)vsBlob.size()));
		bgfx_shader_handle_t fsh = bgfx_create_shader(bgfx_copy(psBlob.data(), (u32)psBlob.size()));
		if (!bgfxIsValid(vsh) || !bgfxIsValid(fsh))
			return false;

		s_prog = bgfx_create_program(vsh, fsh, true);
		if (!bgfxIsValid(s_prog))
		{
			LogError("[BGFX] Grass program build failed");
			return false;
		}

		s_sampler      = bgfx_create_uniform("u_texture", BGFX_UNIFORM_TYPE_SAMPLER, 1);
		s_alphaCtrl    = bgfx_create_uniform("u_grassAlpha", BGFX_UNIFORM_TYPE_VEC4, 1);
		// deffer_grass.vs:14  float4 array[61*4];  and :8  float4 exdata[61];
		// filled per batch by DetailManager_VS.cpp:278-294 (3x4 scaled matrix +
		// colour row) and dx10DetailManager_VS.cpp:264 (terrain normal + alpha).
		s_array        = bgfx_create_uniform("c_array", BGFX_UNIFORM_TYPE_VEC4, kMaxBatchInstances * 4);
		s_exdata       = bgfx_create_uniform("c_exdata", BGFX_UNIFORM_TYPE_VEC4, kMaxBatchInstances);
		s_grassParams  = bgfx_create_uniform("u_grassParams", BGFX_UNIFORM_TYPE_VEC4, 1);
		s_consts       = bgfx_create_uniform("consts", BGFX_UNIFORM_TYPE_VEC4, 1);
		s_wave         = bgfx_create_uniform("wave", BGFX_UNIFORM_TYPE_VEC4, 1);
		s_wind         = bgfx_create_uniform("dir2D", BGFX_UNIFORM_TYPE_VEC4, 1);
		s_grassInt     = bgfx_create_uniform("u_grassInt", BGFX_UNIFORM_TYPE_VEC4, 1);
		s_grassAlign   = bgfx_create_uniform("u_grassAlign", BGFX_UNIFORM_TYPE_VEC4, 1);
		s_bendersPos   = bgfx_create_uniform("benders_pos", BGFX_UNIFORM_TYPE_VEC4, kMaxBenders * 2);
		s_bendersSetup = bgfx_create_uniform("benders_setup", BGFX_UNIFORM_TYPE_VEC4, 1);
		s_fogParams    = bgfx_create_uniform("u_fogParams", BGFX_UNIFORM_TYPE_VEC4, 1);
		s_fogColor     = bgfx_create_uniform("u_fogColor", BGFX_UNIFORM_TYPE_VEC4, 1);
		LogInfo("[BGFX] Grass program created: %u", s_prog.idx);
		return true;
	}

	// Vanilla X-Ray distance fog, mirroring bgfxRenderCompat's world fog.
	void SetFogUniforms()
	{
		float params[4] = { 0.f, 0.f, 0.f, 0.f };
		float fogColor[4] = { 0.f, 0.f, 0.f, 0.f };
		if (g_pGamePersistent)
		{
			CEnvDescriptorMixer* env = g_pGamePersistent->Environment().CurrentEnv;
			if (env)
			{
				float n = env->fog_near;
				float f = env->fog_far;
				float r = 0.f;
				if (f - n <= 0.001f)
				{
					n = 0.f;
					f = 0.f;
				}
				else
					r = 1.f / (f - n);
				params[0] = -n * r;
				params[1] = n;
				params[2] = f;
				params[3] = r;
				fogColor[0] = env->fog_color.x;
				fogColor[1] = env->fog_color.y;
				fogColor[2] = env->fog_color.z;
				fogColor[3] = env->fog_density;
			}
		}
		if (bgfxIsValid(s_fogParams))
			bgfx_set_uniform(s_fogParams, params, 1);
		if (bgfxIsValid(s_fogColor))
			bgfx_set_uniform(s_fogColor, fogColor, 1);
	}

	// =========================================================================
	// geometry expansion + submit
	// =========================================================================
	struct OutVertex
	{
		float	x, y, z;
		float	u, v;
		float	frac;		// v_detail.misc.z, the fraction of the model bbox height
		float	mid;		// v_detail.misc.w, the float4 index of the blade in c_array
	};

	// DetailManager_VS.cpp:37-41 short QC(float v) { int t = iFloor(v*float(quant));
	// clamp(t,-32768,32767); return short(t & 0xffff); } with quant = 16384
	// (DetailManager_VS.cpp:18). The stored shorts are read back as signed in
	// the shader, so the dequantized value is QC(v)/quant.
	float DetailQC(float v)
	{
		int t = iFloor(v * 16384.f);
		clamp(t, -32768, 32767);
		return float(s16(u16(t))) * (1.f / 16384.f);
	}

	void SubmitChunk(DetailModel& dobj, SlotItem** items, u32 count, bgfx_texture_handle_t tex)
	{
		const u32 nv = dobj.number_vertices;
		const u32 ni = dobj.number_indices;
		if (!nv || !ni)
			return;

		u32 maxBatch = kMaxVertsPerSubmit / nv;
		u32 byIdx = kMaxIndicesPerSubmit / ni;
		if (byIdx < maxBatch)
			maxBatch = byIdx;
		// The two per-batch stores hold kMaxBatchInstances blades; the reference
		// flushes on the same bound (DetailManager_VS.cpp:297).
		if (maxBatch > (u32)kMaxBatchInstances)
			maxBatch = kMaxBatchInstances;
		if (!maxBatch)
			return;

		// The per-vertex values the reference bakes once into its static VB
		// (DetailManager_VS.cpp:99-107): quantized u, v, the height fraction and
		// no matrix id (that one is per batch).
		static xr_vector<float> q_u, q_v, q_frac;
		q_u.resize(nv);
		q_v.resize(nv);
		q_frac.resize(nv);
		const float bbH = dobj.bv_bb.max.y - dobj.bv_bb.min.y;
		for (u32 v = 0; v < nv; v++)
		{
			const DetailVertexIn& sv = dobj.vertices[v];
			q_u[v] = DetailQC(sv.u);
			q_v[v] = DetailQC(sv.v);
			q_frac[v] = (bbH > 0.f) ? DetailQC(sv.P.y / bbH) : 0.f;
		}

		// deffer_grass.vs:8,:14 - the per-batch constant stores.
		Fvector4 carr[kMaxBatchInstances * 4];
		Fvector4 cexd[kMaxBatchInstances];

		u32 done = 0;
		while (done < count)
		{
			u32 batch = count - done;
			if (batch > maxBatch)
				batch = maxBatch;

			u32 nV = batch * nv;
			u32 nI = batch * ni;

			bgfx_transient_vertex_buffer_t tvb;
			bgfx_transient_index_buffer_t tib;
			if (!bgfx_alloc_transient_buffers(&tvb, &s_layoutDesc, nV, &tib, nI, false))
				return;

			OutVertex* vdst = (OutVertex*)tvb.data;
			u8* idst = (u8*)tib.data;

			for (u32 inst = 0; inst < batch; inst++)
			{
				SlotItem& it = *items[done + inst];
				const float scale = it.scale;
				const Fmatrix& M = it.M;
				const u32 base = inst * 4;			// DetailManager_VS.cpp:273
				const float mid = float(base);		// DetailManager_VS.cpp:96,106
				const u16 vbase = u16(inst * nv);

				// DetailManager_VS.cpp:278-281 (dx10DetailManager_VS.cpp:259-261):
				// three rows of the scaled 3x4 instance matrix.
				carr[base + 0].set(M._11 * scale, M._21 * scale, M._31 * scale, M._41);
				carr[base + 1].set(M._12 * scale, M._22 * scale, M._32 * scale, M._42);
				carr[base + 2].set(M._13 * scale, M._23 * scale, M._33 * scale, M._43);
				// DetailManager_VS.cpp:292-294 (dx10DetailManager_VS.cpp:272-274):
				// the colour row, (c_sun, c_sun, c_sun, c_hemi). deffer_grass.vs:115
				// reads only c0.w out of it.
				carr[base + 3].set(it.c_sun, it.c_sun, it.c_sun, it.c_hemi);
				// dx10DetailManager_VS.cpp:263-264 - the terrain normal the blade
				// stands on plus the per-blade alpha.
				cexd[inst].set(it.normal.x, it.normal.y, it.normal.z, 1.f);

				for (u32 v = 0; v < nv; v++)
				{
					const DetailVertexIn& sv = dobj.vertices[v];
					vdst->x = sv.P.x;
					vdst->y = sv.P.y;
					vdst->z = sv.P.z;
					vdst->u = q_u[v];
					vdst->v = q_v[v];
					vdst->frac = q_frac[v];
					vdst->mid = mid;
					vdst++;
				}

				for (u32 i = 0; i < ni; i++)
					((u16*)idst)[i] = u16(vbase + dobj.indices[i]);
				idst += ni * 2;
			}

			if (bgfxIsValid(s_array))
				bgfx_set_uniform(s_array, carr, u16(batch * 4));
			if (bgfxIsValid(s_exdata))
				bgfx_set_uniform(s_exdata, cexd, u16(batch));

			const float gp[4] = { Device.fTimeGlobal, 0.12f, 0.6f, 0.4f };
			const float ac[4] = { 0.5f, 1.f, 0.f, 0.f };
		if (bgfxIsValid(s_grassParams))
			bgfx_set_uniform(s_grassParams, gp, 1);
		// DetailManager_VS.cpp:183-220 hw_Render (wave0 arm): the per-frame
		// wind stores deffer_grass.vs:51-58 reads. consts = (1/quant x2,
		// l_aniso, l_ambient), quant = 16384 (DetailManager_VS.cpp:18),
		// l_aniso/l_ambient are xrRender_console.cpp defaults (module not
		// linked); wave = (1/5,1/7,1/3,m_time_pos)/2π; dir2D = the rotating
		// wind dir times amp1. swing_current lerps the two weather descs by
		// wind_strength_factor (DetailManager.cpp:450-458). Advanced once per
		// frame (dwFrame guard): the reference advances in hw_Render while
		// this draw can submit several batches per frame.
		static u32 s_windFrame = 0;
		static float s_oldTime = 0.0f, s_timeRot1 = 0.0f, s_timeRot2 = 0.0f, s_timePos = 0.0f;
		static float s_swAmp1 = 0.0f, s_swRot1 = 1.0f, s_swSpeed = 0.0f;
		if (Device.dwFrame != s_windFrame)
		{
			s_windFrame = Device.dwFrame;
			float fDelta = Device.fTimeGlobal - s_oldTime;
			s_oldTime = Device.fTimeGlobal;
			if ((fDelta < 0.0f) || (fDelta > 1.0f))
				fDelta = 0.03f;
			if (g_pGamePersistent)
			{
				CEnvDescriptorMixer* wenv = g_pGamePersistent->Environment().CurrentEnv;
				if (wenv)
				{
					const float factor = g_pGamePersistent->Environment().wind_strength_factor;
					const float fi = 1.0f - factor;
					s_swAmp1 = fi * wenv->m_cSwingDesc[0].amp1 + factor * wenv->m_cSwingDesc[1].amp1;
					s_swRot1 = fi * wenv->m_cSwingDesc[0].rot1 + factor * wenv->m_cSwingDesc[1].rot1;
					s_swSpeed = fi * wenv->m_cSwingDesc[0].speed + factor * wenv->m_cSwingDesc[1].speed;
				}
			}
			if (s_swRot1 != 0.0f)
				s_timeRot1 += (PI_MUL_2 * fDelta / s_swRot1);
			s_timePos += fDelta * s_swSpeed;
		}
		const float wconsts[4] = { 1.0f / 16384.0f, 1.0f / 16384.0f, 0.25f, 0.9f };
		const float wwave[4] = { (1.0f / 5.0f) / PI_MUL_2, (1.0f / 7.0f) / PI_MUL_2,
			(1.0f / 3.0f) / PI_MUL_2, s_timePos / PI_MUL_2 };
		const float wwind[4] = { _sin(s_timeRot1) * s_swAmp1, 0.0f, _cos(s_timeRot1) * s_swAmp1, 0.0f };
		if (bgfxIsValid(s_consts))
			bgfx_set_uniform(s_consts, wconsts, 1);
		if (bgfxIsValid(s_wave))
			bgfx_set_uniform(s_wave, wwave, 1);
		if (bgfxIsValid(s_wind))
			bgfx_set_uniform(s_wind, wwind, 1);
			if (bgfxIsValid(s_alphaCtrl))
				bgfx_set_uniform(s_alphaCtrl, ac, 1);

			static Fvector4 benders[kMaxBenders * 2];
			for (int bi = 0; bi < kMaxBenders * 2; bi++)
				benders[bi].set(0.f, 0.f, 0.f, 0.f);
			int qty = 0;
			if (g_pGamePersistent && ps_ssfx_grass_interactive.y > 0)
			{
				qty = _min(kMaxBenders, (int)(ps_ssfx_grass_interactive.y + 1));
				IGame_Persistent::grass_data& G = g_pGamePersistent->grass_shader_data;
				if (ps_ssfx_grass_interactive.x > 0)
					benders[0].set(Device.vCameraPosition.x, Device.vCameraPosition.y, Device.vCameraPosition.z, -1.f);
				benders[kMaxBenders].set(0.f, -99.f, 0.f, 1.f);
				for (int b = 1; b < qty; b++)
				{
					benders[b].set(G.pos[b].x, G.pos[b].y, G.pos[b].z, G.radius_curr[b]);
					benders[b + kMaxBenders].set(G.dir[b].x, G.dir[b].y, G.dir[b].z, G.str[b]);
				}
			}
			if (bgfxIsValid(s_bendersPos))
				bgfx_set_uniform(s_bendersPos, benders, kMaxBenders * 2);
			if (bgfxIsValid(s_bendersSetup))
			{
				const float bs[4] = { ps_ssfx_int_grass_params_1.x, ps_ssfx_int_grass_params_1.y,
						ps_ssfx_int_grass_params_1.z, ps_ssfx_int_grass_params_1.w };
				bgfx_set_uniform(s_bendersSetup, bs, 1);
			}
			if (bgfxIsValid(s_grassInt))
			{
				const float gi[4] = { (float)qty, 0.f, 0.f, 0.f };
				bgfx_set_uniform(s_grassInt, gi, 1);
			}
			// deffer_grass.vs:46 grass_align - the reference binds
			// ps_ssfx_terrain_grass_align per draw (dx10DetailManager_VS.cpp:178).
			if (bgfxIsValid(s_grassAlign))
			{
				const float ga[4] = { (float)ps_ssfx_terrain_grass_align, 0.f, 0.f, 0.f };
				bgfx_set_uniform(s_grassAlign, ga, 1);
			}

			const uint64_t st = BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | BGFX_STATE_WRITE_Z
				| BGFX_STATE_DEPTH_TEST_LESS | BGFX_STATE_MSAA;
			bgfx_set_state(st, 0);
			bgfx_set_transient_vertex_buffer(0, &tvb, 0, nV);
			bgfx_set_transient_index_buffer(&tib, 0, nI);
			if (bgfxIsValid(s_sampler))
				bgfx_set_texture(0, s_sampler, tex, UINT32_MAX);
			SetFogUniforms();
			bgfx_submit(bgfxHDR::kSceneView, s_prog, 0, BGFX_DISCARD_ALL);

			done += batch;
		}
	}
} // namespace

// =============================================================================
// public API
// =============================================================================
void bgfxDetailsLoad()
{
	bgfxDetailsUnload();

	s_fs = FS.r_open("$level$", "level.details");
	if (!s_fs)
	{
		LogInfo("[BGFX] Details: level.details NOT FOUND");
		return;
	}

	s_fs->r_chunk_safe(0, &s_header, sizeof(s_header));
	if (s_header.version != DETAIL_VERSION)
	{
		LogInfo("[BGFX] Details: bad version %u", s_header.version);
		FS.r_close(s_fs);
		s_fs = nullptr;
		return;
	}

	IReader* mfs = s_fs->open_chunk(1);
	if (mfs)
	{
		for (u32 m_id = 0; m_id < s_header.object_count; m_id++)
		{
			IReader* S = mfs->open_chunk(m_id);
			if (!S)
				break;
			DetailModel* m = xr_new<DetailModel>();

			char fnS[256] = {}, fnT[256] = {};
			S->r_stringZ(fnS, sizeof(fnS));
			S->r_stringZ(fnT, sizeof(fnT));
			m->texture = fnT;

			m->flags.assign(S->r_u32());
			m->fMinScale = S->r_float();
			m->fMaxScale = S->r_float();
			m->number_vertices = S->r_u32();
			m->number_indices = S->r_u32();

			if (m->number_vertices && m->number_indices)
			{
				m->vertices = xr_alloc<DetailVertexIn>(m->number_vertices);
				S->r(m->vertices, m->number_vertices * sizeof(DetailVertexIn));
				m->indices = xr_alloc<u16>(m->number_indices);
				S->r(m->indices, m->number_indices * sizeof(u16));

				m->bv_bb.invalidate();
				for (u32 i = 0; i < m->number_vertices; i++)
					m->bv_bb.modify(m->vertices[i].P);
				m->bv_bb.getsphere(m->bv_sphere.P, m->bv_sphere.R);
			}
			s_objects.push_back(m);
			S->close();
		}
		mfs->close();
	}

	IReader* slots = s_fs->open_chunk(2);
	if (slots)
	{
		u32 bytes = (u32)slots->length();
		s_slots.resize(bytes / sizeof(DetailSlot));
		if (bytes && !s_slots.empty())
			slots->r(&s_slots[0], bytes);
		slots->close();
	}

	bwdithermap(2, s_dither);

	s_dmSize = u32(iFloor(float(s_radius) / 4.f) * 2);
	s_dmFade = float(2 * int(s_dmSize)) - 0.5f;

	s_loaded = true;
	LogInfo("[BGFX] Details: loaded objects=%u slots=%u size=%ux%u dm=%u",
		(u32)s_objects.size(), (u32)s_slots.size(), s_header.size_x, s_header.size_z, s_dmSize);
}

void bgfxDetailsUnload()
{
	for (DetailModel* m : s_objects)
		xr_delete(m);
	s_objects.clear();
	s_slots.clear();
	s_cache.clear();
	s_pending.clear();
	s_camSX = INT_MIN;
	s_camSZ = INT_MIN;
	if (s_fs)
	{
		FS.r_close(s_fs);
		s_fs = nullptr;
	}
	s_loaded = false;
}

void bgfxDetailsRender()
{
	if (!s_loaded || !s_fs || s_objects.empty())
		return;
	if (!psDeviceFlags.is(rsDetails))
		return;
	if (!EnsureProgram() || !bgfxIsValid(s_prog))
		return;

	const int csx = iFloor(Device.vCameraPosition.x / DETAIL_SLOT_SIZE + .5f);
	const int csz = iFloor(Device.vCameraPosition.z / DETAIL_SLOT_SIZE + .5f);
	Update(csx, csz);

	const float fadeLimit = s_dmFade * s_dmFade;
	const u32 nObjs = (u32)s_objects.size();
	if (nObjs > (u32)kMaxObjects)
		return;

	xr_vector<SlotItem*> gather[kMaxObjects];

	for (auto& kv : s_cache)
	{
		Decompressed& D = kv.second;
		if (D.empty)
			continue;
		if (Device.vCameraPosition.distance_to_sqr(D.center) > fadeLimit)
			continue;
		for (int part = 0; part < 4; part++)
		{
			u8 oid = D.partId[part];
			if (oid == DetailSlot::ID_Empty || oid >= nObjs)
				continue;
			for (SlotItem& it : D.items[part])
				gather[oid].push_back(&it);
		}
	}

	u32 drawn = 0;
	for (u32 o = 0; o < nObjs; o++)
	{
		xr_vector<SlotItem*>& list = gather[o];
		if (list.empty())
			continue;

		DetailModel& dobj = *s_objects[o];
		bgfx_texture_handle_t tex = TextureFor(dobj.texture);
		if (!bgfxIsValid(tex))
			tex = bgfxUIFallbackTextureGet();

		SubmitChunk(dobj, list.data(), (u32)list.size(), tex);
		drawn += (u32)list.size();

	}

	static u32 s_statFrames = 0;
	if (++s_statFrames >= 120)
	{
		s_statFrames = 0;
		LogInfo("[BGFX] Details: slots=%u items=%u", (u32)s_cache.size(), drawn);
	}
}
