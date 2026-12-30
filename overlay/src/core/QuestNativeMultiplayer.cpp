#include "common.h"
#if defined(RW_VULKAN) && (defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP)))
#include "QuestNativeMultiplayer.h"
#include "QuestVrLocalization.h"
#include "NetGameSession.h"
#include "NetMultiplayerMenuModel.h"
#include "Frontend.h"
#include "Font.h"
#include "Sprite2d.h"
#include "DMAudio.h"
#include "Pad.h"
#include "Timer.h"

#include <algorithm>
#include <cstdio>
#include <string>

namespace androidgame {

namespace {

using namespace lcvr::net;

static float X(float value) { return value * SCREEN_WIDTH / 640.0f; }
static float Y(float value) { return value * SCREEN_HEIGHT / 448.0f; }

static void NativeMpText(const std::string &text, float x, float y,
                         float scaleX, float scaleY, const CRGBA &colour,
                         bool right = false, bool centered = false)
{
	// GTA III's stock bitmap font maps '|' to an 'O'-like glyph; substitute '-'.
	std::string clean = text.substr(0, 240);
	for(char &ch : clean){
		if(ch == '|')
			ch = '-';
	}
	wchar value[512];
	AsciiToUnicode(clean.c_str(), value);
	CFont::SetCentreOff();
	CFont::SetJustifyOff();
	CFont::SetRightJustifyOff();
	CFont::SetBackgroundOff();
	CFont::SetPropOn();
	CFont::SetWrapx(SCREEN_WIDTH);
	CFont::SetScale(X(scaleX), Y(scaleY));
	if(centered)
		x -= CFont::GetStringWidth(value, true) * 320.0f / SCREEN_WIDTH;
	if(right)
		CFont::SetRightJustifyOn();
	CFont::SetColor(colour);
	CFont::PrintString(X(x), Y(y), value);
}

struct NativeMpState {
	bool open = false;
	bool fromMainMenu = false;
	int activeTab = 0; // 0..4 (PLAY | JOIN | RULES | CREW | VOICE)
	int selection = 0;
	int scroll = 0;
	bool confirmOpen = false;
	int confirmSelection = 0; // 0 = Confirm, 1 = Cancel
	MpMenuRowAction pendingAction = MpMenuRowAction::None;
	int pendingAux = -1;
	std::string pendingLabel;
	std::string notice;
	uint32_t lastLanAutoScanMs = 0;
	// Edge-detection latches for desktop keyboard/gamepad input
	bool prevUp = false;
	bool prevDown = false;
	bool prevLeft = false;
	bool prevRight = false;
	bool prevSelect = false;
	bool prevBack = false;
	bool prevTabPrev = false;
	bool prevTabNext = false;
};

static NativeMpState gMp;
static constexpr int kRowsPerPage = 10;

static MpMenuPageView BuildCurrentPage()
{
	const MpHubTab tab = static_cast<MpHubTab>(std::clamp(gMp.activeTab, 0, kNativeMpHubTabCount - 1));
	if(tab == MpHubTab::Join){
		const uint32_t nowMs = CTimer::GetTimeInMillisecondsPauseMode();
		if(gMp.lastLanAutoScanMs == 0u || nowMs - gMp.lastLanAutoScanMs >= 5000u){
			gMp.lastLanAutoScanMs = nowMs;
			NetGameSession::TriggerLanScan(false);
		}
	}
	const auto snap = NetGameSession::BuildMultiplayerMenuSnapshot(gMp.fromMainMenu, /*includeSoloArcade=*/false);
	return BuildMultiplayerMenuPage(tab, snap);
}

static void ClampSelectionAndScroll(const MpMenuPageView &page)
{
	if(page.rows.empty()){
		gMp.selection = 0;
		gMp.scroll = 0;
		return;
	}
	gMp.selection = MoveSelectionSkippingHeaders(page.rows, gMp.selection, 0);
	const int maxScroll = std::max(0, static_cast<int>(page.rows.size()) - kRowsPerPage);
	if(gMp.selection < gMp.scroll)
		gMp.scroll = gMp.selection;
	else if(gMp.selection >= gMp.scroll + kRowsPerPage)
		gMp.scroll = gMp.selection - kRowsPerPage + 1;
	gMp.scroll = std::clamp(gMp.scroll, 0, maxScroll);
}

static bool ActionNeedsWorldReloadConfirm(MpMenuRowAction action)
{
	return action == MpMenuRowAction::HostOrDisconnect ||
	       action == MpMenuRowAction::ReloadStoryCoopWorld ||
	       action == MpMenuRowAction::DirectConnect ||
	       action == MpMenuRowAction::JoinRoomCode ||
	       action == MpMenuRowAction::JoinLanServer ||
	       action == MpMenuRowAction::JoinFavorite;
}

static void CloseAndReturnToFrontend()
{
	gMp.open = false;
	gMp.confirmOpen = false;
	FrontEndMenuManager.m_bMultiplayerMenuActive = false;
	DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_BACK, 0);
}

static void StepInput(bool navUp, bool navDown,
                      bool adjustLeft, bool adjustRight,
                      bool tabPrev, bool tabNext,
                      bool selectPulse, bool backPulse)
{
	if(!gMp.open)
		return;

	if(gMp.confirmOpen){
		if(navUp || navDown){
			gMp.confirmSelection = (gMp.confirmSelection == 0) ? 1 : 0;
			DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NAVIGATION, 0);
		}
		if(backPulse){
			gMp.confirmOpen = false;
			gMp.notice = "CANCELLED";
			DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_BACK, 0);
			return;
		}
		if(selectPulse){
			if(gMp.confirmSelection == 0){
				std::string msg;
				const bool ok = NetGameSession::ActivateMultiplayerMenuAction(
					gMp.pendingAction, gMp.pendingAux, gMp.fromMainMenu, /*skipConfirm=*/true, msg);
				gMp.notice = msg;
				gMp.confirmOpen = false;
				if(ok && NetGameSession::HasPendingWorldTransition()){
					gMp.open = false;
					FrontEndMenuManager.m_bMultiplayerMenuActive = false;
					FrontEndMenuManager.m_bMenuActive = false;
				}
				DMAudio.PlayFrontEndSound(ok ? SOUND_FRONTEND_MENU_NEW_PAGE : SOUND_FRONTEND_FAIL, 0);
			}else{
				gMp.confirmOpen = false;
				gMp.notice = "CANCELLED";
				DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_BACK, 0);
			}
		}
		return;
	}

	if(tabPrev || tabNext){
		const int dir = tabNext ? 1 : -1;
		gMp.activeTab = (gMp.activeTab + dir + kNativeMpHubTabCount) % kNativeMpHubTabCount;
		gMp.selection = 0;
		gMp.scroll = 0;
		if(gMp.activeTab == static_cast<int>(MpHubTab::PlayHost))
			NetGameSession::RefreshCoopSaveChoices();
		if(gMp.activeTab == static_cast<int>(MpHubTab::Join))
			NetGameSession::TriggerLanScan(false);
		DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
		return;
	}

	if(backPulse){
		CloseAndReturnToFrontend();
		return;
	}

	const MpMenuPageView page = BuildCurrentPage();
	ClampSelectionAndScroll(page);
	if(page.rows.empty())
		return;

	if(navUp || navDown){
		gMp.selection = MoveSelectionSkippingHeaders(page.rows, gMp.selection, navDown ? 1 : -1);
		ClampSelectionAndScroll(page);
		DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NAVIGATION, 0);
		return;
	}

	const MpMenuRow &row = page.rows[gMp.selection];
	if((adjustLeft || adjustRight) && row.available){
		const int dir = adjustRight ? 1 : -1;
		std::string msg;
		if(NetGameSession::CycleMultiplayerMenuAction(row.action, row.auxIndex, dir, gMp.fromMainMenu, msg)){
			gMp.notice = msg;
			DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_SETTING_CHANGE, 0);
		}
		return;
	}

	if(selectPulse && row.available){
		// If entering MP from an active Singleplayer game, prompt before reloading SP -> MP.
		// If launching directly from Main Menu, skip confirmation and launch immediately!
		if(!gMp.fromMainMenu && ActionNeedsWorldReloadConfirm(row.action)){
			gMp.confirmOpen = true;
			gMp.confirmSelection = 0;
			gMp.pendingAction = row.action;
			gMp.pendingAux = row.auxIndex;
			gMp.pendingLabel = row.label + (row.value.empty() ? "" : (" (" + row.value + ")"));
			DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
			return;
		}
		std::string msg;
		const bool ok = NetGameSession::ActivateMultiplayerMenuAction(
			row.action, row.auxIndex, gMp.fromMainMenu, /*skipConfirm=*/true, msg);
		gMp.notice = msg;
		if(ok && NetGameSession::HasPendingWorldTransition()){
			gMp.open = false;
			FrontEndMenuManager.m_bMultiplayerMenuActive = false;
			FrontEndMenuManager.m_bMenuActive = false;
		}
		DMAudio.PlayFrontEndSound(ok ? SOUND_FRONTEND_MENU_SETTING_CHANGE : SOUND_FRONTEND_FAIL, 0);
	}
}

} // namespace

void VrOpenNativeMultiplayer(bool fromMainMenu)
{
	gMp.open = true;
	gMp.fromMainMenu = fromMainMenu;
	gMp.confirmOpen = false;
	gMp.selection = 0;
	gMp.scroll = 0;
	gMp.notice.clear();
	gMp.lastLanAutoScanMs = 0u;
	// Latch currently pressed buttons so the opening A/Enter press doesn't immediately trigger row 0.
	gMp.prevSelect = true;
	gMp.prevBack = true;
	gMp.prevUp = gMp.prevDown = gMp.prevLeft = gMp.prevRight = true;
	gMp.prevTabPrev = gMp.prevTabNext = true;
	NetGameSession::RefreshCoopSaveChoices();
	NetGameSession::TriggerLanScan(false);
}

void VrCloseNativeMultiplayer()
{
	gMp.open = false;
	gMp.confirmOpen = false;
	FrontEndMenuManager.m_bMultiplayerMenuActive = false;
}

bool VrIsNativeMultiplayerOpen()
{
	return gMp.open && FrontEndMenuManager.m_bMultiplayerMenuActive;
}

void VrHandleNativeMultiplayerVrInput(bool navUp, bool navDown,
                                      bool adjustLeft, bool adjustRight,
                                      bool tabPrev, bool tabNext,
                                      bool selectPulse, bool backPulse)
{
	if(!gMp.open)
		return;
	StepInput(navUp, navDown, adjustLeft, adjustRight, tabPrev, tabNext, selectPulse, backPulse);
}

void VrProcessNativeMultiplayerFrontend()
{
	if(!gMp.open)
		return;
	CPad *pad = CPad::GetPad(0);
	if(pad == nil)
		return;

	bool upNow = pad->GetDPadUp() || pad->GetLeftStickY() < -64;
	bool downNow = pad->GetDPadDown() || pad->GetLeftStickY() > 64;
	bool leftNow = pad->GetDPadLeft() || pad->GetLeftStickX() < -64;
	bool rightNow = pad->GetDPadRight() || pad->GetLeftStickX() > 64;
	bool selNow = pad->GetCross();
	bool backNow = pad->GetTriangle() || pad->GetCircle();
	bool tabPrevNow = pad->GetLeftShoulder1();
	bool tabNextNow = pad->GetRightShoulder1();
#ifdef GTA_PC_CONTROLS
	upNow = upNow || pad->GetUp();
	downNow = downNow || pad->GetDown();
	leftNow = leftNow || pad->GetLeft();
	rightNow = rightNow || pad->GetRight();
	selNow = selNow || pad->GetEnter() || pad->GetPadEnter() || pad->GetChar(' ');
	backNow = backNow || pad->GetEscape() || pad->GetBackspace();
	tabPrevNow = tabPrevNow || pad->GetChar('Q') || pad->GetChar('q');
	tabNextNow = tabNextNow || pad->GetChar('E') || pad->GetChar('e');
#endif

	const bool upEdge = upNow && !gMp.prevUp;
	const bool downEdge = downNow && !gMp.prevDown;
	const bool leftEdge = leftNow && !gMp.prevLeft;
	const bool rightEdge = rightNow && !gMp.prevRight;
	const bool selEdge = selNow && !gMp.prevSelect;
	const bool backEdge = backNow && !gMp.prevBack;
	const bool tabPrevEdge = tabPrevNow && !gMp.prevTabPrev;
	const bool tabNextEdge = tabNextNow && !gMp.prevTabNext;

	gMp.prevUp = upNow;
	gMp.prevDown = downNow;
	gMp.prevLeft = leftNow;
	gMp.prevRight = rightNow;
	gMp.prevSelect = selNow;
	gMp.prevBack = backNow;
	gMp.prevTabPrev = tabPrevNow;
	gMp.prevTabNext = tabNextNow;

	if(upEdge || downEdge || leftEdge || rightEdge || selEdge || backEdge || tabPrevEdge || tabNextEdge)
		StepInput(upEdge, downEdge, leftEdge, rightEdge, tabPrevEdge, tabNextEdge, selEdge, backEdge);
}

void VrDrawNativeMultiplayer()
{
	if(!gMp.open)
		return;

	FrontEndMenuManager.m_nMenuFadeAlpha = 255;
	CSprite2d::InitPerFrame();
	CFont::InitPerFrame();
	CFont::SetAlphaFade(255.0f);
	RwRenderStateSet(rwRENDERSTATEZTESTENABLE, (void *)FALSE);
	RwRenderStateSet(rwRENDERSTATEZWRITEENABLE, (void *)FALSE);
	RwRenderStateSet(rwRENDERSTATETEXTUREFILTER, (void *)rwFILTERLINEAR);
	RwRenderStateSet(rwRENDERSTATESRCBLEND, (void *)rwBLENDSRCALPHA);
	RwRenderStateSet(rwRENDERSTATEDESTBLEND, (void *)rwBLENDINVSRCALPHA);

	FrontEndMenuManager.m_aMenuSprites[MENUSPRITE_PLAYERSET].Draw(
		CRect(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT), CRGBA(255, 255, 255, 255));

	CFont::SetDropShadowPosition(1);
	CFont::SetDropColor(CRGBA(0, 0, 0, 220));
	const int lang = FrontEndMenuManager.m_PrefsLanguage;

	// Title in the classic bottom-right yellow strip
	CFont::SetFontStyle(FONT_HEADING);
	NativeMpText(QuestVrLoc::Translate(lang, "MULTIPLAYER"),
	             600.0f, 355.0f, MENUHEADER_WIDTH, MENUHEADER_HEIGHT, CRGBA(0, 0, 0, 255), true);

	// Top 5-Tab Bar: PLAY | JOIN | RULES | CREW | VOICE
	const float tabBarLeft = 36.0f;
	const float tabBarRight = 604.0f;
	const float tabW = (tabBarRight - tabBarLeft) / static_cast<float>(kNativeMpHubTabCount);
	for(int t = 0; t < kNativeMpHubTabCount; ++t){
		const float x0 = tabBarLeft + t * tabW + 2.0f;
		const float x1 = tabBarLeft + (t + 1) * tabW - 2.0f;
		const bool active = (t == gMp.activeTab);
		CSprite2d::DrawRect(
			CRect(X(x0), Y(18.0f), X(x1), Y(42.0f)),
			active ? CRGBA(235, 170, 50, 215) : CRGBA(18, 22, 28, 180));
		CFont::SetFontStyle(FONT_BANK);
		NativeMpText(MpHubTabShortName(static_cast<MpHubTab>(t)),
		             (x0 + x1) * 0.5f, 23.0f,
		             SMALLESTTEXT_X_SCALE, SMALLESTTEXT_Y_SCALE,
		             active ? CRGBA(15, 15, 15, 255) : CRGBA(215, 200, 160, 255),
		             false, true);
	}

	const MpMenuPageView page = BuildCurrentPage();
	ClampSelectionAndScroll(page);

	// Sub-banner: active variant & room/connection status
	CFont::SetFontStyle(FONT_BANK);
	NativeMpText(page.headerBanner, 40.0f, 48.0f,
	             SMALLESTTEXT_X_SCALE, SMALLESTTEXT_Y_SCALE, CRGBA(210, 195, 150, 255));

	if(gMp.confirmOpen){
		const bool isReloadCoop = (gMp.pendingAction == MpMenuRowAction::ReloadStoryCoopWorld);
		const bool isLeaveMp = (gMp.pendingAction == MpMenuRowAction::HostOrDisconnect && NetGameSession::IsActive());
		CSprite2d::DrawRect(CRect(X(50), Y(96), X(590), Y(260)), CRGBA(12, 16, 22, 220));
		CFont::SetFontStyle(FONT_LOCALE(FONT_HEADING));
		NativeMpText(isReloadCoop ? "CONFIRM CO-OP WORLD RELOAD" : "CONFIRM WORLD RELOAD", 320.0f, 112.0f,
		             BIGTEXT_X_SCALE, BIGTEXT_Y_SCALE, CRGBA(255, 217, 106, 255), false, true);
		CFont::SetFontStyle(FONT_BANK);
		NativeMpText(gMp.pendingLabel, 320.0f, 146.0f,
		             SMALLESTTEXT_X_SCALE, SMALLESTTEXT_Y_SCALE, CRGBA(225, 215, 185, 255), false, true);
		const char *noteText = isReloadCoop
			? "SERVER STAYS ONLINE - CONNECTED PLAYERS STAY JOINED"
			: (isLeaveMp ? "RESTORES TEMP SINGLEPLAYER SNAPSHOT"
			             : "SINGLEPLAYER STATE WILL BE AUTO-SAVED TO TEMP SLOT");
		NativeMpText(noteText, 320.0f, 166.0f,
		             SMALLESTTEXT_X_SCALE, SMALLESTTEXT_Y_SCALE, CRGBA(185, 175, 145, 255), false, true);

		const char *confirmBtn = isReloadCoop
			? "CONFIRM & RELOAD CO-OP WORLD"
			: (isLeaveMp ? "CONFIRM & LEAVE MULTIPLAYER" : "CONFIRM & ENTER MULTIPLAYER");
		const char *choices[2] = { confirmBtn, "CANCEL" };
		CFont::SetFontStyle(FONT_LOCALE(FONT_HEADING));
		for(int c = 0; c < 2; ++c){
			const float cy = 196.0f + c * 26.0f;
			const bool sel = (gMp.confirmSelection == c);
			if(sel)
				CSprite2d::DrawRect(CRect(X(90), Y(cy - 3.0f), X(550), Y(cy + 21.0f)), CRGBA(100, 200, 50, 65));
			NativeMpText(choices[c], 320.0f, cy, MEDIUMTEXT_X_SCALE, MEDIUMTEXT_Y_SCALE,
			             sel ? CRGBA(255, 217, 106, 255) : CRGBA(235, 170, 50, 255), false, true);
		}
	}else{
		// Grouped rows list
		const int totalRows = static_cast<int>(page.rows.size());
		const int endRow = std::min(totalRows, gMp.scroll + kRowsPerPage);
		for(int i = gMp.scroll; i < endRow; ++i){
			const MpMenuRow &row = page.rows[i];
			const float y = 72.0f + static_cast<float>(i - gMp.scroll) * 24.0f;
			if(row.isSectionHeader){
				CSprite2d::DrawRect(CRect(X(36), Y(y - 1.0f), X(604), Y(y + 17.0f)), CRGBA(30, 42, 56, 150));
				CFont::SetFontStyle(FONT_BANK);
				NativeMpText(row.label, 48.0f, y + 1.0f,
				             SMALLESTTEXT_X_SCALE, SMALLESTTEXT_Y_SCALE, CRGBA(145, 210, 245, 255));
				continue;
			}
			const bool selected = (i == gMp.selection);
			if(selected)
				CSprite2d::DrawRect(CRect(X(32), Y(y - 2.0f), X(608), Y(y + 19.0f)), CRGBA(100, 200, 50, 60));

			const CRGBA colour = !row.available
				? CRGBA(155, 145, 120, 255)
				: (selected ? CRGBA(255, 217, 106, 255) : CRGBA(235, 170, 50, 255));
			CFont::SetFontStyle(FONT_LOCALE(FONT_HEADING));
			NativeMpText(row.label, 48.0f, y, MEDIUMTEXT_X_SCALE, MEDIUMTEXT_Y_SCALE, colour);
			if(!row.value.empty()){
				const std::string valText = row.hasStepper ? ("< " + row.value + " >") : row.value;
				NativeMpText(valText, 592.0f, y, MEDIUMTEXT_X_SCALE, MEDIUMTEXT_Y_SCALE, colour, true);
			}
		}

		// Scroll position indicator
		if(totalRows > kRowsPerPage){
			char pgBuf[32]{};
			std::snprintf(pgBuf, sizeof(pgBuf), "%d / %d", gMp.selection + 1, totalRows);
			CFont::SetFontStyle(FONT_BANK);
			NativeMpText(pgBuf, 600.0f, 326.0f,
			             SMALLESTTEXT_X_SCALE, SMALLESTTEXT_Y_SCALE, CRGBA(210, 190, 145, 255), true);
		}
		if(!gMp.notice.empty()){
			CFont::SetFontStyle(FONT_BANK);
			NativeMpText(gMp.notice, 40.0f, 326.0f,
			             SMALLESTTEXT_X_SCALE, SMALLESTTEXT_Y_SCALE, CRGBA(165, 235, 165, 255));
		}
	}

	CFont::SetFontStyle(FONT_BANK);
	NativeMpText("L1/R1 (Q/E) TAB   STICK NAV/ADJUST   A SELECT   B BACK",
	             320.0f, 420.0f, SMALLESTTEXT_X_SCALE, SMALLESTTEXT_Y_SCALE, CRGBA(210, 190, 145, 255), false, true);
	CFont::DrawFonts();
	CFont::SetRightJustifyOff();
}

} // namespace androidgame
#endif
