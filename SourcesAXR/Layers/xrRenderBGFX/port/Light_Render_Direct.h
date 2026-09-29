#ifndef LAYERS_XRRENDERBGFX_LIGHT_RENDER_DIRECT_H_INCLUDED
#define LAYERS_XRRENDERBGFX_LIGHT_RENDER_DIRECT_H_INCLUDED

#include "SMAP_Allocator.h"

extern ENGINE_API Fvector3 ps_ssfx_shadows;

class	CLight_Compute_XFORM_and_VIS
{
public:
	void	compute_xf_spot		(light* L);
};

#endif // LAYERS_XRRENDERBGFX_LIGHT_RENDER_DIRECT_H_INCLUDED
