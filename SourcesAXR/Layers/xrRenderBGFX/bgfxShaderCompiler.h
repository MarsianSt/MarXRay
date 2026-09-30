#pragma once

#include <vector>
#include <cstdint>

// Runtime shader compiler bridge to shaderc.dll (the bgfx shaderc tool built
// as a DLL). Shaders (.sc) are compiled at startup for the active bgfx
// backend; there is no on-disk shader cache.
//
// _scFile is a path relative to $game_shaders$ (e.g. "stub_notransform_t_vs.sc").
// On success the compiled bgfx binary shader blob is returned in _outBlob.
// Returns false if shaderc.dll is unavailable or compilation fails.
//
// _defines/_numDefines are optional preprocessor macros passed to shaderc, so
// the same .sc can be compiled several times with a different set (e.g.
// SKIN_0..SKIN_4). Each entry is "NAME" or "NAME=VALUE"; a bare NAME expands
// to 1. Pass nullptr/0 (the default) for no extra macros.
bool bgfxShaderCompileFile(const char* _scFile, char _type, std::vector<std::uint8_t>& _outBlob
	, const char* const* _defines = nullptr, std::uint32_t _numDefines = 0);