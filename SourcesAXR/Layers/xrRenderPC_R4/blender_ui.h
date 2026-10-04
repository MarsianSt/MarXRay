// Blender_UI.h: interface for the CBlender_UI class.
//
// The AXR UI code asks for "hud\default" and "font", but the R4 shader library
// has no blender for them, so resptrcode_shader::create returns null and the
// UI draw call dereferences it. This blender supplies that entry.

#if !defined(AFX_BLENDER_UI_H__INCLUDED_)
#define AFX_BLENDER_UI_H__INCLUDED_
#pragma once

class CBlender_UI : public IBlender
{
public:
	virtual		LPCSTR		getComment	()	{ return "UI: textured quad / text";	}
	virtual		BOOL		canBeLMAPped	()	{ return FALSE;						}

	virtual		void		Save			(IWriter&  fs);
	virtual		void		Load			(IReader&	fs, u16 version );

	virtual		void		Compile		(CBlender_Compile& C);

	CBlender_UI();
	virtual ~CBlender_UI();
};

#endif // !defined(AFX_BLENDER_UI_H__INCLUDED_)
