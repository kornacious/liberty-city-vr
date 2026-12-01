#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>
#include "../../overlay/src/skel/android/QuestSettingsMenu.h"
#include "../../overlay/src/vr/QuestPdaLayout.h"
#include "../../overlay/src/vr/QuestPdaUi.h"
#include "../../overlay/src/vr/QuestPdaMesh.h"

int main() {
	using namespace QuestPdaLayout;

	// 1. Verify PageId constants stay in lockstep with QuestSettingsMenu.h
	static_assert(PageSettings == VR_MENU_PAGE_SETTINGS, "PageSettings mismatch");
	static_assert(PageGraphics == VR_MENU_PAGE_GRAPHICS, "PageGraphics mismatch");
	static_assert(PageRadio == VR_MENU_PAGE_RADIO, "PageRadio mismatch");
	static_assert(PageCheats == VR_MENU_PAGE_CHEATS, "PageCheats mismatch");
	static_assert(PageAudio == VR_MENU_PAGE_AUDIO, "PageAudio mismatch");
	static_assert(PageTriPack == VR_MENU_PAGE_TRI_PACK, "PageTriPack mismatch");
	static_assert(PagePda == VR_MENU_PAGE_PDA, "PagePda mismatch");

	// Every non-root settings page must map to one of the 8 top tabs.
	for(int page = VR_MENU_PAGE_GRAPHICS; page <= VR_MENU_PAGE_PDA; ++page) {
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
	for(int lang = 0; lang < QuestVrLoc::LangCount; ++lang) {
		ui.language = lang;
		QuestPdaUi::Render(ui, rgba.data());
	}

	std::printf("test-pda-layout: ALL PASSED\n");
	return 0;
}
