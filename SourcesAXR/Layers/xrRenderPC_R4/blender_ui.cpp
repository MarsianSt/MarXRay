// Blender_UI.cpp: implementation of the CBlender_UI class.

#include "stdafx.h"
#pragma hdrstop

#include "blender_ui.h"

CBlender_UI::CBlender_UI()
{
	description.CLS		= (CLASS_ID)0;
	description.version	= 0;
}

CBlender_UI::~CBlender_UI()
{
}

void	CBlender_UI::Save		(IWriter& fs )
{
	IBlender::Save		(fs);
}

void	CBlender_UI::Load		(IReader& fs, u16 version )
{
	IBlender::Load		(fs,version);
}

void	CBlender_UI::Compile	(CBlender_Compile& C)
{
	IBlender::Compile	(C);


	// UI quads: no depth test/write, alpha blend, texture modulated by colour.
	// The vertex layout is FVF::TL - POSITION(xyzw=xyz+rhw), COLOR, TEXCOORD0.
	C.r_Pass	("hud\\default","hud\\default",FALSE,FALSE,FALSE,TRUE,D3DBLEND_SRCALPHA,D3DBLEND_INVSRCALPHA,FALSE);
	C.r_CullMode(D3DCULL_NONE);
	C.r_dx10Texture("s_base",	C.L_textures[0]);
	C.r_dx10Sampler("s_base_sampler");
	C.r_End		();
}
