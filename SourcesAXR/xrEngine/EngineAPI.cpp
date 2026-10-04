// EngineAPI.cpp: implementation of the CEngineAPI class.
//
//////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "EngineAPI.h"
#include "../xrcdb/xrXRC.h"
#include "../../xrEngine/XR_IOConsole.h"

extern xr_vector<xr_token> vid_quality_token;

constexpr const char* r4_name = "xrRender_R4";

//////////////////////////////////////////////////////////////////////
// Construction/Destruction
//////////////////////////////////////////////////////////////////////

void __cdecl dummy		(void)	{
};
CEngineAPI::CEngineAPI	()
{
	hGame			= 0;
	hRender			= 0;
	hTuner			= 0;
	pCreate			= 0;
	pDestroy		= 0;
	tune_pause		= dummy	;
	tune_resume		= dummy	;
}

CEngineAPI::~CEngineAPI()
{
	vid_quality_token.clear();
}

extern u32 renderer_value; //con cmd
ENGINE_API int g_current_renderer = 0;

ENGINE_API bool is_enough_address_space_available	()
{
	SYSTEM_INFO		system_info;
	GetSystemInfo	( &system_info );
	return			(*(u32*)&system_info.lpMaximumApplicationAddress) > 0x90000000;	
}

void CEngineAPI::InitializeRenderer()
{
	// This tree ships the original R4 renderer only, so it is loaded
	// unconditionally - psDeviceFlags depends on the `renderer` console value
	// which is still R1/R2-era.
	LogInfo("Loading DLL: %s", r4_name);
	hRender = LoadLibrary(r4_name);
	if (0 == hRender)
		LogInfo("! ...Failed - incompatible hardware/pre-Vista OS.");
	else
		g_current_renderer = 4;
}

void CEngineAPI::Initialize(void)
{
	//////////////////////////////////////////////////////////////////////////
	// render
	InitializeRenderer();

	if (0 == hRender)
		R_CHK(GetLastError());

	R_ASSERT2(hRender, "Can't load renderer");

	Device.ConnectToRender();

	// game	
	{
		LPCSTR			g_name = "xrGame.dll";
		LogInfo("Loading DLL: %s", g_name);
		hGame			= LoadLibrary	(g_name);
		if (0==hGame)	R_CHK			(GetLastError());
		R_ASSERT2		(hGame,"Game DLL raised exception during loading or there is no game DLL at all");
		pCreate			= (Factory_Create*)		GetProcAddress(hGame,"xrFactory_Create"		);	R_ASSERT(pCreate);
		pDestroy		= (Factory_Destroy*)	GetProcAddress(hGame,"xrFactory_Destroy"	);	R_ASSERT(pDestroy);
	}

	//////////////////////////////////////////////////////////////////////////
	// vTune
	tune_enabled		= FALSE;
	if (strstr(Core.Params,"-tune"))	{
		LPCSTR			g_name	= "vTuneAPI.dll";
		LogInfo("Loading DLL: %s", g_name);
		hTuner			= LoadLibrary	(g_name);
		if (0==hTuner)	R_CHK			(GetLastError());
		R_ASSERT2		(hTuner,"Intel vTune is not installed");
		tune_enabled	= TRUE;
		tune_pause		= (VTPause*)	GetProcAddress(hTuner,"VTPause"		);	R_ASSERT(tune_pause);
		tune_resume		= (VTResume*)	GetProcAddress(hTuner,"VTResume"	);	R_ASSERT(tune_resume);
	}
}

void CEngineAPI::Destroy	(void)
{
	if (hGame)				{ FreeLibrary(hGame);	hGame	= 0; }
	if (hRender)			{ FreeLibrary(hRender); hRender = 0; }
	pCreate					= 0;
	pDestroy				= 0;
	Engine.Event._destroy	();
	XRC.r_clear_compact		();
}

extern "C" {
	typedef bool _declspec(dllexport) SupportsDX11Rendering();
};

void CEngineAPI::CreateRendererList()
{
	if (!vid_quality_token.empty())
		return;

	ZoneScoped;

	xr_vector<xr_token> modes;

	// try to initialize R4
	LogInfo("Loading DLL: %s", r4_name);
	//	Hide "d3d10 not found" message box for XP
	SetErrorMode(SEM_FAILCRITICALERRORS);
	hRender = LoadLibrary(r4_name);
	//	Restore error handling
	SetErrorMode(0);
	if (hRender)
	{
		SupportsDX11Rendering *test_dx11_rendering = (SupportsDX11Rendering*)GetProcAddress(hRender, "SupportsDX11Rendering");
		if (test_dx11_rendering && test_dx11_rendering())
			modes.emplace_back(xr_token("renderer_r4", 5));
		FreeLibrary(hRender);
	}

	modes.emplace_back(xr_token(nullptr, -1));

	hRender = nullptr;

	LogInfo(R"(Available render modes[%d]:)", modes.size());
	for (auto& mode : modes)
		if (mode.name)
			LogInfo("%s", mode.name);

	vid_quality_token = std::move(modes);
}
