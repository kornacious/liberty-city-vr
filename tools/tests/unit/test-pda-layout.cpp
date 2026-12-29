#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>
#include "../../../overlay/src/skel/android/QuestSettingsMenu.h"
#include "../../../overlay/src/vr/QuestPdaLayout.h"
#include "../../../overlay/src/vr/QuestPdaUi.h"
#include "../../../overlay/src/vr/QuestPdaMesh.h"

int main() {
	using namespace QuestPdaLayout;

	// 1. Verify PageId constants stay in lockstep with QuestSettingsMenu.h
	static_assert(static_cast<int>(PageSettings) == static_cast<int>(VR_MENU_PAGE_SETTINGS), "PageSettings mismatch");
	static_assert(static_cast<int>(PageGraphics) == static_cast<int>(VR_MENU_PAGE_GRAPHICS), "PageGraphics mismatch");
	static_assert(static_cast<int>(PageRadio) == static_cast<int>(VR_MENU_PAGE_RADIO), "PageRadio mismatch");
	static_assert(static_cast<int>(PageCheats) == static_cast<int>(VR_MENU_PAGE_CHEATS), "PageCheats mismatch");
	static_assert(static_cast<int>(PageAudio) == static_cast<int>(VR_MENU_PAGE_AUDIO), "PageAudio mismatch");
	static_assert(static_cast<int>(PageTriPack) == static_cast<int>(VR_MENU_PAGE_TRI_PACK), "PageTriPack mismatch");
	static_assert(static_cast<int>(PagePda) == static_cast<int>(VR_MENU_PAGE_PDA), "PagePda mismatch");
	static_assert(static_cast<int>(PageControllerDiagram) == static_cast<int>(VR_MENU_PAGE_CONTROLLER_DIAGRAM), "PageControllerDiagram mismatch");
	static_assert(static_cast<int>(PagePerformance) == static_cast<int>(VR_MENU_PAGE_PERFORMANCE), "PagePerformance mismatch");
	static_assert(static_cast<int>(PageDiagnostics) == static_cast<int>(VR_MENU_PAGE_DIAGNOSTICS), "PageDiagnostics mismatch");

	// Every non-root settings page must map to one of the 8 top tabs.
	for(int page = VR_MENU_PAGE_GRAPHICS; page <= VR_MENU_PAGE_DIAGNOSTICS; ++page) {
		int t = -1, s = -1;
		assert(FindTabForPage(page, t, s));
		assert(t >= 0 && t < TopTabCount);
		assert(s >= 0 && s < GetTopTabs()[t].subTabCount);
	}

	// 2. Verify hit-testing of title bar, tabs, rows, steppers, scrollbar, and bezel
	bool steppers[RowsVisible] = { true, false, true, false, false, false, false, false, false };
	auto hBack = HitTest(585.0f, 16.0f, 0, 5, steppers);
	assert(hBack.kind == HitTarget::Back);
	auto hPin = HitTest(654.0f, 16.0f, 0, 5, steppers);
	assert(hPin.kind == HitTarget::Pin);
	auto hCtr = HitTest(714.0f, 16.0f, 0, 5, steppers);
	assert(hCtr.kind == HitTarget::Recenter);
	auto hClose = HitTest(770.0f, 16.0f, 0, 5, steppers);
	assert(hClose.kind == HitTarget::Close);

	const Rect tab3 = TopTabRect(3);
	auto hTab = HitTest((tab3.left + tab3.right) * 0.5f, (tab3.top + tab3.bottom) * 0.5f, 0, 5, steppers);
	assert(hTab.kind == HitTarget::TopTab && hTab.index == 3);

	const Rect sub2 = SubTabRect(2, GetTopTabs()[0].subTabCount);
	auto hSub = HitTest((sub2.left + sub2.right) * 0.5f, (sub2.top + sub2.bottom) * 0.5f, 0, 5, steppers);
	assert(hSub.kind == HitTarget::SubTab && hSub.index == 2);

	// Row 0 has stepper: body, dec, inc
	const Rect r0 = RowRect(0);
	const Rect r0Dec = RowDecRect(0);
	const Rect r0Inc = RowIncRect(0);
	auto hBody = HitTest(r0.left + 40.0f, (r0.top + r0.bottom) * 0.5f, 0, 5, steppers);
	assert(hBody.kind == HitTarget::RowBody && hBody.index == 0);
	auto hDec = HitTest((r0Dec.left + r0Dec.right) * 0.5f, (r0Dec.top + r0Dec.bottom) * 0.5f, 0, 5, steppers);
	assert(hDec.kind == HitTarget::RowDec && hDec.index == 0);
	auto hInc = HitTest((r0Inc.left + r0Inc.right) * 0.5f, (r0Inc.top + r0Inc.bottom) * 0.5f, 0, 5, steppers);
	assert(hInc.kind == HitTarget::RowInc && hInc.index == 0);

	// Row 1 has no stepper: clicking right side still yields RowBody
	const Rect r1Inc = RowIncRect(1);
	auto hNoStep = HitTest((r1Inc.left + r1Inc.right) * 0.5f, (r1Inc.top + r1Inc.bottom) * 0.5f, 0, 5, steppers);
	assert(hNoStep.kind == HitTarget::RowBody && hNoStep.index == 1);

	// Scrollbar & bezel
	assert(HitTest(780.0f, 130.0f, 0, 5, steppers).kind == HitTarget::ScrollUp);
	assert(HitTest(780.0f, 420.0f, 0, 5, steppers).kind == HitTarget::ScrollDown);
	auto hTrack = HitTest(780.0f, 275.0f, 0, 5, steppers);
	assert(hTrack.kind == HitTarget::ScrollTrack && hTrack.scrollRatio > 0.4f && hTrack.scrollRatio < 0.6f);
	assert(HitTest(-12.0f, 200.0f, 0, 5, steppers).kind == HitTarget::BezelMove);
	assert(HitTest(800.0f, 510.0f, 0, 5, steppers).kind == HitTarget::BezelResize);

	// 3. Ray intersection & shared Hold-X distance priority
	float px = 0.0f, py = 0.0f, dist = 0.0f;
	assert(Intersect(0.0f, 0.0f, 0.60f, 0.0f, 0.0f, -1.0f, DefaultWidth, px, py, dist));
	assert(std::fabs(px - 400.0f) < 0.1f && std::fabs(py - 240.0f) < 0.1f && std::fabs(dist - 0.60f) < 0.001f);
	assert(!Intersect(0.0f, 0.0f, -0.20f, 0.0f, 0.0f, -1.0f, DefaultWidth, px, py, dist)); // behind screen
	assert(PdaWinsRayPriority(true, 0.45f, true, 0.70f));
	assert(!PdaWinsRayPriority(true, 0.80f, true, 0.50f));
	assert(PdaWinsRayPriority(true, 0.80f, false, 0.0f));
	assert(!PdaWinsRayPriority(false, 0.0f, true, 0.50f));

	// 4. Direct fingertip touch debounce
	Touch touch;
	HitTarget hov;
	float tpx = 0.0f, tpy = 0.0f;
	bool nearSurf = false;
	const float closeOx = (770.0f - 400.0f) * DefaultWidth / (float)Width;
	const float closeOy = (240.0f - 16.0f) * DefaultWidth / (float)Width;
	// Starting already on glass without approaching from front must not click.
	assert(touch.Update(closeOx, closeOy, 0.005f, DefaultWidth, 0, 5, steppers, hov, tpx, tpy, nearSurf).kind == HitTarget::None);
	assert(nearSurf && hov.kind == HitTarget::Close);
	// Approach from >= 3cm arms touch, then poke <= 8mm clicks once.
	assert(touch.Update(closeOx, closeOy, 0.04f, DefaultWidth, 0, 5, steppers, hov, tpx, tpy, nearSurf).kind == HitTarget::None);
	assert(touch.Update(closeOx, closeOy, 0.005f, DefaultWidth, 0, 5, steppers, hov, tpx, tpy, nearSurf).kind == HitTarget::Close);
	// Holding on glass or sliding cannot repeat-click.
	assert(touch.Update(closeOx, closeOy, 0.004f, DefaultWidth, 0, 5, steppers, hov, tpx, tpy, nearSurf).kind == HitTarget::None);
	// Withdrawing >= 3cm rearms.
	assert(touch.Update(closeOx, closeOy, 0.035f, DefaultWidth, 0, 5, steppers, hov, tpx, tpy, nearSurf).kind == HitTarget::None);
	assert(touch.Update(closeOx, closeOy, 0.005f, DefaultWidth, 0, 5, steppers, hov, tpx, tpy, nearSurf).kind == HitTarget::Close);

	// 5. Anchor clamping
	AnchorConfig anchor;
	anchor.width = 5.0f;
	anchor.forward = 0.01f;
	anchor.ClampValues();
	assert(anchor.width == MaxWidth);
	assert(anchor.forward >= 0.25f);
	anchor.Reset();
	assert(anchor.width == DefaultWidth && !anchor.pinned);

	// 6. All 4 LovePad themes render cleanly into 640x480 RGBA8
	std::vector<uint8_t> rgba((size_t)Width * (size_t)Height * 4u, 0);
	QuestPdaUi::RenderState ui;
	ui.activeTopTab = 1;
	ui.activeSubTab = 3;
	ui.clockHours = 21;
	ui.clockMinutes = 45;
	ui.pinned = true;
	ui.hasPointer = true;
	ui.pointerX = 320.0f;
	ui.pointerY = 200.0f;
	ui.rows.push_back({ "LOVEPAD THEME", "CLASSIC GREEN LCD", true, true, true, -1.0f });
	ui.rows.push_back({ "AUDIO VOLUME", "75%", false, true, true, 0.75f });

	uint8_t themeBgR[ThemeCount] = {};
	for(int theme = 0; theme < ThemeCount; ++theme) {
		ui.theme = theme;
		QuestPdaUi::Render(ui, rgba.data());
		themeBgR[theme] = GetPalette(theme).bg.r;
		bool hasOpaque = true;
		bool hasContrast = false;
		const Color bg = GetPalette(theme).bg;
		for(size_t i = 0; i < rgba.size(); i += 4) {
			if(rgba[i + 3] != 255) hasOpaque = false;
			if(rgba[i] != bg.r || rgba[i + 1] != bg.g || rgba[i + 2] != bg.b) hasContrast = true;
		}
		assert(hasOpaque);
		assert(hasContrast);
	}
	// All 4 themes have distinct backgrounds.
	for(int i = 0; i < ThemeCount; ++i)
		for(int j = i + 1; j < ThemeCount; ++j)
			assert(themeBgR[i] != themeBgR[j]);

	// 7. Holster slot helpers & Blender-exported 3D mesh integrity
	assert(ClampHolsterSlot(-3) == HolsterLeftChest);
	assert(ClampHolsterSlot(99) == HolsterOff);
	assert(std::strcmp(HolsterSlotName(HolsterLeftChest), "LEFT CHEST") == 0);
	assert(std::strcmp(HolsterSlotName(HolsterCenterChest), "CENTER CHEST") == 0);
	assert(std::strcmp(HolsterSlotName(HolsterOff), "OFF") == 0);
	assert(ClampGrabDistance(-1) == GrabClose && GrabDistanceMetres(GrabClose) < GrabDistanceMetres(GrabMedium));
	assert(std::strcmp(GrabDistanceName(GrabClose), "CLOSE") == 0);
	static_assert(QuestPdaMesh::VertexCount > 100, "Expected baked Blender PDA vertices");
	static_assert(QuestPdaMesh::IndexCount % 3 == 0, "Indices must form triangles");
	for(int i = 0; i < QuestPdaMesh::VertexCount; ++i) {
		const auto &v = QuestPdaMesh::kVertices[i];
		assert(std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z));
		assert(v.role < 5);
	}
	for(int i = 0; i < QuestPdaMesh::IndexCount; ++i) {
		assert(QuestPdaMesh::kIndices[i] < QuestPdaMesh::VertexCount);
	}

	// 8. 5-language localization (English, French, German, Italian, Spanish)
	assert(QuestVrLoc::Translate(QuestVrLoc::LangEnglish, "SETTINGS") == "SETTINGS");
	assert(QuestVrLoc::Translate(QuestVrLoc::LangFrench, "SETTINGS") == "PARAMETRES");
	assert(QuestVrLoc::Translate(QuestVrLoc::LangGerman, "SETTINGS") == "EINSTELLUNGEN");
	assert(QuestVrLoc::Translate(QuestVrLoc::LangItalian, "SETTINGS") == "IMPOSTAZIONI");
	assert(QuestVrLoc::Translate(QuestVrLoc::LangSpanish, "SETTINGS") == "AJUSTES");
	assert(QuestVrLoc::Translate(QuestVrLoc::LangFrench, "BACK TO SETTINGS") == "RETOUR A PARAMETRES");
	assert(QuestVrLoc::Translate(QuestVrLoc::LangGerman, "GOD MODE - OFF") == "GOTT-MODUS - AUS");
	assert(QuestVrLoc::Translate(QuestVrLoc::LangItalian, "PAGE 1 OF 2") == "PAGINA 1 DI 2");
	assert(QuestVrLoc::Translate(QuestVrLoc::LangSpanish, "THEME: CLASSIC GREEN LCD") == "TEMA LOVEPAD: LCD VERDE CLASICO");
	assert(QuestVrLoc::Translate(QuestVrLoc::LangItalian, "FULL - RESTART") == "COMPLETO - RIAVVIO");
	assert(QuestVrLoc::Translate(QuestVrLoc::LangItalian, "SUSTAINED  ACTIVE PENDING") == "SOSTENUTA  ATTIVO IN ATTESA");
	assert(QuestVrLoc::Translate(QuestVrLoc::LangItalian, "ON - CURRENT 2.2X") == "SI - ATTUALE 2.2X");
	assert(QuestVrLoc::Translate(QuestVrLoc::LangItalian, "120 SECONDS") == "120 SECONDI");
	assert(QuestVrLoc::Translate(QuestVrLoc::LangItalian, "IDLE 0.0 S") == "INATTIVO 0.0 S");
	assert(QuestVrLoc::Translate(QuestVrLoc::LangGerman, "ACTIVE PERFORMANCE PROFILING") == "AKTIVE LEISTUNGSMESSUNG");
	assert(QuestVrLoc::Translate(QuestVrLoc::LangGerman, "SHOW SKY / CLOUDS") == "ZEIGE HIMMEL / WOLKEN");
	assert(QuestVrLoc::Translate(QuestVrLoc::LangGerman, "OPEN   LIGHTS OFF") == "OEFFNEN  LICHTER AUS");
	assert(QuestVrLoc::Translate(QuestVrLoc::LangGerman, "COPY FROM OUTER SIDE") == "VON SEITE AUSSEN KOPIEREN");
	assert(QuestVrLoc::Translate(QuestVrLoc::LangGerman, "RESET INNER SIDE") == "SEITE INNEN ZURUECKS.");
	assert(QuestVrLoc::Translate(QuestVrLoc::LangGerman, "COPY VALUES TO LEFT HAND") == "WERTE KOPIEREN AUF LINKE HAND");
	assert(QuestVrLoc::Translate(QuestVrLoc::LangGerman, "OUTPUT ACTIVE 100%  2496 X 2688  BASE 2496 X 2688") == "AUSGABE AKTIV 100%  2496 X 2688  BASIS 2496 X 2688");
	assert(QuestVrLoc::Translate(QuestVrLoc::LangGerman, "NEVER WANTED - OFF") == "NIE GESUCHT - AUS");
	assert(QuestVrLoc::Translate(QuestVrLoc::LangGerman, "SPRINT [CROSS]") == "SPRINT [KREUZ]");
	assert(QuestVrLoc::Translate(QuestVrLoc::LangGerman, "100/100% / MEASURED") == "100/100% / GEMESSEN");
	assert(QuestVrLoc::Translate(QuestVrLoc::LangFrench, "SAVE") == "SAUVEGARDER");
	assert(QuestVrLoc::Translate(QuestVrLoc::LangGerman, "SAVE") == "SPEICHERN");
	assert(QuestVrLoc::Translate(QuestVrLoc::LangItalian, "SAVE") == "SALVA");
	assert(QuestVrLoc::Translate(QuestVrLoc::LangSpanish, "SAVE") == "GUARDAR");
	assert(QuestVrLoc::Translate(QuestVrLoc::LangFrench, "SAVE GAME") == "SAUVER PARTIE");
	assert(QuestVrLoc::Translate(QuestVrLoc::LangGerman, "SAVE UNAVAILABLE DURING MISSION") == "SPEICHERN IN MISSION NICHT MOEGLICH");
	for(int lang = 0; lang < QuestVrLoc::LangCount; ++lang) {
		ui.language = lang;
		QuestPdaUi::Render(ui, rgba.data());
	}

	// 9. LovePad OS 3.1 physical bezel buttons & Lock button
	{
		HitContext ctx;
		ctx.activeApp = AppHome;
		auto centerHit = [&](const Rect &r) {
			return HitTest((r.left + r.right) * 0.5f, (r.top + r.bottom) * 0.5f, ctx);
		};
		assert(centerHit(BezelBackRect).kind == HitTarget::BezelBack);
		assert(centerHit(BezelPrevPageRect).kind == HitTarget::BezelPrevPage);
		assert(centerHit(BezelHomeRect).kind == HitTarget::BezelHome);
		assert(centerHit(BezelNextPageRect).kind == HitTarget::BezelNextPage);
		assert(centerHit(BezelLockRect).kind == HitTarget::BezelLock);
		assert(centerHit(LockButtonRect).kind == HitTarget::Lock);
	}

	// 10. Multi-app HitContext tests (Home, Game/Logs tabs & modal, Map, Music, Camera)
	{
		HitContext ctx;
		ctx.activeApp = AppHome;
		for(int i = 0; i < HomeTileCount; ++i) {
			const Rect r = HomeTileRect(i);
			auto h = HitTest((r.left + r.right) * 0.5f, (r.top + r.bottom) * 0.5f, ctx);
			assert(h.kind == HitTarget::HomeTile && h.index == i);
		}

		ctx.activeApp = AppGame;
		ctx.visibleRowCount = 5;
		static_assert(GameTabCount == 3, "Game screen must have NEW / LOAD, SAVE, and DELETE tabs");
		for(int t = 0; t < GameTabCount; ++t) {
			const Rect r = AppTabRect(t, GameTabCount);
			auto h = HitTest((r.left + r.right) * 0.5f, (r.top + r.bottom) * 0.5f, ctx);
			assert(h.kind == HitTarget::AppTab && h.index == t);
		}
		ctx.activeApp = AppLogs;
		static_assert(LogsTabCount == 3, "Logs screen must have STATS, BRIEF, and PAGER tabs");
		for(int t = 0; t < LogsTabCount; ++t) {
			const Rect r = AppTabRect(t, LogsTabCount);
			auto h = HitTest((r.left + r.right) * 0.5f, (r.top + r.bottom) * 0.5f, ctx);
			assert(h.kind == HitTarget::AppTab && h.index == t);
		}
		// Camera Gallery toggle & gallery navigation buttons
		ctx.activeApp = AppCamera;
		ctx.camGalleryMode = false;
		assert(HitTest((CamGalleryToggleRect.left + CamGalleryToggleRect.right) * 0.5f,
		               (CamGalleryToggleRect.top + CamGalleryToggleRect.bottom) * 0.5f, ctx).kind == HitTarget::CamGalleryToggle);
		ctx.camGalleryMode = true;
		assert(HitTest((CamGalleryPrevRect.left + CamGalleryPrevRect.right) * 0.5f,
		               (CamGalleryPrevRect.top + CamGalleryPrevRect.bottom) * 0.5f, ctx).kind == HitTarget::CamGalleryPrev);
		assert(HitTest((CamGalleryNextRect.left + CamGalleryNextRect.right) * 0.5f,
		               (CamGalleryNextRect.top + CamGalleryNextRect.bottom) * 0.5f, ctx).kind == HitTarget::CamGalleryNext);
		assert(HitTest((CamGalleryDeleteRect.left + CamGalleryDeleteRect.right) * 0.5f,
		               (CamGalleryDeleteRect.top + CamGalleryDeleteRect.bottom) * 0.5f, ctx).kind == HitTarget::CamGalleryDelete);
		ctx.camGalleryMode = false;
		ctx.activeApp = AppGame;
		// Modal dialog must capture Ok/Cancel and block background hits.
		ctx.modalOpen = true;
		assert(HitTest((ModalOkRect.left + ModalOkRect.right) * 0.5f,
		               (ModalOkRect.top + ModalOkRect.bottom) * 0.5f, ctx).kind == HitTarget::DialogOk);
		assert(HitTest((ModalCancelRect.left + ModalCancelRect.right) * 0.5f,
		               (ModalCancelRect.top + ModalCancelRect.bottom) * 0.5f, ctx).kind == HitTarget::DialogCancel);
		assert(HitTest(300.0f, 100.0f, ctx).kind == HitTarget::None);
		ctx.modalOpen = false;

		ctx.activeApp = AppMap;
		assert(HitTest((MapViewportRect.left + MapViewportRect.right) * 0.5f,
		               (MapViewportRect.top + MapViewportRect.bottom) * 0.5f, ctx).kind == HitTarget::MapViewport);
		assert(HitTest((MapZoomOutRect.left + MapZoomOutRect.right) * 0.5f,
		               (MapZoomOutRect.top + MapZoomOutRect.bottom) * 0.5f, ctx).kind == HitTarget::MapZoomOut);
		assert(HitTest((MapZoomInRect.left + MapZoomInRect.right) * 0.5f,
		               (MapZoomInRect.top + MapZoomInRect.bottom) * 0.5f, ctx).kind == HitTarget::MapZoomIn);
		assert(HitTest((MapTrackRect.left + MapTrackRect.right) * 0.5f,
		               (MapTrackRect.top + MapTrackRect.bottom) * 0.5f, ctx).kind == HitTarget::MapTrack);
		assert(HitTest((MapAutoRotateRect.left + MapAutoRotateRect.right) * 0.5f,
		               (MapAutoRotateRect.top + MapAutoRotateRect.bottom) * 0.5f, ctx).kind == HitTarget::MapAutoRotate);
		assert(HitTest((MapCenterOnceRect.left + MapCenterOnceRect.right) * 0.5f,
		               (MapCenterOnceRect.top + MapCenterOnceRect.bottom) * 0.5f, ctx).kind == HitTarget::MapCenterOnce);
		assert(HitTest((MapMarkRect.left + MapMarkRect.right) * 0.5f,
		               (MapMarkRect.top + MapMarkRect.bottom) * 0.5f, ctx).kind == HitTarget::MapMark);
		{
			auto h = HitTest((MapZoomSliderRect.left + MapZoomSliderRect.right) * 0.5f,
			                 (MapZoomSliderRect.top + MapZoomSliderRect.bottom) * 0.5f, ctx);
			assert(h.kind == HitTarget::MapZoomSlider && h.scrollRatio > 0.45f && h.scrollRatio < 0.55f);
		}
		assert(std::fabs(MapZoomFromNormalized(0.0f) - MapMinZoom) < 0.001f);
		assert(std::fabs(MapZoomFromNormalized(1.0f) - MapMaxZoom) < 0.001f);
		assert(std::fabs(MapZoomToNormalized(MapZoomFromNormalized(0.5f)) - 0.5f) < 0.001f);
		assert(MapZoomToNormalized(MapMinZoom) == 0.0f && MapZoomToNormalized(MapMaxZoom) == 1.0f);

		ctx.activeApp = AppMusic;
		ctx.subTab = 0;
		ctx.visibleRowCount = 9;
		assert(HitTest((AppRowRect(2).left + AppRowRect(2).right) * 0.5f,
		               (AppRowRect(2).top + AppRowRect(2).bottom) * 0.5f, ctx).kind == HitTarget::MusicRadioStation);
		assert(HitTest((RadioPlayStopRect.left + RadioPlayStopRect.right) * 0.5f,
		               (RadioPlayStopRect.top + RadioPlayStopRect.bottom) * 0.5f, ctx).kind == HitTarget::MusicPlayPause);

		ctx.subTab = 1;
		ctx.visibleRowCount = 6;
		assert(HitTest((Mp3RowRect(1).left + Mp3RowRect(1).right) * 0.5f,
		               (Mp3RowRect(1).top + Mp3RowRect(1).bottom) * 0.5f, ctx).kind == HitTarget::MusicTrack);
		assert(HitTest((Mp3PlayPauseRect.left + Mp3PlayPauseRect.right) * 0.5f,
		               (Mp3PlayPauseRect.top + Mp3PlayPauseRect.bottom) * 0.5f, ctx).kind == HitTarget::MusicPlayPause);
		assert(HitTest((Mp3NextRect.left + Mp3NextRect.right) * 0.5f,
		               (Mp3NextRect.top + Mp3NextRect.bottom) * 0.5f, ctx).kind == HitTarget::MusicNext);

		ctx.activeApp = AppCamera;
		assert(HitTest((CamAspectRect.left + CamAspectRect.right) * 0.5f,
		               (CamAspectRect.top + CamAspectRect.bottom) * 0.5f, ctx).kind == HitTarget::CamAspect);
		assert(HitTest((CamFlipRect.left + CamFlipRect.right) * 0.5f,
		               (CamFlipRect.top + CamFlipRect.bottom) * 0.5f, ctx).kind == HitTarget::CamFlip);
		assert(HitTest((CamCaptureRect.left + CamCaptureRect.right) * 0.5f,
		               (CamCaptureRect.top + CamCaptureRect.bottom) * 0.5f, ctx).kind == HitTarget::CamCapture);
		assert(HitTest((CamZoomSliderRect.left + CamZoomSliderRect.right) * 0.5f,
		               (CamZoomSliderRect.top + CamZoomSliderRect.bottom) * 0.5f, ctx).kind == HitTarget::CamZoomSlider);
	}

	// 11. Touch continuous drag deltas vs poke debounce + ComputeFingerCollisionPush
	{
		Touch t;
		HitContext ctx;
		ctx.activeApp = AppMap;
		HitTarget hover;
		float dragPx = 0.0f, dragPy = 0.0f;
		bool dragNear = false;
		// Arm above glass
		assert(t.Update(0.0f, 0.0f, 0.04f, DefaultWidth, ctx, hover, dragPx, dragPy, dragNear).kind == HitTarget::None);
		// Press onto MapViewport center
		auto pressed = t.Update(0.0f, 0.0f, 0.004f, DefaultWidth, ctx, hover, dragPx, dragPy, dragNear);
		assert(pressed.kind == HitTarget::MapViewport);
		assert(t.touching && t.activeDragTarget.kind == HitTarget::MapViewport);
		// Slide right while staying on glass: must emit dragDx > 0 without re-clicking
		auto dragged = t.Update(0.056f, 0.0f, 0.004f, DefaultWidth, ctx, hover, dragPx, dragPy, dragNear);
		assert(dragged.kind == HitTarget::None);
		assert(t.touching && t.dragDx > 75.0f && t.dragDx < 85.0f);
		// Lift finger past 16mm -> releases drag
		t.Update(0.056f, 0.0f, 0.025f, DefaultWidth, ctx, hover, dragPx, dragPy, dragNear);
		assert(!t.touching);

		// Collision push: front approach pushes out flush to contactZ (including deeper reach to 0.35m)
		const float contactZ = DefaultWidth * 0.0052f + 0.007f;
		const float pushFront = ComputeFingerCollisionPush(0.0f, 0.0f, -0.020f, DefaultWidth, true, contactZ);
		assert(std::fabs(pushFront - (contactZ + 0.020f)) < 0.001f);
		const float pushDeep = ComputeFingerCollisionPush(0.0f, 0.0f, -0.250f, DefaultWidth, true, contactZ);
		assert(pushDeep > 0.25f && pushDeep <= 0.35f);
		// Beyond 0.35m behind releases safely
		assert(ComputeFingerCollisionPush(0.0f, 0.0f, -0.360f, DefaultWidth, true, contactZ) == 0.0f);
		// Behind approach must not snag
		assert(ComputeFingerCollisionPush(0.0f, 0.0f, -0.020f, DefaultWidth, false, contactZ) == 0.0f);
		// Outside bezel bounds must release
		assert(ComputeFingerCollisionPush(0.40f, 0.0f, -0.020f, DefaultWidth, true, contactZ) == 0.0f);
	}

	// 12. Render all 7 AppId screens, LCD visualizer dots, Modal, and Map/Camera alpha cutouts
	{
		QuestPdaUi::RenderState appUi;
		appUi.language = QuestVrLoc::LangEnglish;
		appUi.hasPrevNextPage = true;
		appUi.pageIndicator = "1/3";
		appUi.rows.push_back({ "SLOT 1", "GIVE ME LIBERTY", true, true, false, -1.0f });
		appUi.musicTracks = { "01. TRACK ONE", "02. TRACK TWO" };
		for(int b = 0; b < 16; ++b)
			for(int r = 0; r < 10; ++r)
				appUi.visualizerDots[b][r] = (r < 6) ? 0.9f : 0.2f;

		for(int theme = 0; theme < ThemeCount; ++theme) {
			appUi.theme = theme;
			for(int app = 0; app < AppCount; ++app) {
				appUi.activeApp = app;
				appUi.appSubTab = (app == AppMusic) ? 1 : 0;
				if(app == AppGame) {
					// Verify full DD MMM YYYY HH:MM:SS timestamp renders without cropping seconds or colliding with label
					QuestPdaUi::RenderState tsUi = appUi;
					tsUi.appSubTab = 0;
					tsUi.modalOpen = false;
					tsUi.rows = {
						{ "AUTOSAVE: 'BOMB DA BASE: ACT II'", "08 DEC 2026 11:16:04", false, true, false }
					};
					QuestPdaUi::Render(tsUi, rgba.data());
					const Rect r0 = AppRowRect(0);
					const Palette &pal = GetPalette(theme);
					int secInkPixels = 0;
					int gapInkPixels = 0;
					for(int y = (int)r0.top + 8; y < (int)r0.top + 22; ++y) {
						for(int x = (int)r0.right - 20; x < (int)r0.right - 8; ++x) {
							const size_t off = ((size_t)y * Width + (size_t)x) * 4u;
							if(rgba[off] == pal.ink.r && rgba[off + 1] == pal.ink.g && rgba[off + 2] == pal.ink.b)
								++secInkPixels;
						}
						// Expected gap between label and 20-char timestamp (x = 504..513)
						for(int x = 504; x < 514; ++x) {
							const size_t off = ((size_t)y * Width + (size_t)x) * 4u;
							if(rgba[off] == pal.ink.r && rgba[off + 1] == pal.ink.g && rgba[off + 2] == pal.ink.b)
								++gapInkPixels;
						}
					}
					assert(secInkPixels > 0);
					assert(gapInkPixels == 0);

					for(int tab = 0; tab < GameTabCount; ++tab) {
						appUi.appSubTab = tab;
						appUi.modalOpen = (tab == 1);
						if(appUi.modalOpen) {
							appUi.modalTitle = "SAVE GAME";
							appUi.modalBody = "OVERWRITE SLOT 1?";
						}
						QuestPdaUi::Render(appUi, rgba.data());
					}
					appUi.appSubTab = 0;
				}
				appUi.modalOpen = (app == AppGame);
				if(appUi.modalOpen) {
					appUi.modalTitle = "CONFIRM";
					appUi.modalBody = "DELETE SAVE SLOT 1?";
				}
				QuestPdaUi::Render(appUi, rgba.data());

				if(app == AppMap) {
					// Map viewport interior must have transparent alpha == 0 for live Vulkan cutout
					const int mx = (int)((MapViewportRect.left + MapViewportRect.right) * 0.5f);
					const int my = (int)((MapViewportRect.top + MapViewportRect.bottom) * 0.5f);
					const size_t off = ((size_t)my * Width + (size_t)mx) * 4u;
					assert(rgba[off + 3] == 0);
					// Upper-right overlay buttons [rotate], [circle+dot], and [X] must remain opaque over the viewport
					const int rtx = (int)((MapAutoRotateRect.left + MapAutoRotateRect.right) * 0.5f);
					const int rty = (int)((MapAutoRotateRect.top + MapAutoRotateRect.bottom) * 0.5f);
					assert(rgba[((size_t)rty * Width + (size_t)rtx) * 4u + 3] >= 235);
					const int ocx = (int)((MapCenterOnceRect.left + MapCenterOnceRect.right) * 0.5f);
					const int ocy = (int)((MapCenterOnceRect.top + MapCenterOnceRect.bottom) * 0.5f);
					assert(rgba[((size_t)ocy * Width + (size_t)ocx) * 4u + 3] >= 235);
					const int mkx = (int)((MapMarkRect.left + MapMarkRect.right) * 0.5f);
					const int mky = (int)((MapMarkRect.top + MapMarkRect.bottom) * 0.5f);
					assert(rgba[((size_t)mky * Width + (size_t)mkx) * 4u + 3] >= 235);
					// Title bar above must stay opaque
					assert(rgba[(10u * Width + 100u) * 4u + 3] == 255);

					// Verify TRACK active, AUTOROTATE active, MARK mode banner, and lock-mode crosshair render cleanly
					QuestPdaUi::RenderState mapActive = appUi;
					mapActive.mapTracking = true;
					mapActive.mapAutoRotate = true;
					mapActive.mapMarkMode = true;
					mapActive.mapHasWaypoint = true;
					mapActive.locked = true;
					QuestPdaUi::Render(mapActive, rgba.data());
					assert(rgba[((size_t)(MapViewportRect.top + 48.0f) * Width + (size_t)(MapViewportRect.left + 20.0f)) * 4u + 3] >= 235);
					assert(rgba[((size_t)my * Width + (size_t)(mx + 5)) * 4u + 3] >= 235);
				} else if(app == AppCamera) {
					appUi.camAspect = Aspect4x3;
					appUi.camFront = true;
					QuestPdaUi::Render(appUi, rgba.data());
					const Rect camSub = CameraSubRect(Aspect4x3);
					const int cx = (int)((camSub.left + camSub.right) * 0.5f);
					const int cy = (int)((camSub.top + camSub.bottom) * 0.5f);
					assert(rgba[((size_t)cy * Width + (size_t)cx) * 4u + 3] == 0);
					const int fx = (int)((CamFlipRect.left + CamFlipRect.right) * 0.5f);
					const int fy = (int)((CamFlipRect.top + CamFlipRect.bottom) * 0.5f);
					assert(rgba[((size_t)fy * Width + (size_t)fx) * 4u + 3] >= 215);
					assert(rgba[(10u * Width + 100u) * 4u + 3] == 255);
				}
			}
		}
	}

	// 12. LovePad "Net" App (Phase 1B Multiplayer) tile, tabs, hit-testing, and 4-theme render
	{
		static_assert(HomeTileCount == 7, "Home screen must expose 7 tiles including NET");
		static_assert(NetTabCount == 6, "Net app must have PLAY, JOIN, RULES, CREW, VOICE, and ARCADE tabs");
		HitContext ctx;
		ctx.activeApp = AppNet;
		ctx.visibleRowCount = 6;
		for(int t = 0; t < NetTabCount; ++t) {
			const Rect r = AppTabRect(t, NetTabCount);
			auto h = HitTest((r.left + r.right) * 0.5f, (r.top + r.bottom) * 0.5f, ctx);
			assert(h.kind == HitTarget::AppTab && h.index == t);
		}
		QuestPdaUi::RenderState netUi;
		netUi.activeApp = AppNet;
		netUi.appSubTab = 0;
		netUi.netHeader = "HOST | ROOM LC-7K4M | 2/4 PLAYERS";
		netUi.rows.push_back({ "DISCONNECT SESSION", "LEAVE", true, true, false, -1.0f });
		netUi.rows.push_back({ "GAME MODE", "DEATHMATCH STEALTH", false, true, false, -1.0f });
		for(int theme = 0; theme < ThemeCount; ++theme) {
			netUi.theme = theme;
			QuestPdaUi::Render(netUi, rgba.data());
			assert(rgba[(10u * Width + 100u) * 4u + 3] == 255);
		}
	}

	// 13. Latin-1 accented ASCII folding for localized save names & briefs
	{
		assert(FoldLatin1ToAscii('A') == nullptr);
		assert(FoldLatin1ToAscii(0x0100u) == nullptr);
		assert(std::strcmp(FoldLatin1ToAscii(0x00C0u), "A") == 0);  // À
		assert(std::strcmp(FoldLatin1ToAscii(0x00C6u), "AE") == 0); // Æ
		assert(std::strcmp(FoldLatin1ToAscii(0x00C7u), "C") == 0);  // Ç
		assert(std::strcmp(FoldLatin1ToAscii(0x00DFu), "ss") == 0); // ß
		assert(std::strcmp(FoldLatin1ToAscii(0x00E9u), "e") == 0);  // é
		assert(std::strcmp(FoldLatin1ToAscii(0x00F1u), "n") == 0);  // ñ
		assert(std::strcmp(FoldLatin1ToAscii(0x00FCu), "u") == 0);  // ü
		assert(std::strcmp(FoldLatin1ToAscii(0x00FFu), "y") == 0);  // ÿ
	}

	std::printf("test-pda-layout: ALL PASSED\n");
	return 0;
}
