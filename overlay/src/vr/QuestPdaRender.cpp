// LovePad 2001 PDA 3D casing, screen compositor, map/camera viewport rendering.
#include "common.h"
#if defined(GTA_VR_WEAPONS) && (defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP)))
#include "QuestPdaInternal.h"
#include "xr_vulkan_session.h"

namespace QuestPda {
namespace detail {

uint64_t HashState(const QuestPdaUi::RenderState &s) {
	uint64_t h = 14695981039346656037ull;
	auto mix = [&](uint64_t v) { h ^= v; h *= 1099511628211ull; };
	auto mixStr = [&](const std::string &str) {
		mix(str.size());
		for(unsigned char ch : str) mix(ch);
	};
	mix((uint64_t)s.theme);
	mix((uint64_t)s.language);
	mix((uint64_t)s.activeApp);
	mix((uint64_t)s.activeTopTab);
	mix((uint64_t)s.activeSubTab);
	mix((uint64_t)s.appSubTab);
	mix((uint64_t)s.scrollOffset);
	mix((uint64_t)s.clockHours);
	mix((uint64_t)s.clockMinutes);
	mix((uint64_t)s.pinned);
	mix((uint64_t)s.locked);
	mix((uint64_t)s.homeFocus);
	mix((uint64_t)s.hasPrevNextPage);
	mix((uint64_t)s.hover.kind);
	mix((uint64_t)(s.hover.index + 16));
	mix((uint64_t)s.hasPointer);
	if(s.hasPointer) {
		mix((uint64_t)((int)s.pointerX / 2));
		mix((uint64_t)((int)s.pointerY / 2));
	}
	mix((uint64_t)s.modalOpen);
	if(s.modalOpen) {
		mix((uint64_t)s.modalFocus);
		mixStr(s.modalTitle);
		mixStr(s.modalBody);
	}
	mixStr(s.pageIndicator);
	mixStr(s.statusLine);
	mixStr(s.mapInfo);
	mix((uint64_t)(int)(s.mapZoom * 100.0f));
	mix((uint64_t)s.mapTracking);
	mix((uint64_t)s.mapAutoRotate);
	mix((uint64_t)s.mapMarkMode);
	mix((uint64_t)s.mapHasWaypoint);
	mix((uint64_t)s.musicPlaying);
	mix((uint64_t)s.musicPausedByCar);
	mix((uint64_t)s.musicShuffle);
	mix((uint64_t)(int)(s.musicVolume * 100.0f));
	mix((uint64_t)s.musicTrackScroll);
	mix((uint64_t)s.musicTrackSelected);
	mixStr(s.musicNowPlaying);
	mix((uint64_t)s.camAspect);
	mix((uint64_t)s.camFront);
	mix((uint64_t)s.camGalleryMode);
	mix((uint64_t)s.camGalleryIndex);
	mix((uint64_t)s.camGalleryCount);
	mixStr(s.camGalleryFilename);
	mix((uint64_t)(int)(s.camZoomFactor * 10.0f));
	mix((uint64_t)(int)(s.camShutterFlash * 20.0f));
	mixStr(s.camToast);
	mixStr(s.logsHeader);
	mixStr(s.netHeader);
	mix((uint64_t)s.pagerUnreadCount);
	mix((uint64_t)s.controllerDiagram);
	if(s.controllerDiagram) {
		VrControllerDiagram::RenderRequest dreq;
		dreq.controller = VrControllerProfiles::ClampControllerType(s.diagramController);
		dreq.profile = s.diagramProfile;
		dreq.legendMode = VrControllerDiagram::ClampLegendMode(s.diagramLegendMode);
		dreq.isDetectedController = s.diagramDetected;
		dreq.showHeader = true;
		mix(VrControllerDiagram::HashRequest(dreq));
	}
	mix(s.rows.size());
	for(const auto &r : s.rows) {
		mixStr(r.label);
		mixStr(r.value);
		mix((uint64_t)((r.selected ? 1 : 0) | (r.available ? 2 : 0) | (r.hasStepper ? 4 : 0)));
		mix((uint64_t)(int)(r.sliderProgress * 100.0f));
	}
	return h;
}

bool EnsureTexture() {
	if(gTexture != nil && gRaster != nil) return true;
	gRaster = RwRasterCreate(Width, Height, 32,
	                         rwRASTERTYPETEXTURE | rwRASTERFORMAT8888 | rwRASTERFORMATMIPMAP);
	if(gRaster == nil) return false;
	rw::vulkan::setRasterForceAutoMipmaps(gRaster, gScreenAntiAliasing ? 1 : 0);
	gTexture = RwTextureCreate(gRaster);
	if(gTexture == nil) {
		RwRasterDestroy(gRaster);
		gRaster = nil;
		return false;
	}
	RwTextureSetFilterMode(gTexture, gScreenAntiAliasing ? rwFILTERLINEARMIPLINEAR : rwFILTERNEAREST);
	gTextureDirty = true;
	return true;
}

void UploadPixelsIfDirty(const QuestPdaUi::RenderState &state, bool forceAnim) {
	const uint64_t hash = HashState(state);
	if(!gTextureDirty && !forceAnim && hash == gLastContentHash) return;
	if(!EnsureTexture()) return;
	QuestPdaUi::Render(state, gPixels);
	uint8_t *dst = RwRasterLock(gRaster, 0, rwRASTERLOCKWRITE | rwRASTERLOCKNOFETCH);
	if(dst != nil) {
		std::memcpy(dst, gPixels, sizeof(gPixels));
		RwRasterUnlock(gRaster);
		gLastContentHash = hash;
		gTextureDirty = false;
	}
}

CVector PlanePoint(const Plane &p, float px, float py, float depth) {
	const float scale = p.width / (float)Width;
	return p.origin
	       + p.right * ((px - (float)Width * 0.5f) * scale)
	       + p.up * (((float)Height * 0.5f - py) * scale)
	       + p.normal * depth;
}

void DrawClippedPlaneQuad(const Plane &p, float x0, float y0, float x1, float y1,
                          const Rect &clip, float u0, float v0, float u1, float v1,
                          float depth, RwRaster *raster, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
	if(x1 <= x0 || y1 <= y0) return;
	const float cx0 = std::max(x0, clip.left);
	const float cy0 = std::max(y0, clip.top);
	const float cx1 = std::min(x1, clip.right);
	const float cy1 = std::min(y1, clip.bottom);
	if(cx1 <= cx0 || cy1 <= cy0) return;

	const float invW = 1.0f / (x1 - x0);
	const float invH = 1.0f / (y1 - y0);
	const float cu0 = u0 + (u1 - u0) * ((cx0 - x0) * invW);
	const float cu1 = u0 + (u1 - u0) * ((cx1 - x0) * invW);
	const float cv0 = v0 + (v1 - v0) * ((cy0 - y0) * invH);
	const float cv1 = v0 + (v1 - v0) * ((cy1 - y0) * invH);

	const CVector pts[4] = {
		PlanePoint(p, cx0, cy0, depth),
		PlanePoint(p, cx1, cy0, depth),
		PlanePoint(p, cx1, cy1, depth),
		PlanePoint(p, cx0, cy1, depth),
	};
	const float us[4] = { cu0, cu1, cu1, cu0 };
	const float vs[4] = { cv0, cv0, cv1, cv1 };
	RwIm3DVertex verts[4]{};
	for(int i = 0; i < 4; ++i) {
		RwIm3DVertexSetPos(&verts[i], pts[i].x, pts[i].y, pts[i].z);
		RwIm3DVertexSetRGBA(&verts[i], r, g, b, a);
		RwIm3DVertexSetU(&verts[i], us[i]);
		RwIm3DVertexSetV(&verts[i], vs[i]);
	}
	RwImVertexIndex idx[6] = { 0, 1, 2, 0, 2, 3 };
	RwRenderStateSet(rwRENDERSTATETEXTURERASTER, raster);
	const uint32 flags = raster ? (rwIM3D_VERTEXXYZ | rwIM3D_VERTEXRGBA | rwIM3D_VERTEXUV)
	                            : (rwIM3D_VERTEXXYZ | rwIM3D_VERTEXRGBA);
	if(GameRender::BeginImmediate3D(verts, 4, nil, flags, GameRender::IMMEDIATE3D_DRAW_VR_HAND)) {
		GameRender::SubmitImmediate3DIndexed(rwPRIMTYPETRILIST, idx, 6);
		GameRender::EndImmediate3D();
	}
}

static void DrawClippedRotatedPlaneQuad(const Plane &p,
                                        const float xs[4], const float ys[4],
                                        const float us[4], const float vs[4],
                                        const Rect &clip, float depth, RwRaster *raster,
                                        uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
	struct PolyVert { float x, y, u, v; };
	PolyVert bufA[12], bufB[12];
	int count = 4;
	for(int i = 0; i < 4; ++i) {
		bufA[i] = { xs[i], ys[i], us[i], vs[i] };
	}
	PolyVert *src = bufA;
	PolyVert *dst = bufB;

	auto clipEdge = [&](auto insideFn, auto intersectFn) {
		int outCount = 0;
		for(int i = 0; i < count; ++i) {
			const PolyVert &curr = src[i];
			const PolyVert &prev = src[(i + count - 1) % count];
			const bool currIn = insideFn(curr);
			const bool prevIn = insideFn(prev);
			if(currIn != prevIn && outCount < 12) {
				dst[outCount++] = intersectFn(prev, curr);
			}
			if(currIn && outCount < 12) {
				dst[outCount++] = curr;
			}
		}
		count = outCount;
		std::swap(src, dst);
	};

	auto lerpVert = [](const PolyVert &p0, const PolyVert &p1, float t) -> PolyVert {
		return {
			p0.x + (p1.x - p0.x) * t,
			p0.y + (p1.y - p0.y) * t,
			p0.u + (p1.u - p0.u) * t,
			p0.v + (p1.v - p0.v) * t
		};
	};

	if(count >= 3) clipEdge([&](const PolyVert &v) { return v.x >= clip.left; },
	                        [&](const PolyVert &a0, const PolyVert &b0) {
		                        const float d = b0.x - a0.x;
		                        return lerpVert(a0, b0, std::fabs(d) > 1e-6f ? (clip.left - a0.x) / d : 0.0f);
	                        });
	if(count >= 3) clipEdge([&](const PolyVert &v) { return v.x <= clip.right; },
	                        [&](const PolyVert &a0, const PolyVert &b0) {
		                        const float d = b0.x - a0.x;
		                        return lerpVert(a0, b0, std::fabs(d) > 1e-6f ? (clip.right - a0.x) / d : 0.0f);
	                        });
	if(count >= 3) clipEdge([&](const PolyVert &v) { return v.y >= clip.top; },
	                        [&](const PolyVert &a0, const PolyVert &b0) {
		                        const float d = b0.y - a0.y;
		                        return lerpVert(a0, b0, std::fabs(d) > 1e-6f ? (clip.top - a0.y) / d : 0.0f);
	                        });
	if(count >= 3) clipEdge([&](const PolyVert &v) { return v.y <= clip.bottom; },
	                        [&](const PolyVert &a0, const PolyVert &b0) {
		                        const float d = b0.y - a0.y;
		                        return lerpVert(a0, b0, std::fabs(d) > 1e-6f ? (clip.bottom - a0.y) / d : 0.0f);
	                        });
	if(count < 3) return;

	RwIm3DVertex verts[12]{};
	for(int i = 0; i < count; ++i) {
		const CVector pt = PlanePoint(p, src[i].x, src[i].y, depth);
		RwIm3DVertexSetPos(&verts[i], pt.x, pt.y, pt.z);
		RwIm3DVertexSetRGBA(&verts[i], r, g, b, a);
		RwIm3DVertexSetU(&verts[i], src[i].u);
		RwIm3DVertexSetV(&verts[i], src[i].v);
	}
	RwImVertexIndex idx[30];
	int idxCount = 0;
	for(int i = 1; i + 1 < count; ++i) {
		idx[idxCount++] = 0;
		idx[idxCount++] = (RwImVertexIndex)i;
		idx[idxCount++] = (RwImVertexIndex)(i + 1);
	}
	RwRenderStateSet(rwRENDERSTATETEXTURERASTER, raster);
	const uint32 flags = raster ? (rwIM3D_VERTEXXYZ | rwIM3D_VERTEXRGBA | rwIM3D_VERTEXUV)
	                            : (rwIM3D_VERTEXXYZ | rwIM3D_VERTEXRGBA);
	if(GameRender::BeginImmediate3D(verts, count, nil, flags, GameRender::IMMEDIATE3D_DRAW_VR_HAND)) {
		GameRender::SubmitImmediate3DIndexed(rwPRIMTYPETRILIST, idx, idxCount);
		GameRender::EndImmediate3D();
	}
}

void RenderMapViewport(const Plane &p) {
	EnsureMapTextures();
	if(gMapTracking) {
		RecenterMapOnPlayer();
	}
	const float depth = p.width * 0.0052f;
	const Rect &vp = MapViewportRect;
	const float vpCx = (vp.left + vp.right) * 0.5f;
	const float vpCy = (vp.top + vp.bottom) * 0.5f;
	const float mapSpanPx = kMapSpanPxAt1x * gMapZoom;
	const float pxPerWorld = mapSpanPx / kMapWorldSize;
	const float mapRot = GetMapRotationRadians();
	const float rotCos = std::cos(mapRot);
	const float rotSin = std::sin(mapRot);

	auto worldToPx = [&](float wx, float wy, float &pxOut, float &pyOut) {
		const float dxW = wx - gMapCenterX;
		const float dyW = wy - gMapCenterY;
		const float mx = dxW * rotCos + dyW * rotSin;
		const float my = -dxW * rotSin + dyW * rotCos;
		pxOut = vpCx + mx * pxPerWorld;
		pyOut = vpCy - my * pxPerWorld;
	};

	// Ocean background inside viewport
	RwRenderStateSet(rwRENDERSTATEVERTEXALPHAENABLE, (void*)FALSE);
	RwRenderStateSet(rwRENDERSTATETEXTUREFILTER, (void*)rwFILTERLINEAR);
	DrawClippedPlaneQuad(p, vp.left, vp.top, vp.right, vp.bottom, vp,
	                     0, 0, 1, 1, depth, nil, 16, 42, 68, 255);

	// 3x3 map tiles spanning world [-2000, +2000]
	RwRenderStateSet(rwRENDERSTATEVERTEXALPHAENABLE, (void*)TRUE);
	const float tileWorld = kMapWorldSize / 3.0f;
	static const float kTileU[4] = { 0.0f, 1.0f, 1.0f, 0.0f };
	static const float kTileV[4] = { 0.0f, 0.0f, 1.0f, 1.0f };

	for(int row = 0; row < 3; ++row) {
		for(int col = 0; col < 3; ++col) {
			RwTexture *tex = gMapTiles[row * 3 + col];
			RwRaster *ras = tex ? RwTextureGetRaster(tex) : nil;
			if(!ras) continue;
			const float wx0 = -2000.0f + col * tileWorld;
			const float wx1 = wx0 + tileWorld;
			const float wy0 = 2000.0f - row * tileWorld;
			const float wy1 = wy0 - tileWorld;
			if(std::fabs(mapRot) < 1.0e-5f) {
				float tx0, ty0, tx1, ty1;
				worldToPx(wx0, wy0, tx0, ty0);
				worldToPx(wx1, wy1, tx1, ty1);
				DrawClippedPlaneQuad(p, tx0, ty0, tx1, ty1, vp,
				                     0.0f, 0.0f, 1.0f, 1.0f, depth, ras, 255, 255, 255, 255);
			} else {
				float xs[4], ys[4];
				worldToPx(wx0, wy0, xs[0], ys[0]);
				worldToPx(wx1, wy0, xs[1], ys[1]);
				worldToPx(wx1, wy1, xs[2], ys[2]);
				worldToPx(wx0, wy1, xs[3], ys[3]);
				DrawClippedRotatedPlaneQuad(p, xs, ys, kTileU, kTileV, vp, depth, ras, 255, 255, 255, 255);
			}
		}
	}

	// Active radar blips
	RwRenderStateSet(rwRENDERSTATEVERTEXALPHAENABLE, (void*)TRUE);
	const float blipDepth = depth;
	for(int i = 0; i < NUMRADARBLIPS; ++i) {
		const sRadarTrace &tr = CRadar::ms_RadarTrace[i];
		if(!tr.m_bInUse) continue;
		if(tr.m_eBlipDisplay != BLIP_DISPLAY_BLIP_ONLY && tr.m_eBlipDisplay != BLIP_DISPLAY_BOTH)
			continue;

		CVector worldPos = tr.m_vecPos;
		bool posOk = false;
		if(tr.m_eBlipType == BLIP_COORD || tr.m_eBlipType == BLIP_CONTACT_POINT) {
			if(tr.m_eBlipType == BLIP_CONTACT_POINT && CTheScripts::IsPlayerOnAMission()) continue;
			worldPos.x = tr.m_vec2DPos.x;
			worldPos.y = tr.m_vec2DPos.y;
			posOk = true;
		} else if(tr.m_eBlipType == BLIP_CAR) {
			if(CEntity *e = CPools::GetVehiclePool()->GetAt(tr.m_nEntityHandle)) {
				worldPos = e->GetPosition();
				posOk = true;
			}
		} else if(tr.m_eBlipType == BLIP_CHAR) {
			if(CPed *ped = CPools::GetPedPool()->GetAt(tr.m_nEntityHandle)) {
				worldPos = ped->InVehicle() && ped->m_pMyVehicle ? ped->m_pMyVehicle->GetPosition() : ped->GetPosition();
				posOk = true;
			}
		} else if(tr.m_eBlipType == BLIP_OBJECT) {
			if(CEntity *e = CPools::GetObjectPool()->GetAt(tr.m_nEntityHandle)) {
				worldPos = e->GetPosition();
				posOk = true;
			}
		}
		if(!posOk) continue;

		float bx, by;
		worldToPx(worldPos.x, worldPos.y, bx, by);
		if(bx < vp.left + 8.0f || bx > vp.right - 8.0f || by < vp.top + 8.0f || by > vp.bottom - 8.0f)
			continue;

		RwRaster *spriteRas = nil;
		if(tr.m_eRadarSprite > RADAR_SPRITE_NONE && tr.m_eRadarSprite < RADAR_SPRITE_COUNT) {
			CSprite2d *sp = CRadar::RadarSprites[tr.m_eRadarSprite];
			if(sp && sp->m_pTexture) spriteRas = RwTextureGetRaster(sp->m_pTexture);
		}
		if(spriteRas) {
			const float halfSize = (tr.m_eRadarSprite == RADAR_SPRITE_WAYPOINT) ? 12.0f : 10.0f;
			DrawClippedPlaneQuad(p, bx - halfSize, by - halfSize, bx + halfSize, by + halfSize, vp,
			                     0.0f, 0.0f, 1.0f, 1.0f, blipDepth, spriteRas, 255, 255, 255, 255);
		} else {
			uint32 col = CRadar::GetRadarTraceColour(tr.m_nColor, tr.m_bDim);
			uint8 cr = (uint8)(col >> 24), cg = (uint8)(col >> 16), cb = (uint8)(col >> 8);
			DrawClippedPlaneQuad(p, bx - 5.0f, by - 5.0f, bx + 5.0f, by + 5.0f, vp,
			                     0, 0, 1, 1, blipDepth, nil, 0, 0, 0, 255);
			DrawClippedPlaneQuad(p, bx - 4.0f, by - 4.0f, bx + 4.0f, by + 4.0f, vp,
			                     0, 0, 1, 1, blipDepth, nil, cr, cg, cb, 255);
		}
	}

	// Player position + heading arrow
	const CVector playerPos = FindPlayerCoors();
	float px, py;
	worldToPx(playerPos.x, playerPos.y, px, py);
	if(px >= vp.left + 8.0f && px <= vp.right - 8.0f && py >= vp.top + 8.0f && py <= vp.bottom - 8.0f) {
		float heading = FindPlayerHeading() - mapRot;
		const float s = std::sin(heading);
		const float co = std::cos(heading);
		auto rotPt = [&](float lx, float ly) {
			// In map pixel space, +Y is down, north (+worldY) is -Y
			const float rx = lx * co - ly * s;
			const float ry = lx * s + ly * co;
			return PlanePoint(p, px + rx, py - ry, blipDepth);
		};
		const CVector tipPt = rotPt(0.0f, 11.0f);
		const CVector leftPt = rotPt(-7.0f, -8.0f);
		const CVector rightPt = rotPt(7.0f, -8.0f);
		RwIm3DVertex tri[3]{};
		RwIm3DVertexSetPos(&tri[0], tipPt.x, tipPt.y, tipPt.z);
		RwIm3DVertexSetPos(&tri[1], leftPt.x, leftPt.y, leftPt.z);
		RwIm3DVertexSetPos(&tri[2], rightPt.x, rightPt.y, rightPt.z);
		for(int i = 0; i < 3; ++i) RwIm3DVertexSetRGBA(&tri[i], 255, 220, 40, 255);
		RwImVertexIndex idx[3] = { 0, 1, 2 };
		RwRenderStateSet(rwRENDERSTATETEXTURERASTER, nil);
		if(GameRender::BeginImmediate3D(tri, 3, nil, rwIM3D_VERTEXXYZ | rwIM3D_VERTEXRGBA,
		                                GameRender::IMMEDIATE3D_DRAW_VR_HAND)) {
			GameRender::SubmitImmediate3DIndexed(rwPRIMTYPETRILIST, idx, 3);
			GameRender::EndImmediate3D();
		}
	}
	RwRenderStateSet(rwRENDERSTATETEXTUREFILTER, (void*)rwFILTERNEAREST);
}

void PublishCameraFrame(const Plane &p) {
	// Position active camera lens just outside the back or front face of the PDA
	const CVector camPos = gCamFront
		? (p.origin + p.normal * (p.width * 0.08f))
		: (p.origin - p.normal * (p.width * 0.08f));
	const CVector camRight = gCamFront ? (p.right * (-1.0f)) : p.right;
	const CVector camUp = p.up;
	const CVector camFwd = gCamFront ? p.normal : (p.normal * (-1.0f));
	const float baseFov = 58.0f * kDegToRad;
	const float fov = 2.0f * std::atan(std::tan(baseFov * 0.5f) / std::clamp(gCamZoom, 1.0f, 4.0f));
	const float aspect = CameraAspectRatio(gCamAspect);
	rw::vulkan::setPdaCameraFrame(&camPos.x, &camRight.x, &camUp.x, &camFwd.x, fov, aspect);
}

void RenderCameraViewport(const Plane &p) {
	if(gCamGalleryMode) {
		RwRaster *photoRas = GetCameraGalleryRaster();
		const Rect sub = CameraSubRect(Aspect16x9);
		const float depth = p.width * 0.0052f;
		RwRenderStateSet(rwRENDERSTATEVERTEXALPHAENABLE, (void*)FALSE);
		RwRenderStateSet(rwRENDERSTATETEXTUREFILTER, (void*)rwFILTERLINEAR);
		if(photoRas) {
			DrawClippedPlaneQuad(p, sub.left, sub.top, sub.right, sub.bottom, sub,
			                     0.0f, 0.0f, 1.0f, 1.0f, depth, photoRas, 255, 255, 255, 255);
		} else {
			DrawClippedPlaneQuad(p, sub.left, sub.top, sub.right, sub.bottom, sub,
			                     0, 0, 1, 1, depth, nil, 16, 20, 18, 255);
		}
		RwRenderStateSet(rwRENDERSTATETEXTUREFILTER, (void*)rwFILTERNEAREST);
		return;
	}
	PublishCameraFrame(p);

	RwRaster *camRas = rw::vulkan::getPdaCameraRaster();
	const Rect sub = CameraSubRect(gCamAspect);
	const float depth = p.width * 0.0052f;
	const float u0 = gCamFront ? 1.0f : 0.0f;
	const float u1 = gCamFront ? 0.0f : 1.0f;
	RwRenderStateSet(rwRENDERSTATEVERTEXALPHAENABLE, (void*)FALSE);
	RwRenderStateSet(rwRENDERSTATETEXTUREFILTER, (void*)rwFILTERLINEAR);
	if(camRas) {
		DrawClippedPlaneQuad(p, sub.left, sub.top, sub.right, sub.bottom, sub,
		                     u0, 0.0f, u1, 1.0f, depth, camRas, 255, 255, 255, 255);
	} else {
		DrawClippedPlaneQuad(p, sub.left, sub.top, sub.right, sub.bottom, sub,
		                     0, 0, 1, 1, depth, nil, 18, 24, 22, 255);
	}
	RwRenderStateSet(rwRENDERSTATETEXTUREFILTER, (void*)rwFILTERNEAREST);
}

bool IsBezelButtonHighlighted(int role, float vx, float vy, const Palette &pal, Color &overrideOut) {
	if(role != 2 || vy > -0.31f) return false;
	auto matchHit = [&](HitTarget::Kind k) {
		return gHover.kind == k;
	};
	if(vx < -0.38f) {
		if(matchHit(HitTarget::BezelBack)) { overrideOut = pal.laserEnd; return true; }
	} else if(vx < -0.25f) {
		if(matchHit(HitTarget::BezelPrevPage)) { overrideOut = pal.laserEnd; return true; }
	} else if(vx > 0.38f) {
		if(gLockMode || matchHit(HitTarget::BezelLock)) { overrideOut = pal.laserEnd; return true; }
	} else if(vx > 0.25f) {
		if(matchHit(HitTarget::BezelNextPage)) { overrideOut = pal.laserEnd; return true; }
	}
	return false;
}

void RenderBlenderCasing(const Plane &p, const Palette &pal, bool showResizeHighlight) {
	static std::vector<RwIm3DVertex> verts;
	static std::vector<RwImVertexIndex> idx;
	verts.resize(QuestPdaMesh::VertexCount);
	idx.resize(QuestPdaMesh::IndexCount);

	const Color metallic = { 172, 178, 184 };
	const bool resizeActive = showResizeHighlight && ((gGrab.active && gGrab.resizing) || gHover.kind == HitTarget::BezelResize);
	const bool homeActive = (gActiveApp == AppHome || gHover.kind == HitTarget::BezelHome);
	const Color roleColors[5] = {
		pal.bezelOuter,
		pal.bezelInner,
		pal.bezelAccent,
		homeActive ? pal.laserEnd : metallic,
		resizeActive ? pal.laserEnd : pal.bezelAccent,
	};

	const float s = p.width;
	for(int i = 0; i < QuestPdaMesh::VertexCount; ++i) {
		const auto &src = QuestPdaMesh::kVertices[i];
		const CVector pos = p.origin + p.right * (src.x * s) + p.up * (src.y * s) + p.normal * (src.z * s);
		Color base = roleColors[src.role < 5 ? src.role : 0];
		Color btnOverride{};
		if(IsBezelButtonHighlighted(src.role, src.x, src.y, pal, btnOverride)) {
			base = btnOverride;
		}
		const float sh = (float)src.shade / 255.0f;
		RwIm3DVertex v{};
		RwIm3DVertexSetPos(&v, pos.x, pos.y, pos.z);
		RwIm3DVertexSetRGBA(&v,
		                    (uint8_t)std::min(255, (int)(base.r * sh)),
		                    (uint8_t)std::min(255, (int)(base.g * sh)),
		                    (uint8_t)std::min(255, (int)(base.b * sh)),
		                    255);
		verts[i] = v;
	}
	for(int i = 0; i < QuestPdaMesh::IndexCount; ++i) {
		idx[i] = (RwImVertexIndex)QuestPdaMesh::kIndices[i];
	}

	if(GameRender::BeginImmediate3D(verts.data(), verts.size(), nil,
	                                rwIM3D_VERTEXXYZ | rwIM3D_VERTEXRGBA,
	                                GameRender::IMMEDIATE3D_DRAW_VR_HAND)) {
		GameRender::SubmitImmediate3DIndexed(rwPRIMTYPETRILIST, idx.data(), idx.size());
		GameRender::EndImmediate3D();
	}
}

void RenderPoweredOffScreen(const Plane &p, const Palette &pal) {
	const float z = p.width * 0.0045f;
	const CVector pts[4] = {
		PlanePoint(p, 0.0f, 0.0f, z),
		PlanePoint(p, (float)Width, 0.0f, z),
		PlanePoint(p, (float)Width, (float)Height, z),
		PlanePoint(p, 0.0f, (float)Height, z),
	};
	RwIm3DVertex verts[4]{};
	for(int i = 0; i < 4; ++i) {
		RwIm3DVertexSetPos(&verts[i], pts[i].x, pts[i].y, pts[i].z);
		RwIm3DVertexSetRGBA(&verts[i], (uint8_t)(pal.bg.r / 3), (uint8_t)(pal.bg.g / 3), (uint8_t)(pal.bg.b / 3), 255);
	}
	RwImVertexIndex idx[6] = { 0, 1, 2, 0, 2, 3 };
	if(GameRender::BeginImmediate3D(verts, 4, nil,
	                                rwIM3D_VERTEXXYZ | rwIM3D_VERTEXRGBA,
	                                GameRender::IMMEDIATE3D_DRAW_VR_HAND)) {
		GameRender::SubmitImmediate3DIndexed(rwPRIMTYPETRILIST, idx, 6);
		GameRender::EndImmediate3D();
	}
}

void RenderCompositorUnderlayHole(const Plane &p) {
	// Punch a depth-writing RGBA=(0,0,0,0) window into the 3D scene at the exact
	// OpenXR compositor underlay quad plane. Closer 3D hands, fingers, laser rays,
	// and world geometry pass the Z-test and write alpha=1 on top of this hole so
	// they cleanly occlude the crisp OpenXR LovePad 2001 quad layer.
	const float z = p.width * 0.0052f;
	const CVector pts[4] = {
		PlanePoint(p, 0.0f, 0.0f, z),
		PlanePoint(p, (float)Width, 0.0f, z),
		PlanePoint(p, (float)Width, (float)Height, z),
		PlanePoint(p, 0.0f, (float)Height, z),
	};
	RwIm3DVertex verts[4]{};
	for(int i = 0; i < 4; ++i) {
		RwIm3DVertexSetPos(&verts[i], pts[i].x, pts[i].y, pts[i].z);
		RwIm3DVertexSetRGBA(&verts[i], 0, 0, 0, 255);
	}
	RwImVertexIndex idx[6] = { 0, 1, 2, 0, 2, 3 };
	void *oldSrc = nil, *oldDst = nil;
	RwRenderStateGet(rwRENDERSTATESRCBLEND, &oldSrc);
	RwRenderStateGet(rwRENDERSTATEDESTBLEND, &oldDst);
	RwRenderStateSet(rwRENDERSTATETEXTURERASTER, nil);
	RwRenderStateSet(rwRENDERSTATEZTESTENABLE, (void*)TRUE);
	RwRenderStateSet(rwRENDERSTATEZWRITEENABLE, (void*)TRUE);
	RwRenderStateSet(rwRENDERSTATEVERTEXALPHAENABLE, (void*)TRUE);
	RwRenderStateSet(rwRENDERSTATESRCBLEND, (void*)rwBLENDZERO);
	RwRenderStateSet(rwRENDERSTATEDESTBLEND, (void*)rwBLENDZERO);
	if(GameRender::BeginImmediate3D(verts, 4, nil,
	                                rwIM3D_VERTEXXYZ | rwIM3D_VERTEXRGBA,
	                                GameRender::IMMEDIATE3D_DRAW_VR_HAND)) {
		GameRender::SubmitImmediate3DIndexed(rwPRIMTYPETRILIST, idx, 6);
		GameRender::EndImmediate3D();
	}
	RwRenderStateSet(rwRENDERSTATESRCBLEND, oldSrc);
	RwRenderStateSet(rwRENDERSTATEDESTBLEND, oldDst);
	RwRenderStateSet(rwRENDERSTATEVERTEXALPHAENABLE, (void*)FALSE);
}

void RenderScreenQuad(const Plane &p, bool alphaBlend) {
	if(gTexture == nil || gRaster == nil) return;
	const float z = p.width * 0.0052f;
	const CVector pts[4] = {
		PlanePoint(p, 0.0f, 0.0f, z),
		PlanePoint(p, (float)Width, 0.0f, z),
		PlanePoint(p, (float)Width, (float)Height, z),
		PlanePoint(p, 0.0f, (float)Height, z),
	};
	const float us[4] = { 0.0f, 1.0f, 1.0f, 0.0f };
	const float vs[4] = { 0.0f, 0.0f, 1.0f, 1.0f };

	RwIm3DVertex verts[4]{};
	for(int i = 0; i < 4; ++i) {
		RwIm3DVertexSetPos(&verts[i], pts[i].x, pts[i].y, pts[i].z);
		RwIm3DVertexSetRGBA(&verts[i], 255, 255, 255, 255);
		RwIm3DVertexSetU(&verts[i], us[i]);
		RwIm3DVertexSetV(&verts[i], vs[i]);
	}
	RwImVertexIndex idx[6] = { 0, 1, 2, 0, 2, 3 };

	const RwTextureFilterMode screenFilter =
		gScreenAntiAliasing ? rwFILTERLINEARMIPLINEAR : rwFILTERNEAREST;
	RwRenderStateSet(rwRENDERSTATETEXTUREFILTER, (void*)(intptr_t)screenFilter);
	RwRenderStateSet(rwRENDERSTATEVERTEXALPHAENABLE, (void*)(intptr_t)(alphaBlend ? TRUE : FALSE));
	RwRenderStateSet(rwRENDERSTATETEXTURERASTER, gRaster);
	if(GameRender::BeginImmediate3D(verts, 4, nil,
	                                rwIM3D_VERTEXXYZ | rwIM3D_VERTEXRGBA | rwIM3D_VERTEXUV,
	                                GameRender::IMMEDIATE3D_DRAW_VR_HAND)) {
		GameRender::SubmitImmediate3DIndexed(rwPRIMTYPETRILIST, idx, 6);
		GameRender::EndImmediate3D();
	}
	RwRenderStateSet(rwRENDERSTATETEXTUREFILTER, (void*)(intptr_t)rwFILTERNEAREST);
}


} // namespace detail

using namespace detail;

void Render() {
	LoadSettings();
	const Palette &pal = GetPalette(gTheme);
	const int32 oldScopeRole = rw::vulkan::setPhysicalScopeDrawRole(1);

	const RwRenderState states[7] = {
		rwRENDERSTATETEXTURERASTER,
		rwRENDERSTATEVERTEXALPHAENABLE,
		rwRENDERSTATEZTESTENABLE,
		rwRENDERSTATEZWRITEENABLE,
		rwRENDERSTATECULLMODE,
		rwRENDERSTATETEXTUREFILTER,
		rwRENDERSTATETEXTUREADDRESS
	};
	void *old[7] = {};
	for(int i = 0; i < 7; ++i) RwRenderStateGet(states[i], &old[i]);

	RwRenderStateSet(rwRENDERSTATETEXTURERASTER, nil);
	RwRenderStateSet(rwRENDERSTATEVERTEXALPHAENABLE, (void*)FALSE);
	RwRenderStateSet(rwRENDERSTATEZTESTENABLE, (void*)TRUE);
	RwRenderStateSet(rwRENDERSTATEZWRITEENABLE, (void*)TRUE);
	RwRenderStateSet(rwRENDERSTATECULLMODE, (void*)rwCULLMODECULLNONE);
	RwRenderStateSet(rwRENDERSTATETEXTUREFILTER, (void*)rwFILTERNEAREST);
	RwRenderStateSet(rwRENDERSTATETEXTUREADDRESS, (void*)rwTEXTUREADDRESSCLAMP);

	// 1. Holstered LovePad 2001 on torso/waist
	if(gHeldHand < 0 && gHolsterSlot != HolsterOff && gHolsterVisible) {
		Plane holsterPlane;
		if(BuildHolsterPlane(holsterPlane)) {
			RenderBlenderCasing(holsterPlane, pal, false);
			RenderPoweredOffScreen(holsterPlane, pal);
		}
	}

	// 2. Active LovePad 2001 (Handheld or Floating)
	bool submittedCompositorQuad = false;
	Plane p;
	if(BuildPlane(p)) {
		SyncTabsWithMenuPage();
	if(gActiveApp == AppMap && gMapTracking) {
		RecenterMapOnPlayer();
	}

		QuestPdaUi::RenderState ui;
		ui.theme = gTheme;
		ui.language = FrontEndMenuManager.m_PrefsLanguage;
		ui.activeApp = gActiveApp;
		ui.activeTopTab = gActiveTopTab;
		ui.activeSubTab = gActiveSubTab;
		ui.clockHours = CClock::ms_nGameClockHours;
		ui.clockMinutes = CClock::ms_nGameClockMinutes;
		ui.pinned = gAnchor.pinned;
		ui.locked = gLockMode;
		ui.laserActive = gLaserActive;
		ui.hasPointer = gHasPointer;
		ui.pointerX = gPointerX;
		ui.pointerY = gPointerY;
		ui.hover = gHover;
		ui.homeFocus = gHomeFocus;
		ui.statusLine = gNotice;

		if(gModal != ModalNone) {
			ui.modalOpen = true;
			ui.modalFocus = gModalFocus;
			if(gModal == ModalNewGame) {
				ui.modalTitle = "NEW GAME";
				ui.modalBody = "START A NEW GAME?";
			} else if(gModal == ModalLoadSlot) {
				ui.modalTitle = "LOAD GAME";
				ui.modalBody = gModalSlot == AUTOSAVE_SLOT ? "LOAD AUTOSAVE?" : ("LOAD SLOT " + std::to_string(gModalSlot + 1) + "?");
			} else if(gModal == ModalSaveSlot) {
				ui.modalTitle = "SAVE GAME";
				const bool isEmpty = (gModalSlot >= 0 && gModalSlot < SLOT_COUNT && Slots[gModalSlot + 1] == SLOT_EMPTY);
				ui.modalBody = (isEmpty ? "SAVE TO SLOT " : "OVERWRITE SLOT ") + std::to_string(gModalSlot + 1) + "?";
			} else if(gModal == ModalDeleteSlot) {
				ui.modalTitle = "DELETE SAVE";
				ui.modalBody = "DELETE SLOT " + std::to_string(gModalSlot + 1) + "?";
			} else if(gModal == ModalDeleteInputProfile) {
				ui.modalTitle = "DELETE INPUT PROFILE";
				ui.modalBody = std::string("DELETE ") + androidgame::VrControlsActiveProfileName() + "?";
			} else if(gModal == ModalDeletePhoto) {
				ui.modalTitle = "DELETE PHOTO";
				ui.modalBody = "DELETE THIS CAPTURED PHOTO?";
			}
		}

		if(gActiveApp == AppGame) {
			ui.appSubTab = gGameTab;
			ui.scrollOffset = gGameScroll;
			ui.hasPrevNextPage = ((int)gGameEntries.size() > AppRowsVisible);
			for(int i = 0; i < (int)gGameEntries.size(); ++i) {
				const auto &ge = gGameEntries[i];
				ui.rows.push_back({ ge.label, ge.value, gLockMode && i == gGameSelection, ge.available, false, -1.0f });
			}
		} else if(gActiveApp == AppMap) {
			ui.mapZoom = MapZoomToNormalized(gMapZoom);
			ui.mapTracking = gMapTracking;
			ui.mapAutoRotate = gMapAutoRotate;
			ui.mapMarkMode = gMapMarkMode;
			ui.mapHasWaypoint = HasMapWaypoint();
			ui.hasPrevNextPage = true;
			char infoBuf[48];
			std::snprintf(infoBuf, sizeof(infoBuf), "ZOOM %.1fX", gMapZoom);
			ui.mapInfo = infoBuf;
		} else if(gActiveApp == AppMusic) {
			ui.appSubTab = gMusicTab;
			ui.musicPlaying = QuestPortableAudio::IsPlaying();
			ui.musicPausedByCar = QuestPortableAudio::IsPausedByCarRadio();
			ui.musicShuffle = QuestPortableAudio::IsShuffle();
			ui.musicVolume = (float)QuestPortableAudio::GetVolume() / 100.0f;
			ui.musicSelectedStation = QuestPortableAudio::ActiveRadioStation();
			ui.musicNowPlaying = QuestPortableAudio::NowPlayingTitle();
			ui.musicTrackProgress = QuestPortableAudio::TrackProgress();
			if(gMusicTab == 0) {
				const int curSt = QuestPortableAudio::ActiveRadioStation();
				const bool radioPlaying = QuestPortableAudio::IsPlaying() &&
					QuestPortableAudio::ActiveSource() == QuestPortableAudioCore::SourceRadio;
				for(int st = 0; st < QuestPortableAudio::StationCount; ++st) {
					std::string val;
					if(radioPlaying && curSt == st) {
						val = ui.musicPausedByCar ? "PAUSED BY CAR RADIO" : "PLAYING";
					}
					const bool sel = (radioPlaying && curSt == st) || (gLockMode && st == gMusicRadioSelection);
					ui.rows.push_back({ QuestPortableAudio::StationName(st), val, sel, true, false, -1.0f });
				}
			} else {
				const auto &tracks = QuestPortableAudio::Tracks();
				ui.musicTracks.reserve(tracks.size());
				for(const auto &t : tracks) ui.musicTracks.push_back(t.title);
				ui.hasPrevNextPage = ((int)tracks.size() > Mp3RowsVisible);
				ui.musicTrackScroll = gMusicMp3Scroll;
				ui.musicTrackSelected = gLockMode ? gMusicMp3Selection : QuestPortableAudio::ActiveMp3TrackIndex();
				const auto &vis = QuestPortableAudio::Visualizer();
				for(int b = 0; b < 16; ++b) {
					for(int r = 0; r < 10; ++r) {
						ui.visualizerDots[b][r] = vis.dots[b][r];
					}
				}
			}
		} else if(gActiveApp == AppCamera) {
			ui.camAspect = gCamAspect;
			ui.camFront = gCamFront;
			ui.camGalleryMode = gCamGalleryMode;
			ui.camGalleryIndex = gCamGalleryIndex;
			ui.camGalleryCount = (int)gCamGalleryFiles.size();
			if(gCamGalleryMode && gCamGalleryIndex >= 0 && gCamGalleryIndex < (int)gCamGalleryFiles.size()) {
				ui.camGalleryFilename = std::filesystem::path(gCamGalleryFiles[gCamGalleryIndex]).filename().string();
			}
			ui.camZoomFactor = gCamZoom;
			ui.camZoomNormalized = (gCamZoom - 1.0f) / 3.0f;
			ui.camShutterFlash = gCamFlash;
			ui.camToast = gCamToast;
			ui.hasPrevNextPage = true;
		} else if(gActiveApp == AppLogs) {
			ui.appSubTab = gLogsTab;
			ui.scrollOffset = gLogsScroll;
			ui.logsHeader = gLogsHeader;
			ui.pagerUnreadCount = QuestPagerInbox::Instance().UnreadCount();
			ui.rows = gLogsRows;
			const int visCap = (gLogsTab == 0 && !gLogsHeader.empty()) ? (AppRowsVisible - 1) : AppRowsVisible;
			ui.hasPrevNextPage = ((int)gLogsRows.size() > visCap);
		} else if(gActiveApp == AppNet) {
			RefreshNetRows();
			ui.appSubTab = gNetTab;
			ui.scrollOffset = gNetScroll;
			ui.netHeader = gNetHeader;
			ui.rows = gNetRows;
			const int visCap = !gNetHeader.empty() ? (AppRowsVisible - 1) : AppRowsVisible;
			ui.hasPrevNextPage = ((int)gNetRows.size() > visCap);
		} else if(gActiveApp == AppSettings) {
			QuestNativeSettings::Page nativePage;
			androidgame::VrCollectPdaSettingsPage(nativePage);
			ui.scrollOffset = gScrollOffset;
			ui.pageHeading = nativePage.heading;
			ui.controllerDiagram = nativePage.controllerDiagram;
			ui.diagramController = nativePage.diagramController;
			ui.diagramLegendMode = nativePage.diagramLegendMode;
			ui.diagramDetected = nativePage.diagramDetected;
			ui.diagramProfile = nativePage.diagramProfile;
			if(!nativePage.rows.empty() && !nativePage.notes.empty()) {
				ui.statusLine = nativePage.notes.front();
			}
			if(!ui.controllerDiagram) {
				std::vector<int> sourceIndices;
				bool stepperFlags[RowsVisible] = {};
				BuildRowViews(nativePage, ui.rows, sourceIndices, stepperFlags);
			}

			int curPg = 0, totPg = 0;
			if(androidgame::VrPdaCanCyclePage(&curPg, &totPg)) {
				ui.hasPrevNextPage = true;
				char pbuf[32];
				std::snprintf(pbuf, sizeof(pbuf), "PAGE %d OF %d", curPg, totPg);
				ui.pageIndicator = pbuf;
			} else if((int)ui.rows.size() > RowsVisible) {
				ui.hasPrevNextPage = true;
			}
		}

		const double now = Now();
		const bool animateVis = (gActiveApp == AppMusic && gMusicTab == 1 && (now - gLastVisUpload) >= 0.033);
		const bool animateCam = (gActiveApp == AppCamera && gCamFlash > 0.0f);
		if(animateVis) gLastVisUpload = now;

		UploadPixelsIfDirty(ui, animateVis || animateCam);

		RenderBlenderCasing(p, pal, gHeldHand < 0);

		// Draw 2D screen viewports and HUD overlay at a shared glass plane depth with
		// depth-write disabled so layered elements render in strict painter's order
		// without Z-fighting at handheld or floating scales.
		RwRenderStateSet(rwRENDERSTATEZWRITEENABLE, (void*)FALSE);
		if(gActiveApp == AppMap) {
			RenderMapViewport(p);
		} else if(gActiveApp == AppCamera) {
			RenderCameraViewport(p);
		}

		const bool needsAlphaCutout = (gActiveApp == AppMap || gActiveApp == AppCamera || ui.modalOpen);
		// Promote crisp opaque text-app screens to a dedicated OpenXR compositor quad
		// layer when supported so LovePad text bypasses SGSR2/foveation resampling.
		// Live GPU viewports (Map / Camera viewfinder) continue compositing in-world.
		if(!needsAlphaCutout && xrvk::getPdaCompositorLayerEnabled() &&
		   xrvk::isPdaCompositorLayerSupported()){
			const CVector screenOrigin = p.origin + p.normal * (p.width * 0.0052f);
			const float worldPos[3] = { screenOrigin.x, screenOrigin.y, screenOrigin.z };
			const float worldR[3] = { p.right.x, p.right.y, p.right.z };
			const float worldU[3] = { p.up.x, p.up.y, p.up.z };
			const float worldN[3] = { p.normal.x, p.normal.y, p.normal.z };
			float playPos[3], pr[3], pu[3], pn[3];
			if(rw::vulkan::firstPersonWorldPositionToPlay(worldPos, playPos) &&
			   rw::vulkan::firstPersonWorldVectorToPlay(worldR, pr) &&
			   rw::vulkan::firstPersonWorldVectorToPlay(worldU, pu) &&
			   rw::vulkan::firstPersonWorldVectorToPlay(worldN, pn)){
				auto norm3 = [](float v[3]) {
					const float l = std::sqrt(v[0]*v[0] + v[1]*v[1] + v[2]*v[2]);
					if(l > 1e-6f){ v[0] /= l; v[1] /= l; v[2] /= l; }
				};
				norm3(pr);
				norm3(pu);
				// Re-orthogonalize pn = pr x pu so the basis is strictly right-handed.
				pn[0] = pr[1]*pu[2] - pr[2]*pu[1];
				pn[1] = pr[2]*pu[0] - pr[0]*pu[2];
				pn[2] = pr[0]*pu[1] - pr[1]*pu[0];
				norm3(pn);
				// Extract unit quaternion from rotation matrix M = [pr, pu, pn].
				const float m00 = pr[0], m01 = pu[0], m02 = pn[0];
				const float m10 = pr[1], m11 = pu[1], m12 = pn[1];
				const float m20 = pr[2], m21 = pu[2], m22 = pn[2];
				float q[4];
				const float tr = m00 + m11 + m22;
				if(tr > 0.0f){
					const float s = std::sqrt(tr + 1.0f) * 2.0f;
					q[3] = 0.25f * s;
					q[0] = (m21 - m12) / s;
					q[1] = (m02 - m20) / s;
					q[2] = (m10 - m01) / s;
				}else if(m00 > m11 && m00 > m22){
					const float s = std::sqrt(1.0f + m00 - m11 - m22) * 2.0f;
					q[3] = (m21 - m12) / s;
					q[0] = 0.25f * s;
					q[1] = (m01 + m10) / s;
					q[2] = (m02 + m20) / s;
				}else if(m11 > m22){
					const float s = std::sqrt(1.0f + m11 - m00 - m22) * 2.0f;
					q[3] = (m02 - m20) / s;
					q[0] = (m01 + m10) / s;
					q[1] = 0.25f * s;
					q[2] = (m12 + m21) / s;
				}else{
					const float s = std::sqrt(1.0f + m22 - m00 - m11) * 2.0f;
					q[3] = (m10 - m01) / s;
					q[0] = (m02 + m20) / s;
					q[1] = (m12 + m21) / s;
					q[2] = 0.25f * s;
				}
				const float widthM = p.width;
				const float heightM = p.width * (static_cast<float>(Height) / static_cast<float>(Width));
				xrvk::setPdaCompositorQuad(gPixels, Width, Height, playPos, q, widthM, heightM);
				submittedCompositorQuad = true;
			}
		}
		if(!submittedCompositorQuad)
			RenderScreenQuad(p, needsAlphaCutout);
		else
			RenderCompositorUnderlayHole(p);
		RwRenderStateSet(rwRENDERSTATEZWRITEENABLE, (void*)TRUE);

		// Laser pointer rays
		if(gLaserActive) {
			RwRenderStateSet(rwRENDERSTATEVERTEXALPHAENABLE, (void*)FALSE);
			RwRenderStateSet(rwRENDERSTATETEXTURERASTER, nil);
			RwIm3DVertex rays[4]{};
			int rayCount = 0;
			for(int hand = 0; hand < 2; ++hand) {
				if(gHeldHand == hand || !(gInteractingHands & (1u << hand))) continue;
				CVector from, dir;
				if(!GetHandWorldPose(hand, false, from, dir)) continue;
				CVector tip;
				if(IsPointingHand(hand) && OculusVR::GetTrackedIndexTip(hand, &tip))
					from = tip;
				const CVector delta = from - p.origin;
				float px = 0.0f, py = 0.0f, t = 0.0f;
				CVector end;
				if(Intersect(DotProduct(delta, p.right), DotProduct(delta, p.up), DotProduct(delta, p.normal),
				             DotProduct(dir, p.right), DotProduct(dir, p.up), DotProduct(dir, p.normal),
				             p.width, px, py, t, true)) {
					end = PlanePoint(p, px, py, p.width * 0.008f);
				} else if(gGrab.active && gGrab.viaRay && gGrab.hand == hand) {
					end = from + dir * gGrab.rayDist;
				} else {
					continue;
				}
				RwIm3DVertexSetPos(&rays[rayCount], from.x, from.y, from.z);
				RwIm3DVertexSetRGBA(&rays[rayCount], pal.laserStart.r, pal.laserStart.g, pal.laserStart.b, 255);
				++rayCount;
				RwIm3DVertexSetPos(&rays[rayCount], end.x, end.y, end.z);
				RwIm3DVertexSetRGBA(&rays[rayCount], pal.laserEnd.r, pal.laserEnd.g, pal.laserEnd.b, 255);
				++rayCount;
			}
			if(rayCount > 0 && GameRender::BeginImmediate3D(rays, rayCount, nil,
			                                                rwIM3D_VERTEXXYZ | rwIM3D_VERTEXRGBA,
			                                                GameRender::IMMEDIATE3D_DRAW_LINES)) {
				for(int i = 0; i < rayCount; i += 2) GameRender::SubmitImmediate3DLine(i, i + 1);
				GameRender::EndImmediate3D();
			}
		}
	}

	rw::vulkan::setPdaUnderlayActive(submittedCompositorQuad ? 1 : 0);
	if(!submittedCompositorQuad)
		xrvk::clearPdaCompositorQuad();

	for(int i = 0; i < 7; ++i) RwRenderStateSet(states[i], old[i]);
	rw::vulkan::setPhysicalScopeDrawRole(oldScopeRole);
}


} // namespace QuestPda
#endif
