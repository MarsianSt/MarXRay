#include "stdafx.h"
#include "dxUIShader.h"

string_unordered_map<std::string, ref_shader> g_UIShadersCache;

static ref_shader& GetCachedUIShader(const char* sh, const char* tex)
{
    std::string key{ tex ? tex : "" };
    key += "_";
    key += sh;

    // A cached entry can hold an empty shader when the first attempt ran before
    // the shader library was ready; handing that out again leaves the UI drawing
    // with a null element.
    auto& shader = g_UIShadersCache[key];
    if (!shader)
        shader.create(sh, tex);

    return shader;
}

void dxUIShader::Copy(IUIShader&_in)
{
	*this = *((dxUIShader*)&_in);
}

void dxUIShader::create(LPCSTR sh, LPCSTR tex, bool no_cache)
{
    if (no_cache)
    {
        hShader.create(sh, tex);
    }
    else
    {
        hShader = GetCachedUIShader(sh, tex);
    }
}

/*void dxUIShader::destroy()
{
	hShader.destroy();
}*/