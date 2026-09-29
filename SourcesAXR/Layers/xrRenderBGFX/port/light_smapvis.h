#pragma	once

#include "FBasicVisual.h"

// R_feedback verbatim from SourcesAXR/Layers/xrRender/r__dsgraph_structure.h:14-18.
// smapvis.h in the reference gets it through the R4 StdAfx.h; the port's stdafx
// does not pull the whole dsgraph structure, so the base is spelled out here.
class	R_feedback
{
public:
	virtual		void	rfeedback_static	(dxRender_Visual*	V)		= 0;
};

class	smapvis		: public	R_feedback
{
public:
	enum			{
		state_counting	= 0,
		state_working	= 1,
		state_usingTC	= 3,
	}							state;
	xr_vector<dxRender_Visual*>	invisible;

	u32							frame_sleep;
	u32							test_count;
	u32							test_current;
	dxRender_Visual*			testQ_V;
	u32							testQ_id;
	u32							testQ_frame;
public:
	smapvis			();
	~smapvis		();

	void			invalidate	();
	void			begin		();			// should be called before 'marker++' and before graph-build
	void			end			();
	void			mark		();
	void			flushoccq	();			// should be called when no rendering of light is supposed

	void			resetoccq	();

	IC	bool		sleep		()			{ return Device.dwFrame > frame_sleep; }

	virtual		void	rfeedback_static	(dxRender_Visual*	V);
};
