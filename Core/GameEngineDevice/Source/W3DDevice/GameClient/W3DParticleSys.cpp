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

////////////////////////////////////////////////////////////////////////////////
//																																						//
//  (c) 2001-2003 Electronic Arts Inc.																				//
//																																						//
////////////////////////////////////////////////////////////////////////////////

// W3DParticleSys.cpp
// W3D Particle System implementation
// Author: Michael S. Booth, November 2001

#include "Common/GraphicsMaster.h"	// GeneralsX @feature dhaap 24/12/2026 GraphicsMaster
#include "Common/GlobalData.h"
#include "GameClient/Color.h"
#include "W3DDevice/GameClient/W3DParticleSys.h"
#include "W3DDevice/GameClient/W3DAssetManager.h"
#include "W3DDevice/GameClient/W3DDisplay.h"
#include "W3DDevice/GameClient/HeightMap.h"
#include "W3DDevice/GameClient/W3DShroud.h"
#include <algorithm>
#include "W3DDevice/GameClient/W3DSmudge.h"
#include "W3DDevice/GameClient/W3DSnow.h"
#include "W3DDevice/GameClient/W3DTerrainParticles.h"
#include "WW3D2/camera.h"
#include "GameClient/GameClient.h"
#include <stdio.h>
#include <stdlib.h>
#include <unordered_set>
#include "WW3D2/softparticles.h"	// GeneralsX @feature dhaap 10/12/2026 ModernJetVapor


//------------------------------------------------------------------------------ Performance Timers
//#include "Common/PerfMetrics.h"
//#include "Common/PerfTimer.h"

//-------------------------------------------------------------------------------------------------


W3DParticleSystemManager::W3DParticleSystemManager()
{
	m_batchParticleAlignment = ParticleSystemInfo::PARTICLE_ALIGNMENT_BILLBOARD;
	m_batchShaderType = ParticleSystemInfo::INVALID_SHADER;
	m_batchShortSoftFade = FALSE;	// GeneralsX @feature dhaap 10/12/2026 ModernJetVapor

	m_pointGroup = nullptr;
	m_streakLine = nullptr;
	m_terrainParticles = nullptr;
	m_posBuffer = nullptr;
	m_RGBABuffer = nullptr;
	m_sizeBuffer = nullptr;
	m_angleBuffer = nullptr;
	m_frameBuffer = nullptr;	// GeneralsX @feature dhaap 18/12/2026 ModernProjectiles flipbooks
	m_blendBuffer = nullptr;	// GeneralsX @feature dhaap 26/12/2026
	m_batchBlast = FALSE;
	m_batchFlipbookLog2 = 0;
	m_readyToRender = false;

	m_onScreenParticleCount = 0;

	m_pointGroup = NEW PointGroupClass();
	//m_streakLine = nullptr;
	m_streakLine = NEW StreakLineClass();
	m_terrainParticles = NEW W3DTerrainParticles();

	m_posBuffer = NEW_REF( ShareBufferClass<Vector3>, (MAX_POINTS_PER_GROUP, "W3DParticleSystemManager::m_posBuffer") );
	m_RGBABuffer = NEW_REF( ShareBufferClass<Vector4>, (MAX_POINTS_PER_GROUP, "W3DParticleSystemManager::m_RGBABuffer") );
	m_sizeBuffer = NEW_REF( ShareBufferClass<float>, (MAX_POINTS_PER_GROUP, "W3DParticleSystemManager::m_sizeBuffer") );
	m_angleBuffer = NEW_REF( ShareBufferClass<uint8>, (MAX_POINTS_PER_GROUP, "W3DParticleSystemManager::m_angleBuffer") );
	m_frameBuffer = NEW_REF( ShareBufferClass<uint8>, (MAX_POINTS_PER_GROUP, "W3DParticleSystemManager::m_frameBuffer") );
	m_blendBuffer = NEW_REF( ShareBufferClass<uint8>, (MAX_POINTS_PER_GROUP, "W3DParticleSystemManager::m_blendBuffer") );
}

W3DParticleSystemManager::~W3DParticleSystemManager()
{
	delete m_pointGroup;

//	W3DDisplay::m_3DScene->Remove_Render_Object( m_streakLine );

	if (m_streakLine)
	{
		REF_PTR_RELEASE(m_streakLine);
	}

	delete m_terrainParticles;
	m_terrainParticles = nullptr;

	REF_PTR_RELEASE(m_posBuffer);
	REF_PTR_RELEASE(m_RGBABuffer);
	REF_PTR_RELEASE(m_sizeBuffer);
	REF_PTR_RELEASE(m_angleBuffer);
	REF_PTR_RELEASE(m_frameBuffer);
	REF_PTR_RELEASE(m_blendBuffer);
}

/**
 * Hack because DoParticles is called from Flush(), which is called
 * multiple times per frame.  We only want to render once.
 * @todo Clean up the flag/Flush hack.
 */
void W3DParticleSystemManager::queueParticleRender()
{
	m_readyToRender = true;
}

// GeneralsX @bugfix dhaap 24/12/2026 smoke and fire over fogged or unexplored ground were at full brightness (stock too, but the
// lit, denser modern smoke makes it obvious). Colour x the shroud level (bilinear, with the reveal fade); gone where unexplored.
static void shroudParticle(W3DShroud &shroud, const Coord3D &pos, ParticleSystemInfo::ParticleShaderType shader, Vector4 &rgba)
{
	const Int nx = shroud.getNumShroudCellsX(), ny = shroud.getNumShroudCellsY();
	if (nx <= 0 || ny <= 0)
		return;
	const Real fx = std::max(0.0f, std::min((Real)(nx - 1), pos.x / shroud.getCellWidth() - 0.5f));
	const Real fy = std::max(0.0f, std::min((Real)(ny - 1), pos.y / shroud.getCellHeight() - 0.5f));
	const Int x0 = (Int)fx, y0 = (Int)fy, x1 = std::min(x0 + 1, nx - 1), y1 = std::min(y0 + 1, ny - 1);
	const Real tx = fx - (Real)x0, ty = fy - (Real)y0;
	const Real level = ((shroud.getShroudLevel(x0, y0) * (1.0f - tx) + shroud.getShroudLevel(x1, y0) * tx) * (1.0f - ty)
		+ (shroud.getShroudLevel(x0, y1) * (1.0f - tx) + shroud.getShroudLevel(x1, y1) * tx) * ty) / 255.0f;
	if (level >= 0.999f)
		return;
	if (shader == ParticleSystemInfo::MULTIPLY)
	{
		// a darkening layer: nothing to dim, only fade it out over unexplored ground
		const Real k = std::min(1.0f, level * 255.0f / (Real)std::max<Int>(1, TheGlobalData->m_fogAlpha));
		rgba.X = 1.0f + (rgba.X - 1.0f) * k;
		rgba.Y = 1.0f + (rgba.Y - 1.0f) * k;
		rgba.Z = 1.0f + (rgba.Z - 1.0f) * k;
		return;
	}
	rgba.X *= level;
	rgba.Y *= level;
	rgba.Z *= level;
	rgba.W *= std::min(1.0f, level * 255.0f / (Real)std::max<Int>(1, TheGlobalData->m_fogAlpha));
}

// GeneralsX @feature dhaap 24/12/2026 dev: GX_PSYS_LOG=1 logs every particle system the first time it is on screen, with its
// age in client frames. A system that is young when the camera arrives was started by the camera, not by the game.
static void logFirstSeen(ParticleSystem &sys)
{
	static Int s_on = -1;
	if (s_on < 0)
	{
		const char *e = getenv("GX_PSYS_LOG");
		s_on = (e && *e == '1') ? 1 : 0;
	}
	if (s_on == 0)
		return;
	static std::unordered_set<UnsignedInt> s_known;
	if (!s_known.insert((UnsignedInt)sys.getSystemID()).second)
		return;
	const Coord3D *p = sys.getFirstParticle()->getPosition();
	fprintf(stderr, "[PSYS] frame %u age %u id %u %s at (%.0f, %.0f)\n", TheGameClient->getFrame(), TheGameClient->getFrame() - sys.getStartFrame(),
		(unsigned)sys.getSystemID(), sys.getTemplate() ? sys.getTemplate()->getName().str() : "?", p->x, p->y);
}

/**
 * Nasty hack to render particles last. Called directly by WW3D::Flush()
 */
void DoParticles( RenderInfoClass &rinfo )
{
	if (TheParticleSystemManager)
		TheParticleSystemManager->doParticles(rinfo);
}

void W3DParticleSystemManager::doParticles(RenderInfoClass &rinfo)
{
	static const bool s_hide = getenv("GX_HIDE_PARTICLES") != nullptr;	// GeneralsX dev: look at surfaces without smoke in front
	if (s_hide)
		return;

	if (m_readyToRender == false)
		return;

	// external mechanism must tell us when it's OK to render again...
	m_readyToRender = false;

	//reset each frame
	/// @todo lorenzen sez: this should be debug only:
	m_onScreenParticleCount = 0;

 	const FrustumClass & frustum = rinfo.Camera.Get_Frustum();
	AABoxClass bbox;

	//Get a bounding box around our visible universe.  Bounded by terrain and the sky
	//so much tighter fitting volume than what's actually visible.  This will cull
	//particles falling under the ground.

 	TheTerrainRenderObject->getMaximumVisibleBox(frustum, &bbox, TRUE);
	m_currentBoundingBox = bbox;

	//@todo lorenzen sez: put these in registers for sure
	Real bcX = bbox.Center.X;
	Real bcY = bbox.Center.Y;
	Real bcZ = bbox.Center.Z;
	Real beX = bbox.Extent.X;
	Real beY = bbox.Extent.Y;
	Real beZ = bbox.Extent.Z;

	unsigned int personalities[MAX_POINTS_PER_GROUP];


	m_fieldParticleCount = 0;

	const Bool drawSmudge = TheSmudgeManager && TheSmudgeManager->getHardwareSupport() && TheGlobalData->m_useHeatEffects;

	if (drawSmudge)
	{
		TheSmudgeManager->resetDraw();
	}

	// Number of particles/points being rendered.
	UnsignedInt pointCount = 0;

	ParticleSystemManager::ParticleSystemList &particleSysList = TheParticleSystemManager->getAllParticleSystems();
	for( ParticleSystemManager::ParticleSystemListIt it = particleSysList.begin(); it != particleSysList.end(); ++it)
	{
		ParticleSystem *sys = (*it);
		if (!sys) {
			continue;
		}
		// GeneralsX @feature dhaap 24/12/2026 GraphicsMaster: systems of modern-only effects are not drawn in the classic view
		if (GraphicsMaster::hidesSystem((UnsignedInt)sys->getSystemID()))
			continue;

		// only look at particle/point style systems
		if (sys->isUsingDrawables())
			continue;

		// TheSuperHackers @performance Mauller 16/08/2026 Skip processing particle system if no particles are in view.
		UnsignedInt particleCount = 0;
		for (Particle* vp = sys->getFirstParticle(); vp; vp = vp->m_systemNext)
		{
			const Coord3D* pos = vp->getPosition();
			const Real psize = vp->getSize();

			//Test if particle is at the screen or terrain edges.
			if (WWMath::Fabsf_Legacy(pos->x - bcX) > (beX + psize) ||
				WWMath::Fabsf_Legacy(pos->y - bcY) > (beY + psize) ||
				WWMath::Fabsf_Legacy(pos->z - bcZ) > (beZ + psize))
			{
				vp->setIsCulled(true);
				continue;
			}

			vp->setIsCulled(false);
			particleCount++;
		}

		// Particle system has no particles on screen
		if (particleCount == 0)
			continue;

		logFirstSeen(*sys);	// GeneralsX @feature dhaap 24/12/2026 GX_PSYS_LOG

		// Handle smudge type particles
		if (sys->isUsingSmudge())
		{
			if (!drawSmudge)
				continue;

			for (Particle *p = sys->getFirstParticle(); p; p = p->m_systemNext)
			{
				if (p->isCulled())
					continue;

				if (Smudge *smudge = TheSmudgeManager->findSmudge(p))
				{
					// The particle is in view. Draw the smudge!
					smudge->m_draw = true;
				}
			}
			continue;
		}

		// TheSuperHackers @performance Ronin/Mauller 09/08/2026 Implement batched rendering for similar particles.
		// Particles with the same properties will now be batched onto a single texture surface before being drawn.
		// If a different particle type appears before the batch is filled, the previous batch will be drawn first.
		RefCountPtr<TextureClass> texture;
		// GeneralsX @feature dhaap 26/12/2026 (user report: blocky explosions) fire sprites draw as heat + density when the soft
		// particle program is there to colour them; the old additive sprite is the fallback
		const char *spriteName = sys->getDrawnTextureName();
		const Bool blast = sys->getShaderType() == ParticleSystemInfo::ADDITIVE && sys->isUsingParticles() && sys->getFlipbookLog2() == 3 && !sys->isGlowOnly()
			&& strcmp(spriteName, "GXFireFB.tga") == 0 && SoftParticlesClass::Can_Draw_Blast();
		texture.Assign_No_Add_Ref(W3DDisplay::m_assetManager->Get_Texture(blast ? "GXBlastFB.tga" : spriteName));

		const Bool canBatch = sys->isUsingParticles();
		const Bool batchDone = finishedBatch(*sys, texture);
		if (!canBatch || batchDone)
		{
			flushParticleBatch(rinfo, pointCount);
		}

		// setup a new particle batch texture if prior batch was flushed.
		if (canBatch && m_batchTexture == nullptr)
		{
			initializeBatch(*sys, texture);
			m_batchBlast = blast;
		}

		UnsignedInt startCount = pointCount;

		// build W3D particle buffer
		Vector3 *posArray = m_posBuffer->Get_Array();
		Real *sizeArray = m_sizeBuffer->Get_Array();
		Vector4 *RGBAArray = m_RGBABuffer->Get_Array();
		uint8 *angleArray = m_angleBuffer->Get_Array();
		// GeneralsX @feature dhaap 18/12/2026 ModernProjectiles flipbooks: cells per variant (0 = plain sprite)
		uint8 *frameArray = m_frameBuffer->Get_Array();
		uint8 *blendArray = m_blendBuffer->Get_Array();
		const Bool motion = sys->isMotionSprite();
		const Matrix3D &cameraToWorld = rinfo.Camera.Get_Transform();
		const Int flipVariants = std::max<Int>(1, sys->getFlipbookVariants());
		const Int flipCells = (canBatch && sys->getFlipbookLog2() > 0) ? (1 << (2 * sys->getFlipbookLog2())) / flipVariants : 0;
		// GeneralsX @feature dhaap 28/12/2026 ModernParticleVariation: this emitter's own size and tint
		const Real sizeScale = sys->getDrawnSizeScale() * sys->getVariationSize();	// GeneralsX @feature dhaap 24/12/2026 GraphicsMaster (1 in the modern view)
		const Real flameGain = sys->getFlameGain();	// GeneralsX @feature dhaap 28/12/2026 ModernFlames
		const Int glowStride = sys->getGlowStride();	// GeneralsX @bugfix dhaap 29/12/2026 radiation glow
		RGBColor varTint;
		const Bool tinted = sys->getVariationTint(varTint);
		const Coord3D *pos;
		const RGBColor *color;
		Real psize;



		// GeneralsX @bugfix dhaap 24/12/2026 particles are drawn after the shroud pass: dim them like the ground under them
		W3DShroud *shroud = TheGlobalData->isModernShroud() && TheTerrainRenderObject ? TheTerrainRenderObject->getShroud() : nullptr;

		//set-up all the per-particle
		for (Particle *p = sys->getFirstParticle(); p; p = p->m_systemNext)
		{
			if (p->isCulled())
				continue;
			if (glowStride > 1 && (UnsignedInt)p->getPersonality() % (UnsignedInt)glowStride != 0)
				continue;

			pos = p->getPosition();
			psize = p->getSize();

			m_fieldParticleCount += ( sys->getPriority() == AREA_EFFECT && sys->isFieldParticle() );

			//@todo lorenzen sez: use pointer arithmetic for these arrays
			personalities[pointCount] = p->getPersonality();

			posArray[pointCount].X = pos->x;
			posArray[pointCount].Y = pos->y;
			posArray[pointCount].Z = pos->z;

			sizeArray[pointCount] = psize * sizeScale;

			color = p->getColor();
			RGBAArray[pointCount].X = color->red;
			RGBAArray[pointCount].Y = color->green;
			RGBAArray[pointCount].Z = color->blue;
			RGBAArray[pointCount].W = p->getAlpha();
			if (blast)
				RGBAArray[pointCount].W = sys->isBlastReactive() ? 0.96f : 1.0f;	// 1 = W3DNukeFX, which poses its own soot. GeneralsX @feature dhaap 28/12/2026 burning gas: the alpha is its density (SoftParticlePS Blast)
			if (flameGain != 1.0f)	// GeneralsX @feature dhaap 28/12/2026 ModernFlames
			{
				Vector4 &c = RGBAArray[pointCount];
				c.X *= flameGain; c.Y *= flameGain; c.Z *= flameGain;
				if (glowStride > 0)
					{ c.Y *= 0.76f; c.Z *= 0.25f; }
				if (blast)
				{
					const Bool blue = c.Z > c.X;	// GeneralsX @bugfix dhaap 29/12/2026 black napalm burns blue
					// the stock flame fades through black; burning gas that goes dark would be a black lump, so it thins out instead
					const Real m = std::max(c.X, std::max(c.Y, c.Z));
					const Real b = std::min(1.0f, m);
					// burning at full heat whatever the stock tint (an orange tint read as cool gas: a flat orange cloud without a core)
					const Real v = 0.7f + 0.3f * b;
					if (blue)
						{ c.X = 0.75f * v; c.Y = 0.72f * v; c.Z = v; }	// blue above red tells the shader
					else
						{ c.X = v; c.Y = 0.96f * v; c.Z = 0.6f * v; }
					c.W = 0.92f * b * (2.0f - b);	// a flame is thinner than a fuel-air fireball: what burns shows through
				}
			}
			if (tinted)
			{
				RGBAArray[pointCount].X *= varTint.red; RGBAArray[pointCount].Y *= varTint.green; RGBAArray[pointCount].Z *= varTint.blue;
			}
			if (shroud != nullptr)
				shroudParticle(*shroud, *pos, sys->getShaderType(), RGBAArray[pointCount]);

			angleArray[pointCount] = (uint8)(sys->getDrawnAngle(p->getAngle(), p->getPersonality()) * 255.0f / (2.0f * PI));	// GeneralsX @feature dhaap 28/12/2026 (the particle's own angle unless a flipbook asks for more)

			if (flipCells > 0)
			{
				// the multiply scatters consecutive particles over the variants
				const Int variant = (Int)(((p->getPersonality() * 2654435761u) >> 16) % (UnsignedInt)flipVariants);
				// GeneralsX @feature dhaap 26/12/2026 neighbouring cells are blended: no stepping
				Real age = p->getAge();
				if (sys->getFlipbookPeriod() > 0.0f)
				{
					// a standing flame: licks up, burns out, starts over; dark at the turn
					age = age * (Real)p->getLifeFrames() / (sys->getFlipbookPeriod() * (0.8f + 0.4f * (Real)(p->getPersonality() % 7) / 6.0f)) + (Real)(p->getPersonality() % 13) / 13.0f;
					age -= floorf(age);
					const Real burn = std::min(1.0f, std::min(age * 7.0f, (1.0f - age) * 3.0f));
					RGBAArray[pointCount].X *= burn; RGBAArray[pointCount].Y *= burn; RGBAArray[pointCount].Z *= burn;
				}
				const Real cell = std::min((Real)(flipCells - 1), std::max(0.0f, sys->getFlipbookTime(age) * (Real)(flipCells - 1)));
				const Int first = (Int)cell;
				frameArray[pointCount] = (uint8)(variant * flipCells + first);
				blendArray[pointCount] = first < flipCells - 1 ? (uint8)((cell - (Real)first) * 255.0f) : 0;
				if (motion)
				{
					Vector3 v;
					Matrix3D::Inverse_Rotate_Vector(cameraToWorld, Vector3(p->getVelocity()->x, p->getVelocity()->y, p->getVelocity()->z), &v);
					const Real speed = sqrtf(v.X * v.X + v.Y * v.Y);
					Real a = atan2f(v.Y, v.X);
					if (a < 0.0f)
						a += 2.0f * PI;
					if (speed > 0.05f)	// at rest: its own angle
						angleArray[pointCount] = (uint8)(a * 255.0f / (2.0f * PI));
					// as long as the way it moves in most of a frame; half lengths of the rows: 0.12 to 0.8 of the sprite
					const Int row = std::clamp((Int)((0.7f * speed / std::max(psize, 0.1f) - 0.12f) * 4.4f + 0.5f), 0, 3);
					frameArray[pointCount] = (uint8)(row * 4 + (Int)(((p->getPersonality() * 2654435761u) >> 16) & 3));
					blendArray[pointCount] = 0;
				}
			}

			if (++pointCount == MAX_POINTS_PER_GROUP)
			{
				if (!canBatch)
				{
					break;
				}

				// TheSuperHackers @info The Buffer is full mid-system so draw what we have and carry on with the SAME system.
				// This prevents particles being dropped. Bank the stats first as the flush resets count to 0.
				m_onScreenParticleCount += (pointCount - startCount);
				flushParticleBatch(rinfo, pointCount);
				initializeBatch(*sys, texture);
				m_batchBlast = blast;
				startCount = 0;
			}
		}

		if (pointCount == startCount)
		{
			continue;	//this system has no particles to render
		}

		const UnsignedInt volumeParticleDepth = sys->getVolumeParticleDepth();

		// Handle drawing streak type particles.
		if ( sys->isUsingStreak() && (pointCount >= 2) )
		{
			m_streakLine->Reset_Line();

			m_streakLine->Set_Texture( texture.Peek() );
			switch( sys->getShaderType() )
			{
				case ParticleSystemInfo::ADDITIVE:
					m_streakLine->Set_Shader( ShaderClass::_PresetAdditiveSpriteShader );
					break;
				case ParticleSystemInfo::ALPHA:
					m_streakLine->Set_Shader( ShaderClass::_PresetAlphaSpriteShader );
					break;
				case ParticleSystemInfo::ALPHA_TEST:
					m_streakLine->Set_Shader( ShaderClass::_PresetATestSpriteShader );
					break;
				case ParticleSystemInfo::MULTIPLY:
					m_streakLine->Set_Shader( ShaderClass::_PresetMultiplicativeSpriteShader );
					break;
			}

			//UPDATE THE STREAK'S ARRAYS
			m_streakLine->Set_LocsWidthsColors(
				pointCount,
				m_posBuffer->Get_Array(),
				m_sizeBuffer->Get_Array(),
				m_RGBABuffer->Get_Array(),
				&personalities[0]
				);

			//WWASSERT( m_streakLine->Get_Num_Points() == pointCount );

			// This is the happy place for this!
			RGBAArray[0].X = 0;//eliminates the scissor edge on the trailing edge of the streak
			RGBAArray[0].Y = 0;
			RGBAArray[0].Z = 0;
			RGBAArray[0].W = 0;


			//RENDER STREAK!
			m_streakLine->Render( rinfo );
			m_onScreenParticleCount += (pointCount - startCount);
			pointCount = startCount;
		}
		// Handle lone streak type particles by drawing them as regular particles.
		else if (sys->isUsingStreak() && (pointCount == 1))
		{
			m_onScreenParticleCount += (pointCount - startCount);
			initializeBatch(*sys, texture);
			flushParticleBatch(rinfo, pointCount);
			startCount = 0;
		}
		// Handle volumetric type particle systems.
		else if( sys->isUsingVolumeParticles() && volumeParticleDepth > DEFAULT_VOLUME_PARTICLE_DEPTH )
		{
			m_pointGroup->Set_Texture( texture.Peek() );
			m_pointGroup->Set_Flag( PointGroupClass::TRANSFORM, true );	// transform to screen space

			switch( sys->getShaderType() )
			{
				case ParticleSystemInfo::ADDITIVE:
					m_pointGroup->Set_Shader( ShaderClass::_PresetAdditiveSpriteShader );
					break;
				case ParticleSystemInfo::ALPHA:
					m_pointGroup->Set_Shader( ShaderClass::_PresetAlphaSpriteShader );
					break;
				case ParticleSystemInfo::ALPHA_TEST:
					m_pointGroup->Set_Shader( ShaderClass::_PresetATestSpriteShader );
					break;
				case ParticleSystemInfo::MULTIPLY:
					m_pointGroup->Set_Shader( ShaderClass::_PresetMultiplicativeSpriteShader );
					break;
			}

			/// @todo Use both QUADS and TRIS for particles
			m_pointGroup->Set_Point_Mode( PointGroupClass::QUADS );
			m_pointGroup->Set_Arrays( m_posBuffer, m_RGBABuffer, nullptr, m_sizeBuffer, m_angleBuffer, nullptr, pointCount );
			m_pointGroup->Set_Billboard(sys->getParticleAlignment() == ParticleSystemInfo::PARTICLE_ALIGNMENT_BILLBOARD);

			/// @todo Support animated texture particles
			/// @todo lorenzen sez: unimplemented code wastes cpu cycles
			m_pointGroup->Set_Point_Frame( 0 );

			m_pointGroup->RenderVolumeParticle( rinfo, volumeParticleDepth);
			m_onScreenParticleCount += (pointCount - startCount);
			pointCount = startCount;
		}


		/// @todo lorenzen sez: this should be debug only:
		//add particle count to total
		m_onScreenParticleCount += (pointCount - startCount);

	/*
		// draw the wind vector for this particle system on the screen
		UnsignedInt width = TheDisplay->getWidth();
		UnsignedInt height = TheDisplay->getHeight();
		Coord3D worldStart, worldEnd;
		ICoord2D pixelStart, pixelEnd;
		sys->getPosition( &worldStart );
		worldEnd.x = Cos( sys->getWindAngle() ) * 50.0f + worldStart.x;
		worldEnd.y = Sin( sys->getWindAngle() ) * 50.0f + worldStart.y;
		worldEnd.z = worldStart.z;
		TheTacticalView->worldToScreen( &worldStart, &pixelStart );
		TheTacticalView->worldToScreen( &worldEnd, &pixelEnd );
		Color colorStart = GameMakeColor( 255, 255, 255, 255 );
		Color colorEnd = GameMakeColor( 255, 128, 128, 255 );
		TheDisplay->drawLine( pixelStart.x, pixelStart.y, pixelEnd.x, pixelEnd.y, 1.0f, colorStart, colorEnd );
	*/


	}

	// TheSuperHackers @info Flush the last batch if one is pending.
	flushParticleBatch(rinfo, pointCount);

		/// @todo lorenzen sez: this should be debug only:
	TheParticleSystemManager->setOnScreenParticleCount(m_onScreenParticleCount);

	//Draw any particles belonging to weather effects
	if (TheSnowManager)
		((W3DSnowManager *)TheSnowManager)->render(rinfo);

	//Now process screen smudges which are particles that distort the background behind them.
	if(TheSmudgeManager)
	{
		((W3DSmudgeManager *)TheSmudgeManager)->render(rinfo);
	}
}

Bool W3DParticleSystemManager::finishedBatch(const ParticleSystem& system, const RefCountPtr<TextureClass>& texture)
{
	return texture.Peek() != m_batchTexture.Peek() ||
		system.getShaderType() != m_batchShaderType ||
		system.getParticleAlignment() != m_batchParticleAlignment ||
		system.getFlipbookLog2() != m_batchFlipbookLog2 ||	// GeneralsX @feature dhaap 18/12/2026 ModernProjectiles flipbooks
		system.getShortSoftFade() != m_batchShortSoftFade;	// GeneralsX @feature dhaap 10/12/2026 ModernJetVapor
}

void W3DParticleSystemManager::initializeBatch(const ParticleSystem& system, const RefCountPtr<TextureClass>& texture)
{
	m_batchTexture = texture;
	m_batchShaderType = system.getShaderType();
	m_batchParticleAlignment = system.getParticleAlignment();
	m_batchFlipbookLog2 = system.getFlipbookLog2();	// GeneralsX @feature dhaap 18/12/2026 ModernProjectiles flipbooks
	m_batchShortSoftFade = system.getShortSoftFade();	// GeneralsX @feature dhaap 10/12/2026 ModernJetVapor
}

void W3DParticleSystemManager::flushParticleBatch(RenderInfoClass& rinfo, UnsignedInt& pointCount)
{
	if (pointCount > 0)
	{
		ShaderClass shader;
		switch (m_batchShaderType)
		{
			case ParticleSystemInfo::ADDITIVE:
				shader = ShaderClass::_PresetAdditiveSpriteShader;
				if (m_batchBlast)	// GeneralsX @feature dhaap 26/12/2026 premultiplied: SoftParticlePS Blast()
					shader.Set_Dst_Blend_Func(ShaderClass::DSTBLEND_ONE_MINUS_SRC_ALPHA);
				break;
			case ParticleSystemInfo::ALPHA:
				shader = ShaderClass::_PresetAlphaSpriteShader;
				break;
			case ParticleSystemInfo::ALPHA_TEST:
				shader = ShaderClass::_PresetATestSpriteShader;
				break;
			case ParticleSystemInfo::MULTIPLY:
				shader = ShaderClass::_PresetMultiplicativeSpriteShader;
				break;
		}

		if (m_batchParticleAlignment == ParticleSystemInfo::PARTICLE_ALIGNMENT_CONFORMING)
		{
			m_terrainParticles->setTexture(m_batchTexture.Peek());
			m_terrainParticles->setShader( shader );
			m_terrainParticles->setArrays( m_posBuffer, m_RGBABuffer, m_sizeBuffer, m_angleBuffer, pointCount );
			m_terrainParticles->setBoundingBox( m_currentBoundingBox );
			m_terrainParticles->render();
		}
		else // draw regular point group
		{
			m_pointGroup->Set_Texture(m_batchTexture.Peek());
			m_pointGroup->Set_Shader(shader);
			m_pointGroup->Set_Flag(PointGroupClass::TRANSFORM, true);
			m_pointGroup->Set_Point_Mode(PointGroupClass::QUADS);
			// GeneralsX @feature dhaap 18/12/2026 ModernProjectiles flipbooks
			m_pointGroup->Set_Frame_Row_Column_Count_Log2((unsigned char)m_batchFlipbookLog2);
			m_pointGroup->Set_Arrays(m_posBuffer, m_RGBABuffer, nullptr, m_sizeBuffer, m_angleBuffer, m_batchFlipbookLog2 > 0 ? m_frameBuffer : nullptr, pointCount);
			m_pointGroup->Set_Billboard(m_batchParticleAlignment == ParticleSystemInfo::PARTICLE_ALIGNMENT_BILLBOARD);
			m_pointGroup->Set_Point_Frame(0);
			m_pointGroup->Set_Frame_Blend(m_batchFlipbookLog2 > 0 ? m_blendBuffer->Get_Array() : nullptr);	// GeneralsX @feature dhaap 26/12/2026
			SoftParticlesClass::Set_Short_Fade(m_batchShortSoftFade != FALSE);	// GeneralsX @feature dhaap 10/12/2026 ModernJetVapor
			m_pointGroup->Render(rinfo);
			SoftParticlesClass::Set_Short_Fade(false);
			m_pointGroup->Set_Frame_Blend(nullptr);
			m_pointGroup->Set_Frame_Row_Column_Count_Log2(0);	// the volume particles share this group
		}

		pointCount = 0;
	}

	m_batchFlipbookLog2 = 0;
	m_batchTexture.Clear();
	m_batchParticleAlignment = ParticleSystemInfo::PARTICLE_ALIGNMENT_BILLBOARD;
	m_batchShaderType = ParticleSystemInfo::INVALID_SHADER;
	m_batchShortSoftFade = FALSE;	// GeneralsX @feature dhaap 10/12/2026 ModernJetVapor
}
