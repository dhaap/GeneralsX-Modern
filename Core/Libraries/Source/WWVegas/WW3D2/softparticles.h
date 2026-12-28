/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2025 Electronic Arts Inc.
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
**
**	This program is distributed in the hope that it will be useful,
**	but WITHOUT ANY WARRANTY; without even the implied warranty of
**	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**	GNU General Public License for more details.
**
**	You should have received a copy of the GNU General Public License
**	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/


// FILE: softparticles.h //////////////////////////////////////////////////////
// GeneralsX @feature dhaap 30/11/2026 ModernSoftParticles: depth-faded particle billboards.
//
// Particle quads that cross the opaque world are normally cut along a hard line by the depth test. With the option on,
// SM3 available and the camera depth prepass of this frame valid (SceneDepthClass), sorted particle draws use
// SoftParticleVS/PS, which reproduce the fixed-function particle colour and fog and fade the fragment toward the blend's
// neutral value as it approaches the scene depth. Anything else (no depth, unsupported shader, blend or render target)
// keeps the fixed-function path.
//
// Flow: particle renderers (PointGroupClass) wrap their submissions in Set_Marking(true/false); SortingRendererClass
// remembers the mark per node and, when it draws a marked node, calls Begin() after applying that node's render state
// and End() before any unmarked node / at the end. Begin_Batch/End_Batch bracket one flush (per-flush checks).
///////////////////////////////////////////////////////////////////////////////

#pragma once

#include "WWLib/always.h"
#include "WWMath/matrix4.h"
#include "WWMath/matrix3d.h"
#include "WWMath/vector3.h"
#include "WWMath/vector4.h"

class ShaderClass;
class TextureBaseClass;	// GeneralsX @feature dhaap 28/12/2026 light vector sprites
struct IDirect3DTexture8;	// GeneralsX @feature dhaap 08/12/2026 ModernUnitReveal
class ShaderProgramClass;

// GeneralsX @feature dhaap 07/12/2026 ModernLitParticles: the scene's lights for the lit soft particle
// program (SoftParticleLitVS/PS), filled by RTS3DScene::Flush before its particle flush. Colours are gamma (as authored);
// SoftParticlesClass linearises them for ModernHDR.
struct SoftParticleLightingStruct
{
	enum { MAX_POINTS = 4 };
	Matrix3D	ViewToWorld;				// the scene camera's transform (camera space -> world)
	Vector3	ToSun;						// direction to the sun (world, normalized)
	Vector3	Sun;							// sun (global light 0) diffuse
	Vector3	Ambient;						// scene ambient + light ambients + half the fill lights
	int		PointCount;
	Vector4	PointPos[MAX_POINTS];	// xyz = world position, w = outer radius
	Vector4	PointColor[MAX_POINTS];	// rgb = diffuse x intensity, w = unused
};

class SoftParticlesClass
{
public:
	// Option: enabled by RTS3DScene::Flush only around its particle sorting flush (the depth prepass is that camera's).
	static void Set_Enabled(bool onoff) { Enabled = onoff; }
	static bool Is_Enabled() { return Enabled; }

	// Particle submissions between Set_Marking(true) and Set_Marking(false) are drawn soft when possible.
	// GeneralsX @bugfix dhaap 09/12/2026 size: largest billboard width of the submission (world units, 0 = unknown); additive
	// billboards fade over a distance relative to it, so small ground-level sparkles (land mine glints) are not faded away.
	static void Set_Marking(bool onoff, float size = 0.0f) { Marking = onoff; MarkSize = size; }
	static bool Is_Marking() { return Marking && Enabled; }
	static float Marking_Size() { return MarkSize; }
	// GeneralsX @feature dhaap 10/12/2026 ModernJetVapor: the next submissions fade over a quarter of their size (passed on as a
	// negative marking size so it survives the sorting renderer)
	static void Set_Short_Fade(bool onoff) { ShortFade = onoff; }
	static bool Short_Fade() { return ShortFade; }

	// One flush of marked draws: checks depth validity / render target once.
	static void Begin_Batch();
	static void End_Batch();

	// After the draw's render state (shader, texture, vertex buffer) is set: binds the soft program.
	// world_view: Westwood convention (column vectors). False = draw with fixed function.
	// texture: stage 0 of the draw (GeneralsX @feature dhaap 28/12/2026: the smoke flipbook gets its light vector companion).
	static bool Begin(const ShaderClass& shader, const Matrix4x4& world_view, float size = 0.0f, const TextureBaseClass* texture = nullptr);
	// Unbinds the soft program (if bound) and the depth sampler.
	static void End();

	static void Shutdown();

	// GeneralsX @feature dhaap 07/12/2026 ModernLitParticles: lights for this flush (nullptr = unlit, the HEAD path).
	static void Set_Lighting(const SoftParticleLightingStruct* lighting);
	// True while lit particles may be drawn: PointGroupClass then writes the billboard offsets into the vertex normal.
	static bool Wants_Billboard_Offsets() { return Enabled; }	// also carries the flipbook blend
	// GeneralsX @feature dhaap 26/12/2026 heat + density sprites (GXBlastFB, premultiplied blend): only the soft program can draw them.
	// True once a batch of this renderer was accepted.
	static bool Can_Draw_Blast() { return Enabled && LastBatchOk; }

	// GeneralsX @feature dhaap 08/12/2026 ModernUnitReveal: the resolved G-buffer (units = class + 4) for this flush, or
	// nullptr (off). depth_tol: absolute stored-depth tolerance (GBufParams.y), rel_tol: relative (GBufParams.z).
	static void Set_Unit_Mask(IDirect3DTexture8* gbuffer, unsigned width, unsigned height, float depth_tol, float rel_tol);

	// GeneralsX @feature dhaap 28/12/2026 ModernSmokeLighting: the smoke flipbook is lit through its light vector texture
	// (GXSmokeLM: sun side / shadow side / underglow from the gas itself) instead of a sphere over the billboard.
	static void Set_Light_Vectors(bool onoff) { LightVectors = onoff; }

	// GeneralsX @bugfix dhaap 26/12/2026 haze of this flush (ParticleAir.hlsli c49-c57, 9 registers), nullptr = none
	static void Set_Air(const Vector4* air);

private:
	static bool						LightVectors;	// GeneralsX @feature dhaap 28/12/2026
	static bool						LitOn;
	static ShaderProgramClass*	LitProgram;
	static ShaderProgramClass*	LitVecProgram;	// GeneralsX @feature dhaap 28/12/2026 light vector sprites
	static bool						Enabled;
	static bool						Marking;
	static float					MarkSize;	// GeneralsX @bugfix dhaap 09/12/2026
	static bool						ShortFade;	// GeneralsX @feature dhaap 10/12/2026 ModernJetVapor
	static bool						BatchOk;
	static bool						LastBatchOk;
	static bool						BatchChecked;
	static bool						Bound;
	static ShaderProgramClass*	Program;
};
