// LovePad 2001 PDA apps: Game saves, Logs, Map, and Camera.
#include "common.h"
#if defined(GTA_VR_WEAPONS) && (defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP)))
#include "QuestPdaInternal.h"
#include "NetGameSession.h"
#include "rtpng.h"

namespace QuestPda {
namespace detail {

static void ClearNetConfirm();

// --- Helpers for GTA III strings, Save Slots, Map, Logs, Camera ---

std::string WideToCleanAscii(const wchar *w, bool stripColorMarkers) {
	if(!w) return {};
	std::string out;
	while(*w) {
		const uint16 ch = (uint16)(*w++);
		if(stripColorMarkers && ch == '~') {
			if(*w) ++w;
			if(*w == '~') ++w;
			continue;
		}
		if(ch == '\n' || ch == '\r' || ch == '\t') {
			out.push_back(' ');
		} else if(ch >= 32 && ch < 127) {
			out.push_back((char)ch);
		} else if(const char *folded = QuestPdaLayout::FoldLatin1ToAscii(ch)) {
			out.append(folded);
		} else if(ch == 0xA1u) {
			out.push_back('!');
		} else if(ch == 0xBFu) {
			out.push_back('?');
		} else if(ch == 0xB0u) {
			out.push_back('o');
		}
	}
	while(!out.empty() && out.back() == ' ') out.pop_back();
	return out;
}

void RefreshGameEntries() {
	PcSaveHelper.PopulateSlotInfo();
	gGameEntries.clear();

	if(gGameTab == 0) {
		// NEW / LOAD tab: New Game, blank spacer, Autosave, then Slots 1..8
		gGameEntries.push_back({ GameEntry::ActionNewGame, 0, "NEW GAME", "START", true });
		gGameEntries.push_back({ GameEntry::ActionSpacer, 0, "", "", false });

		// Probe autosave header without mutating streaming
		std::string autoMission = "EMPTY";
		std::string autoDate;
		bool autoValid = false;
		char autoPath[300] = {};
		if(GetSaveFileName(AUTOSAVE_SLOT, autoPath, sizeof(autoPath))) {
			int f = CFileMgr::OpenFile(autoPath, "rb");
			if(f != 0) {
				struct SaveDateTimeHdr {
					uint16_t wYear;
					uint16_t wMonth;
					uint16_t wDayOfWeek;
					uint16_t wDay;
					uint16_t wHour;
					uint16_t wMinute;
					uint16_t wSecond;
					uint16_t wMilliseconds;
				};
				static_assert(sizeof(SaveDateTimeHdr) == 16, "SaveDateTimeHdr must match SYSTEMTIME layout");
				struct {
					int32_t size;
					wchar FileName[24];
					SaveDateTimeHdr SaveDateTime;
				} hdr{};
				if(CFileMgr::Read(f, (char*)&hdr, sizeof(hdr)) == sizeof(hdr)) {
					hdr.FileName[23] = 0;
					std::string name = WideToCleanAscii(hdr.FileName);
					if(!name.empty()) {
						autoMission = name;
						autoValid = true;
						static const char *const kMonthKeys[12] = {
							"JAN", "FEB", "MAR", "APR", "MAY", "JUN",
							"JUL", "AUG", "SEP", "OCT", "NOV", "DEC"
						};
						std::string monthStr;
						if(hdr.SaveDateTime.wMonth >= 1 && hdr.SaveDateTime.wMonth <= 12) {
							monthStr = WideToCleanAscii(TheText.Get(kMonthKeys[hdr.SaveDateTime.wMonth - 1]));
						}
						char dbuf[40];
						if(!monthStr.empty()) {
							std::snprintf(dbuf, sizeof(dbuf), "%02d %s %04d %02d:%02d:%02d",
							              (int)hdr.SaveDateTime.wDay, monthStr.c_str(),
							              (int)hdr.SaveDateTime.wYear, (int)hdr.SaveDateTime.wHour,
							              (int)hdr.SaveDateTime.wMinute, (int)hdr.SaveDateTime.wSecond);
						} else {
							std::snprintf(dbuf, sizeof(dbuf), "%02d/%02d/%04d %02d:%02d:%02d",
							              (int)hdr.SaveDateTime.wDay, (int)hdr.SaveDateTime.wMonth,
							              (int)hdr.SaveDateTime.wYear, (int)hdr.SaveDateTime.wHour,
							              (int)hdr.SaveDateTime.wMinute, (int)hdr.SaveDateTime.wSecond);
						}
						autoDate = dbuf;
					}
				}
				CFileMgr::CloseFile(f);
			}
		}
		gGameEntries.push_back({
			GameEntry::ActionLoadAutosave, AUTOSAVE_SLOT,
			autoValid ? ("AUTOSAVE: " + autoMission) : "AUTOSAVE (EMPTY)",
			autoDate, autoValid
		});
		if(NetGameSession::Role() == NetGameSession::SessionRole::Offline) {
			const bool hasSnap = NetGameSession::HasQuickSnapshot();
			gGameEntries.push_back({
				GameEntry::ActionLoadQuickSnapshot, -2,
				hasSnap ? "QUICK-RESTORE SNAPSHOT" : "QUICK SNAPSHOT (EMPTY)",
				hasSnap ? NetGameSession::GetQuickSnapshotLabel() : "-",
				hasSnap
			});
		}

		for(int s = 0; s < SLOT_COUNT; ++s) {
			const int status = Slots[s + 1];
			std::string title;
			std::string date;
			bool ok = (status == SLOT_OK);
			if(status == SLOT_EMPTY) {
				char buf[32];
				std::snprintf(buf, sizeof(buf), "SLOT %d (EMPTY)", s + 1);
				title = buf;
			} else if(status == SLOT_INCOMPATIBLE) {
				title = WideToCleanAscii(GetNameOfSavedGame(s));
				if(title.empty()) title = "INCOMPATIBLE SAVE";
			} else if(status == SLOT_CORRUPTED) {
				char buf[32];
				std::snprintf(buf, sizeof(buf), "SLOT %d (CORRUPT)", s + 1);
				title = buf;
			} else {
				title = WideToCleanAscii(GetNameOfSavedGame(s));
				if(title.empty()) {
					char buf[32];
					std::snprintf(buf, sizeof(buf), "SAVE SLOT %d", s + 1);
					title = buf;
				}
				date = WideToCleanAscii(GetSavedGameDateAndTime(s));
			}
			gGameEntries.push_back({ GameEntry::ActionLoadSlot, s, title, date, ok });
		}
	} else if(gGameTab == 1) {
		// SAVE tab: quick-save anywhere (except on a mission / unavailable states)
		const bool canSave = CanQuickSaveGame();
		gGameLastCanQuickSave = canSave;
		if(NetGameSession::Role() == NetGameSession::SessionRole::Offline) {
			const bool canSnap = NetGameSession::CanSaveQuickSnapshot();
			gGameEntries.push_back({
				GameEntry::ActionSaveQuickSnapshot, -2,
				"QUICK-SAVE SNAPSHOT",
				canSnap ? (NetGameSession::HasQuickSnapshot() ? ("OVERWRITE " + NetGameSession::GetQuickSnapshotLabel()) : "SAVE NOW") : "UNAVAILABLE",
				canSnap
			});
		}
		if(!canSave) {
			const char *reason = CTheScripts::IsPlayerOnAMission()
				? "SAVE UNAVAILABLE DURING MISSION"
				: (CPad::bMissionCheatUsed ? "SAVE DISABLED (MISSION CHEAT)" : "SAVE CURRENTLY UNAVAILABLE");
			gGameEntries.push_back({ GameEntry::ActionNone, 0, reason, "", false });
			gGameEntries.push_back({ GameEntry::ActionSpacer, 0, "", "", false });
		}
		for(int s = 0; s < SLOT_COUNT; ++s) {
			const int status = Slots[s + 1];
			std::string title;
			std::string date;
			if(status == SLOT_EMPTY) {
				char buf[32];
				std::snprintf(buf, sizeof(buf), "SLOT %d (EMPTY)", s + 1);
				title = buf;
				if(canSave) date = "SAVE";
			} else if(status == SLOT_INCOMPATIBLE) {
				title = WideToCleanAscii(GetNameOfSavedGame(s));
				if(title.empty()) title = "INCOMPATIBLE SAVE";
				if(canSave) date = "OVERWRITE";
			} else if(status == SLOT_CORRUPTED) {
				char buf[32];
				std::snprintf(buf, sizeof(buf), "SLOT %d (CORRUPT)", s + 1);
				title = buf;
				if(canSave) date = "OVERWRITE";
			} else {
				title = WideToCleanAscii(GetNameOfSavedGame(s));
				if(title.empty()) {
					char buf[32];
					std::snprintf(buf, sizeof(buf), "SAVE SLOT %d", s + 1);
					title = buf;
				}
				date = WideToCleanAscii(GetSavedGameDateAndTime(s));
				if(date.empty() && canSave) date = "OVERWRITE";
			}
			gGameEntries.push_back({ GameEntry::ActionSaveSlot, s, title, date, canSave });
		}
	} else {
		// DELETE tab: manual save slots 1..8 (+ quick snapshot if present)
		if(NetGameSession::Role() == NetGameSession::SessionRole::Offline && NetGameSession::HasQuickSnapshot()) {
			gGameEntries.push_back({
				GameEntry::ActionDeleteQuickSnapshot, -2,
				"QUICK SNAPSHOT",
				NetGameSession::GetQuickSnapshotLabel(),
				true
			});
		}
		for(int s = 0; s < SLOT_COUNT; ++s) {
			const int status = Slots[s + 1];
			bool present = (status != SLOT_EMPTY);
			std::string title;
			std::string date;
			if(!present) {
				char buf[32];
				std::snprintf(buf, sizeof(buf), "SLOT %d (EMPTY)", s + 1);
				title = buf;
			} else {
				title = WideToCleanAscii(GetNameOfSavedGame(s));
				if(title.empty()) {
					char buf[32];
					std::snprintf(buf, sizeof(buf), "SAVE SLOT %d", s + 1);
					title = buf;
				}
				date = WideToCleanAscii(GetSavedGameDateAndTime(s));
			}
			gGameEntries.push_back({ GameEntry::ActionDeleteSlot, s, title, date, present });
		}
	}
	gGameSelection = std::clamp(gGameSelection, 0, std::max(0, (int)gGameEntries.size() - 1));
	gGameScroll = std::clamp(gGameScroll, 0, std::max(0, (int)gGameEntries.size() - AppRowsVisible));
}

void RefreshLogsRows() {
	gLogsRows.clear();
	gLogsHeader.clear();
	if(gLogsTab == 0) {
		std::string rating = WideToCleanAscii(CStats::FindCriminalRatingString());
		char hdr[96];
		std::snprintf(hdr, sizeof(hdr), "CRIMINAL RATING: %s (%d)",
		              rating.empty() ? "NONE" : rating.c_str(),
		              (int)CStats::FindCriminalRatingNumber());
		gLogsHeader = hdr;

		const int totalStats = FrontEndMenuManager.ConstructStatLine(99999);
		for(int r = 0; r < totalStats; ++r) {
			FrontEndMenuManager.ConstructStatLine(r);
			std::string left = WideToCleanAscii(gUString);
			std::string right = WideToCleanAscii(gUString2);
			if(left.empty() && right.empty()) continue;
			QuestPdaUi::RowView rv;
			rv.label = left;
			rv.value = right;
			rv.available = true;
			gLogsRows.push_back(std::move(rv));
		}
	} else if(gLogsTab == 1) {
		for(int i = NUMPREVIOUSBRIEFS - 1; i >= 0; --i) {
			const tPreviousBrief &brief = CMessages::PreviousBriefs[i];
			if(!brief.m_pText) continue;
			CMessages::InsertNumberInString(brief.m_pText,
				brief.m_nNumber[0], brief.m_nNumber[1], brief.m_nNumber[2],
				brief.m_nNumber[3], brief.m_nNumber[4], brief.m_nNumber[5], gUString);
			CMessages::InsertStringInString(gUString, brief.m_pString);
			CMessages::InsertPlayerControlKeysInString(gUString);
			std::string text = WideToCleanAscii(gUString, true);
			if(text.empty()) continue;
			// Word-wrap to ~54 chars per line so scale 2 fits cleanly
			size_t pos = 0;
			bool firstLine = true;
			while(pos < text.size()) {
				size_t take = std::min<size_t>(54, text.size() - pos);
				if(pos + take < text.size()) {
					size_t sp = text.rfind(' ', pos + take);
					if(sp != std::string::npos && sp > pos) {
						take = sp - pos;
					}
				}
				std::string line = text.substr(pos, take);
				while(!line.empty() && line.front() == ' ') line.erase(line.begin());
				if(!line.empty()) {
					QuestPdaUi::RowView rv;
					rv.label = firstLine ? ("* " + line) : ("  " + line);
					rv.available = true;
					gLogsRows.push_back(std::move(rv));
					firstLine = false;
				}
				pos += take;
				while(pos < text.size() && text[pos] == ' ') ++pos;
			}
			gLogsRows.push_back({ "", "", false, false, false, -1.0f });
		}
		if(gLogsRows.empty()) {
			gLogsRows.push_back({ "NO RECENT BRIEF MESSAGES", "", false, false, false, -1.0f });
		}
	} else if(gLogsTab == 2) {
		auto &inbox = QuestPagerInbox::Instance();
		inbox.MarkAllRead();
		const size_t n = inbox.Count();
		for(size_t i = 0; i < n; ++i) {
			const auto *entry = inbox.GetNewestFirst(i);
			if(!entry || entry->text.empty()) continue;
			const std::string stamp = QuestPagerInbox::FormatTimestamp(entry->hour, entry->minute);
			const std::string &text = entry->text;
			size_t pos = 0;
			bool firstLine = true;
			while(pos < text.size()) {
				size_t take = std::min<size_t>(48, text.size() - pos);
				if(pos + take < text.size()) {
					size_t sp = text.rfind(' ', pos + take);
					if(sp != std::string::npos && sp > pos)
						take = sp - pos;
				}
				std::string line = text.substr(pos, take);
				while(!line.empty() && line.front() == ' ') line.erase(line.begin());
				if(!line.empty()) {
					QuestPdaUi::RowView rv;
					rv.label = firstLine ? ("[" + stamp + "] " + line) : ("        " + line);
					rv.available = true;
					gLogsRows.push_back(std::move(rv));
					firstLine = false;
				}
				pos += take;
				while(pos < text.size() && text[pos] == ' ') ++pos;
			}
			gLogsRows.push_back({ "", "", false, false, false, -1.0f });
		}
		if(gLogsRows.empty()) {
			gLogsRows.push_back({ "NO PAGER MESSAGES YET", "", false, false, false, -1.0f });
		}
	}
	const int visCap = (gLogsTab == 0 && !gLogsHeader.empty()) ? (AppRowsVisible - 1) : AppRowsVisible;
	gLogsSelection = std::clamp(gLogsSelection, 0, std::max(0, (int)gLogsRows.size() - 1));
	gLogsScroll = std::clamp(gLogsScroll, 0, std::max(0, (int)gLogsRows.size() - visCap));
}

void EnsureMapTextures() {
	if(gMapTxdAttempted) return;
	gMapTxdAttempted = true;
	const char *kTiles[9][2] = {
		{"mapTop01", "mapTop01A"}, {"mapTop02", "mapTop02A"}, {"mapTop03", "mapTop03A"},
		{"mapMid01", "mapMid01A"}, {"mapMid02", "mapMid02A"}, {"mapMid03", "mapMid03A"},
		{"mapBot01", "mapBot01A"}, {"mapBot02", "mapBot02A"}, {"mapBot03", "mapBot03A"},
	};
	gMapTxdSlot = CTxdStore::FindTxdSlot("pda_map");
	if(gMapTxdSlot == -1) gMapTxdSlot = CTxdStore::AddTxdSlot("pda_map");
	if(gMapTxdSlot == -1) return;

	bool loaded = false;
	const char *hdMapPath =
#ifdef __ANDROID__
		QuestUpstate::Active() ? "models/menu_map_upstate_quest.txd" : "models/menu_map_quest.txd";
#else
		QuestUpstate::Active() ? "models/menu_map_upstate_pcvr.txd" : "models/menu_map_pcvr.txd";
#endif
	char resolvedHdMapPath[1024];
	const char *openHdMapPath = ModelSets::ResolveAssetPath(hdMapPath, resolvedHdMapPath, sizeof(resolvedHdMapPath));
	RwStream *hdMapStream = RwStreamOpen(rwSTREAMFILENAME, rwSTREAMREAD, openHdMapPath);
	if(hdMapStream == nil && openHdMapPath != hdMapPath)
		hdMapStream = RwStreamOpen(rwSTREAMFILENAME, rwSTREAMREAD, hdMapPath);
	if(hdMapStream != nil) {
		loaded = CTxdStore::LoadTxd(gMapTxdSlot, hdMapStream);
		RwStreamClose(hdMapStream, nil);
	}
	if(!loaded && !CTxdStore::LoadTxd(gMapTxdSlot, "MODELS/MENU.TXD")) {
		return;
	}
	CTxdStore::AddRef(gMapTxdSlot);
	CTxdStore::PushCurrentTxd();
	CTxdStore::SetCurrentTxd(gMapTxdSlot);
	for(int i = 0; i < 9; ++i) {
		gMapTiles[i] = RwTextureRead(kTiles[i][0], kTiles[i][1]);
		if(gMapTiles[i]) RwTextureSetAddressing(gMapTiles[i], rwTEXTUREADDRESSCLAMP);
	}
	CTxdStore::PopCurrentTxd();
}

void ReleaseMapTextures() {
	for(int i = 0; i < 9; ++i) {
		if(gMapTiles[i]) {
			RwTextureDestroy(gMapTiles[i]);
			gMapTiles[i] = nil;
		}
	}
	if(gMapTxdSlot != -1) {
		CTxdStore::RemoveRef(gMapTxdSlot);
		gMapTxdSlot = -1;
	}
	gMapTxdAttempted = false;
}

void RecenterMapOnPlayer() {
	const CVector pos = FindPlayerCoors();
	gMapCenterX = std::clamp(pos.x, -2000.0f, 2000.0f);
	gMapCenterY = std::clamp(pos.y, -2000.0f, 2000.0f);
}

bool HasMapWaypoint() {
#ifdef MENU_MAP
	return CRadar::TargetMarkerId != -1;
#else
	return false;
#endif
}

void ClearMapWaypoint() {
#ifdef MENU_MAP
	if(CRadar::TargetMarkerId != -1) {
		CRadar::ToggleTargetMarker(0.0f, 0.0f);
	}
#endif
}

void PlaceMapWaypoint(float wx, float wy) {
#ifdef MENU_MAP
	wx = std::clamp(wx, -2000.0f, 2000.0f);
	wy = std::clamp(wy, -2000.0f, 2000.0f);
	if(CRadar::TargetMarkerId != -1) {
		CRadar::ToggleTargetMarker(0.0f, 0.0f);
	}
	CRadar::ToggleTargetMarker(wx, wy);
#else
	(void)wx;
	(void)wy;
#endif
}

float GetMapRotationRadians() {
	if(!gMapAutoRotate) return 0.0f;
	if(gVrFirstPersonActive) {
		float vr[3], vu[3], vf[3], vp[3];
		if(rw::vulkan::getFirstPersonViewFrame(vr, vu, vf, vp)) {
			if(vf[0] * vf[0] + vf[1] * vf[1] > 1.0e-4f) {
				return std::atan2(-vf[0], vf[1]);
			}
		}
	}
	const CVector &camFwd = TheCamera.GetForward();
	if(camFwd.x * camFwd.x + camFwd.y * camFwd.y > 1.0e-4f) {
		return std::atan2(-camFwd.x, camFwd.y);
	}
	return FindPlayerHeading();
}

void MapPixelToWorld(float px, float py, float &wxOut, float &wyOut) {
	const Rect &vp = MapViewportRect;
	const float vpCx = (vp.left + vp.right) * 0.5f;
	const float vpCy = (vp.top + vp.bottom) * 0.5f;
	const float worldPerPx = kMapWorldSize / (kMapSpanPxAt1x * gMapZoom);
	const float mx = (px - vpCx) * worldPerPx;
	const float my = -(py - vpCy) * worldPerPx;
	const float rot = GetMapRotationRadians();
	const float c = std::cos(rot);
	const float s = std::sin(rot);
	const float dxW = mx * c - my * s;
	const float dyW = mx * s + my * c;
	wxOut = std::clamp(gMapCenterX + dxW, -2000.0f, 2000.0f);
	wyOut = std::clamp(gMapCenterY + dyW, -2000.0f, 2000.0f);
}

void StepMapZoom(int direction) {
	const float nextNorm = MapZoomToNormalized(gMapZoom) + (float)direction * (1.0f / 12.0f);
	gMapZoom = MapZoomFromNormalized(nextNorm);
}

void ToggleMapTrackAction() {
	gMapTracking = !gMapTracking;
	if(gMapTracking) {
		gMapMarkMode = false;
		RecenterMapOnPlayer();
		std::snprintf(gNotice, sizeof(gNotice), "MAP TRACKING ON");
	} else {
		std::snprintf(gNotice, sizeof(gNotice), "MAP TRACKING OFF");
	}
}

void ToggleMapAutoRotateAction() {
	gMapAutoRotate = !gMapAutoRotate;
	SaveSettings();
	std::snprintf(gNotice, sizeof(gNotice), "%s",
	              gMapAutoRotate ? "MAP AUTOROTATE ON" : "MAP AUTOROTATE OFF");
}

void ToggleMapMarkAction() {
	if(gMapMarkMode) {
		gMapMarkMode = false;
		std::snprintf(gNotice, sizeof(gNotice), "WAYPOINT PLACEMENT CANCELLED");
	} else if(HasMapWaypoint()) {
		ClearMapWaypoint();
		std::snprintf(gNotice, sizeof(gNotice), "WAYPOINT CLEARED | PRESS X AGAIN TO MARK");
	} else {
		gMapMarkMode = true;
		gMapTracking = false;
		std::snprintf(gNotice, sizeof(gNotice), "MARK MODE | TAP MAP TO PLACE WAYPOINT");
	}
}

void SwitchApp(int newApp) {
	newApp = ClampApp(newApp);
	gModal = ModalNone;
	gMapMarkMode = false;
	gMapSuppressDragUntilLift = false;
	gActiveApp = newApp;
	gScrollOffset = 0;
	if(newApp == AppGame) {
		RefreshGameEntries();
	} else if(newApp == AppMap) {
		EnsureMapTextures();
		if(gMapTracking || gMapNeedsCenter) {
			RecenterMapOnPlayer();
			gMapNeedsCenter = false;
			gMapHasCenteredOnce = true;
		}
	} else if(newApp == AppMusic) {
		QuestPortableAudio::RefreshTracks();
	} else if(newApp == AppCamera) {
		RefreshCameraGallery();
	} else if(newApp == AppLogs) {
		RefreshLogsRows();
	} else if(newApp == AppNet) {
		ClearNetConfirm();
		NetGameSession::TriggerLanScan();
		RefreshNetRows();
	}
	gTextureDirty = true;
}

void TriggerCameraCapture() {
	int32 sceneW = 1920, sceneH = 1080;
	rw::vulkan::getSceneResolution(&sceneW, &sceneH);
	const int32 capH = std::clamp(std::max(sceneH, (int32)1080), (int32)1080, (int32)2160);
	int32 capW = ((int32)std::round((float)capH * CameraAspectRatio(gCamAspect)) + 1) & ~1;
	capW = std::clamp(capW, (int32)64, (int32)2560);
	if(rw::vulkan::requestPdaCameraCapture(capW, capH)) {
		gCamFlash = 1.0f;
		DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
		gCamToast = "CAPTURING PHOTO...";
		gCamToastUntil = Now() + 2.0;
		gTextureDirty = true;
	}
}

void PollCameraCapture() {
	if(gCamSaveResultPending && gCamSaveDone.load()) {
		if(gCamSaveThread.joinable()) gCamSaveThread.join();
		gCamSaveResultPending = false;
		if(gCamSavedSuccess) {
			gCamToast = "SAVED: " + gCamSavedFilename;
			RefreshCameraGallery();
		} else {
			gCamToast = "CAPTURE SAVE FAILED";
		}
		gCamToastUntil = Now() + 3.0;
		gTextureDirty = true;
	}

	uint8 *rgba = nil;
	int32 w = 0, h = 0;
	if(rw::vulkan::pollPdaCameraCapture(&rgba, &w, &h)) {
		if(gCamSaveThread.joinable()) gCamSaveThread.join();

		const char *root = platform::storageRoot();
		if(!root || !root[0]) root = platform::gameDataRoot();
#ifdef _WIN32
		std::filesystem::path dir = std::filesystem::u8path(root ? root : ".") / "captures";
#else
		std::filesystem::path dir = std::filesystem::path(root ? root : ".") / "captures";
#endif
		std::error_code ec;
		std::filesystem::create_directories(dir, ec);

		std::time_t t = std::time(nullptr);
		std::tm tmBuf{};
#ifdef _WIN32
		localtime_s(&tmBuf, &t);
#else
		localtime_r(&t, &tmBuf);
#endif
		char stamp[32];
		std::snprintf(stamp, sizeof(stamp), "capture-%04d%02d%02d-%02d%02d%02d",
		              tmBuf.tm_year + 1900, tmBuf.tm_mon + 1, tmBuf.tm_mday,
		              tmBuf.tm_hour, tmBuf.tm_min, tmBuf.tm_sec);
		std::string filename = std::string(stamp) + ".png";
		std::filesystem::path fullPath = dir / filename;
		for(int n = 1; std::filesystem::exists(fullPath, ec) && n < 100; ++n) {
			filename = std::string(stamp) + "-" + std::to_string(n) + ".png";
			fullPath = dir / filename;
		}

		gCamSavedFilename = filename;
		gCamSaveDone.store(false);
		gCamSaveResultPending = true;
#ifdef _WIN32
		const std::string pathStr = fullPath.u8string();
#else
		const std::string pathStr = fullPath.string();
#endif
		gCamSaveThread = std::thread([rgba, w, h, pathStr]() {
			const bool ok = rw::vulkan::writeRgbaPng(pathStr.c_str(), rgba, w, h) != 0;
			rw::vulkan::releasePdaCameraCapture(rgba);
			gCamSavedSuccess = ok;
			gCamSaveDone.store(true);
		});
	}
}

void ExecuteModalOk() {
	const ModalKind kind = gModal;
	const int slot = gModalSlot;
	gModal = ModalNone;
	gTextureDirty = true;

	if(kind == ModalNewGame) {
		QuestPortableAudio::Stop();
		androidgame::VrClosePdaMenu();
		OnMenuClosed();
		gPendingTransitionKind = 1;
		gPendingTransitionSlot = 0;
	} else if(kind == ModalLoadSlot) {
		char probeName[sizeof(LoadFileName)] = {};
		if(CheckDataNotCorrupt(slot, probeName)) {
			QuestPortableAudio::Stop();
			androidgame::VrClosePdaMenu();
			OnMenuClosed();
			gPendingTransitionKind = 2;
			gPendingTransitionSlot = slot;
		} else {
			std::snprintf(gNotice, sizeof(gNotice), "SAVE SLOT CORRUPT OR INVALID");
		}
	} else if(kind == ModalSaveSlot) {
		if(!CanQuickSaveGame()) {
			DMAudio.PlayFrontEndSound(SOUND_FRONTEND_FAIL, 0);
			RefreshGameEntries();
			std::snprintf(gNotice, sizeof(gNotice), "SAVE UNAVAILABLE RIGHT NOW");
		} else if(QuickSaveToSlot(slot)) {
			DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_SETTING_CHANGE, 0);
			RefreshGameEntries();
			std::snprintf(gNotice, sizeof(gNotice), "SAVED TO SLOT %d", slot + 1);
		} else {
			DMAudio.PlayFrontEndSound(SOUND_FRONTEND_FAIL, 0);
			RefreshGameEntries();
			std::snprintf(gNotice, sizeof(gNotice), "SAVE GAME FAILED");
		}
	} else if(kind == ModalDeleteSlot) {
		if(PcSaveHelper.DeleteSlot(slot)) {
			RefreshGameEntries();
			std::snprintf(gNotice, sizeof(gNotice), "DELETED SAVE SLOT %d", slot + 1);
		} else {
			std::snprintf(gNotice, sizeof(gNotice), "DELETE SAVE FAILED");
		}
	} else if(kind == ModalDeleteInputProfile) {
		if(androidgame::VrControlsDeleteActiveProfileConfirmed()) {
			std::snprintf(gNotice, sizeof(gNotice), "INPUT PROFILE DELETED");
		}
	} else if(kind == ModalDeletePhoto) {
		if(gCamGalleryIndex >= 0 && gCamGalleryIndex < (int)gCamGalleryFiles.size()) {
			std::error_code ec;
			const std::string doomed = gCamGalleryFiles[gCamGalleryIndex];
			ReleaseCameraGalleryRaster();
			if(std::filesystem::remove(std::filesystem::path(doomed), ec) && !ec) {
				std::snprintf(gNotice, sizeof(gNotice), "PHOTO DELETED");
			} else {
				std::snprintf(gNotice, sizeof(gNotice), "DELETE PHOTO FAILED");
			}
			RefreshCameraGallery();
		}
	}
}

void ReleaseCameraGalleryRaster() {
	if(gCamGalleryRaster != nil) {
		RwRasterDestroy(gCamGalleryRaster);
		gCamGalleryRaster = nil;
	}
	gCamGalleryLoadedPath.clear();
}

void RefreshCameraGallery() {
	gCamGalleryFiles.clear();
	const char *root = platform::storageRoot();
	if(!root || !root[0]) root = platform::gameDataRoot();
	if(root && root[0]) {
		std::error_code ec;
		const std::filesystem::path dir = std::filesystem::path(root) / "captures";
		if(std::filesystem::exists(dir, ec) && std::filesystem::is_directory(dir, ec)) {
			for(const auto &ent : std::filesystem::directory_iterator(dir, ec)) {
				if(!ent.is_regular_file(ec)) continue;
				std::string ext = ent.path().extension().string();
				for(char &c : ext) c = (char)std::tolower((unsigned char)c);
				if(ext == ".png") {
#ifdef _WIN32
					gCamGalleryFiles.push_back(ent.path().u8string());
#else
					gCamGalleryFiles.push_back(ent.path().string());
#endif
				}
			}
		}
	}
	// Newest-first lexicographic sort (matches capture-YYYYMMDD-HHMMSS.png naming).
	std::sort(gCamGalleryFiles.begin(), gCamGalleryFiles.end(), std::greater<std::string>());
	if(gCamGalleryFiles.empty()) {
		gCamGalleryIndex = 0;
		ReleaseCameraGalleryRaster();
	} else {
		gCamGalleryIndex = std::clamp(gCamGalleryIndex, 0, (int)gCamGalleryFiles.size() - 1);
	}
}

void StepCameraGallery(int delta) {
	if(gCamGalleryFiles.empty()) return;
	const int n = (int)gCamGalleryFiles.size();
	gCamGalleryIndex = (gCamGalleryIndex + n + (delta % n)) % n;
	gTextureDirty = true;
}

RwRaster *GetCameraGalleryRaster() {
	if(gCamGalleryFiles.empty()) {
		ReleaseCameraGalleryRaster();
		return nil;
	}
	gCamGalleryIndex = std::clamp(gCamGalleryIndex, 0, (int)gCamGalleryFiles.size() - 1);
	const std::string &path = gCamGalleryFiles[gCamGalleryIndex];
	if(gCamGalleryRaster != nil && gCamGalleryLoadedPath == path)
		return gCamGalleryRaster;
	ReleaseCameraGalleryRaster();
	RwImage *img = RtPNGImageRead(path.c_str());
	if(!img)
		return nil;
	RwInt32 w = 0, h = 0, d = 0, flags = 0;
	RwImageFindRasterFormat(img, rwRASTERTYPETEXTURE, &w, &h, &d, &flags);
	RwRaster *ras = RwRasterCreate(w, h, d, flags);
	if(ras) {
		RwRasterSetFromImage(ras, img);
		gCamGalleryRaster = ras;
		gCamGalleryLoadedPath = path;
	}
	RwImageDestroy(img);
	return gCamGalleryRaster;
}


enum class NetRowAction : uint8_t {
	None = 0,
	HostOrDisconnect,
	CycleMode,
	CycleArena,
	CycleTraffic,
	CycleWanted,
	CycleMaxWanted,
	CycleCheats,
	CycleUnlockIslands,
	CycleStealthRuleset,
	CycleFriendlyFire,
	CycleMinPlayers,
	CycleTargetRounds,
	CycleKillLimit,
	CycleTimeLimit,
	CycleObjectiveTarget,
	CycleRaceVehicleClass,
	CycleStrictEvenTeams,
	SwitchTeam,
	HostForceStart,
	HostRestartMatch,
	HostAutoBalance,
	CycleVoice,
	CycleVoiceInputMode,
	CycleMasterVoiceVolume,
	CycleNameplates,
	CycleAvatarModel,
	CyclePeerVoiceVolume,
	SendPing,
	ResetRaceCar,
	ScanLan,
	CycleDirectIpOctet,
	DirectConnect,
	JoinRoomCode,
	JoinLanServer,
	CycleCoopActivity,
	CycleInviteOnly,
	CycleLobbyPassword,
	CycleJoinPassword,
	SaveFavorite,
	JoinFavorite,
	SoloStopArcade,
	SoloStartWave,
	SoloCycleWaveArena,
	SoloStartRampage,
	SoloStartVigilante,
	SoloStartParamedic,
	SoloStartFirefighter,
	SoloStartTaxi,
	SoloStartRace,
	SoloResetRaceCar,
	SoloCycleRaceArena,
	SoloCycleRaceVehicle,
	SoloCycleRaceLaps,
	SoloToggleAllIslands,
	SoloToggleEvasionDecay,
	SoloSaveQuickSnapshot,
	SoloRestoreQuickSnapshot,
	SoloPlacePing,
	SoloClearPing,
	SoloUnflipCar,
	SoloToggleAutoUnflip,
	ConfirmTransition,
	CancelTransition
};

struct NetRowBinding {
	NetRowAction action = NetRowAction::None;
	int lanIndex = -1;
};

struct NetPendingConfirm {
	enum class Kind : uint8_t { None = 0, Host, DirectConnect, JoinRoomCode, JoinLan, Disconnect };
	Kind kind = Kind::None;
	lcvr::net::GameModeId mode = lcvr::net::GameModeId::FreeRoamCoop;
	lcvr::net::ArenaMapId arena = lcvr::net::ArenaMapId::LibertyCity;
	std::string hostIp;
	uint16_t port = lcvr::net::kDefaultGamePort;
	std::string roomCode;
	std::string label;
	bool Active() const { return kind != Kind::None; }
	void Clear() { *this = NetPendingConfirm{}; }
};

static std::vector<NetRowBinding> gNetRowBindings;
static NetPendingConfirm gNetConfirm;

static void ClearNetConfirm() { gNetConfirm.Clear(); }

void RefreshNetRows() {
	gNetRows.clear();
	gNetRowBindings.clear();
	const auto snap = NetGameSession::GetUiSnapshot();

	auto pushRow = [&](const std::string &label, const std::string &value,
	                   bool available = true, NetRowAction action = NetRowAction::None, int lanIndex = -1) {
		QuestPdaUi::RowView rv;
		rv.label = label;
		rv.value = value;
		rv.available = available;
		rv.selected = (gLockMode && (int)gNetRows.size() == gNetSelection);
		rv.hasStepper = available && (
			action == NetRowAction::CycleMode ||
			action == NetRowAction::CycleArena ||
			action == NetRowAction::CycleTraffic ||
			action == NetRowAction::CycleWanted ||
			action == NetRowAction::CycleMaxWanted ||
			action == NetRowAction::CycleCheats ||
			action == NetRowAction::CycleUnlockIslands ||
			action == NetRowAction::CycleStealthRuleset ||
			action == NetRowAction::CycleFriendlyFire ||
			action == NetRowAction::CycleMinPlayers ||
			action == NetRowAction::CycleTargetRounds ||
			action == NetRowAction::CycleKillLimit ||
			action == NetRowAction::CycleTimeLimit ||
			action == NetRowAction::CycleObjectiveTarget ||
			action == NetRowAction::CycleRaceVehicleClass ||
			action == NetRowAction::CycleStrictEvenTeams ||
			action == NetRowAction::SwitchTeam ||
			action == NetRowAction::CycleVoice ||
			action == NetRowAction::CycleVoiceInputMode ||
			action == NetRowAction::CycleMasterVoiceVolume ||
			action == NetRowAction::CycleNameplates ||
			action == NetRowAction::CycleAvatarModel ||
			action == NetRowAction::CyclePeerVoiceVolume ||
			action == NetRowAction::CycleCoopActivity ||
			action == NetRowAction::CycleInviteOnly ||
			action == NetRowAction::CycleLobbyPassword ||
			action == NetRowAction::CycleJoinPassword ||
			action == NetRowAction::CycleDirectIpOctet ||
			action == NetRowAction::SoloCycleWaveArena ||
			action == NetRowAction::SoloCycleRaceArena ||
			action == NetRowAction::SoloCycleRaceVehicle ||
			action == NetRowAction::SoloCycleRaceLaps ||
			action == NetRowAction::SoloToggleAllIslands ||
			action == NetRowAction::SoloToggleEvasionDecay ||
			action == NetRowAction::SoloToggleAutoUnflip);
		gNetRows.push_back(std::move(rv));
		gNetRowBindings.push_back({ action, lanIndex });
	};

	if(gNetConfirm.Active()) {
		if(gNetConfirm.kind == NetPendingConfirm::Kind::Disconnect) {
			gNetHeader = "LEAVE MULTIPLAYER & RESTORE SINGLEPLAYER?";
			pushRow("CONFIRM LEAVE", "RETURN TO SP", true, NetRowAction::ConfirmTransition);
			pushRow("CANCEL", "STAY IN MP", true, NetRowAction::CancelTransition);
			pushRow("NOTE", "RESTORES TEMP SP SNAPSHOT", false);
		} else {
			gNetHeader = "ENTER MULTIPLAYER SESSION?";
			pushRow("CONFIRM ENTER", "ENTER MP NOW", true, NetRowAction::ConfirmTransition);
			pushRow("CANCEL", "STAY IN SP", true, NetRowAction::CancelTransition);
			pushRow("TARGET", gNetConfirm.label, false);
			pushRow("AUTO-SAVE", "SP SAVED TO TEMP SLOT", false);
		}
		if(!gNetRows.empty()) {
			gNetSelection = std::clamp(gNetSelection, 0, (int)gNetRows.size() - 1);
			gNetScroll = 0;
		}
		return;
	}

	char hdr[96];
	if(snap.role == NetGameSession::SessionRole::Offline) {
		std::snprintf(hdr, sizeof(hdr), "OFFLINE | HOST OR SCAN LAN TO PLAY");
	} else {
		std::snprintf(hdr, sizeof(hdr), "%s | ROOM %s | %u/%u PLAYERS",
		              snap.role == NetGameSession::SessionRole::HostListenServer ? "HOST" : "CLIENT",
		              snap.roomCode.empty() ? "----" : snap.roomCode.c_str(),
		              static_cast<unsigned>(snap.activePlayers),
		              static_cast<unsigned>(snap.maxPlayers));
	}
	gNetHeader = hdr;

	const bool editableOffline = (snap.role == NetGameSession::SessionRole::Offline);
	if(gNetTab == 0) {
		// LOBBY tab
		if(editableOffline) {
			pushRow("START LISTEN SERVER", "HOST NOW", true, NetRowAction::HostOrDisconnect);
		} else {
			pushRow("DISCONNECT SESSION", "LEAVE", true, NetRowAction::HostOrDisconnect);
		}
		pushRow("GAME MODE", lcvr::net::GameModeDisplayName(snap.selectedMode), editableOffline, NetRowAction::CycleMode);
		if(snap.selectedMode == lcvr::net::GameModeId::FenTy0_Deathmatch ||
		   snap.selectedMode == lcvr::net::GameModeId::FenTy2_TeamDeathmatch) {
			pushRow("STEALTH RULESET", snap.selectedStealthRuleset ? "ON (NIGHT/FOG)" : "OFF", editableOffline, NetRowAction::CycleStealthRuleset);
			char killBuf[24];
			std::snprintf(killBuf, sizeof(killBuf), "%u KILLS", static_cast<unsigned>(snap.selectedKillLimit));
			pushRow("KILL LIMIT", killBuf, editableOffline, NetRowAction::CycleKillLimit);
		}
		if(snap.selectedMode == lcvr::net::GameModeId::FreeRoamCoop) {
			pushRow("FRIENDLY FIRE", snap.selectedFriendlyFire ? "ON (CO-OP PVP)" : "OFF", editableOffline, NetRowAction::CycleFriendlyFire);
		}
		if(lcvr::net::IsPvpCombatMode(snap.selectedMode)) {
			char timeBuf[24];
			std::snprintf(timeBuf, sizeof(timeBuf), "%u MIN", static_cast<unsigned>(snap.selectedTimeLimitMin));
			pushRow("TIME LIMIT", timeBuf, editableOffline, NetRowAction::CycleTimeLimit);
			char minBuf[24];
			std::snprintf(minBuf, sizeof(minBuf), "%u PLAYERS", static_cast<unsigned>(snap.selectedMinPlayers));
			pushRow("MIN PLAYERS", minBuf, editableOffline, NetRowAction::CycleMinPlayers);
			const uint16_t effObjTgt = (snap.selectedObjectiveTarget > 0u)
				? snap.selectedObjectiveTarget
				: lcvr::net::DefaultObjectiveTargetForMode(snap.selectedMode);
			if(snap.selectedMode == lcvr::net::GameModeId::FenTy4_StashTheCash) {
				char objBuf[24];
				std::snprintf(objBuf, sizeof(objBuf), "$%u", static_cast<unsigned>(effObjTgt));
				pushRow("CASH TARGET", objBuf, editableOffline, NetRowAction::CycleObjectiveTarget);
			} else if(snap.selectedMode == lcvr::net::GameModeId::FenTy5_CaptureTheFlag) {
				char objBuf[24];
				std::snprintf(objBuf, sizeof(objBuf), "%u CAPS", static_cast<unsigned>(effObjTgt));
				pushRow("FLAG CAPTURES", objBuf, editableOffline, NetRowAction::CycleObjectiveTarget);
			} else if(snap.selectedMode == lcvr::net::GameModeId::FenTy6_RatRace) {
				char objBuf[24];
				std::snprintf(objBuf, sizeof(objBuf), "%u SEC", static_cast<unsigned>(effObjTgt));
				pushRow("HOLD TARGET", objBuf, editableOffline, NetRowAction::CycleObjectiveTarget);
			} else if(snap.selectedMode == lcvr::net::GameModeId::FenTy7_Domination) {
				char objBuf[24];
				std::snprintf(objBuf, sizeof(objBuf), "%u PTS", static_cast<unsigned>(effObjTgt));
				pushRow("SCORE TARGET", objBuf, editableOffline, NetRowAction::CycleObjectiveTarget);
			} else if(snap.selectedMode == lcvr::net::GameModeId::GtaRace) {
				char objBuf[24];
				std::snprintf(objBuf, sizeof(objBuf), "%u %s", static_cast<unsigned>(effObjTgt), effObjTgt == 1u ? "LAP" : "LAPS");
				pushRow("RACE LAPS", objBuf, editableOffline, NetRowAction::CycleObjectiveTarget);
				pushRow("RACE VEHICLE", lcvr::net::RaceVehicleClassName(snap.selectedRaceVehicleClass), editableOffline, NetRowAction::CycleRaceVehicleClass);
			} else if(snap.selectedMode == lcvr::net::GameModeId::CopsAndCrooks) {
				char rndBuf[24];
				std::snprintf(rndBuf, sizeof(rndBuf), "%u ROUNDS", static_cast<unsigned>(snap.selectedTargetRounds));
				pushRow("MATCH ROUNDS", rndBuf, editableOffline, NetRowAction::CycleTargetRounds);
			}
			if(lcvr::net::IsTeamGameMode(snap.selectedMode)) {
				pushRow("TEAM BALANCE", snap.selectedRequireStrictEvenTeams ? "STRICT EVEN" : "WITHIN 1", editableOffline, NetRowAction::CycleStrictEvenTeams);
			}
		}
		if(snap.connected && lcvr::net::IsTeamGameMode(snap.selectedMode) && !lcvr::net::IsCooperativeMode(snap.selectedMode)) {
			const char *curTeamStr = (snap.selectedMode == lcvr::net::GameModeId::CopsAndCrooks)
				? ((snap.localTeamId % 2u) == 0u ? "CROOKS" : "COPS")
				: ((snap.localTeamId % 2u) == 0u ? "RED TEAM" : "BLUE TEAM");
			pushRow("MY TEAM", curTeamStr, true, NetRowAction::SwitchTeam);
		}
		pushRow("ARENA MAP", lcvr::net::ArenaDisplayName(snap.selectedArena), editableOffline, NetRowAction::CycleArena);
		const char *trafficLabel =
			snap.selectedTraffic == lcvr::net::TrafficDensityMode::Off ? "OFF" :
			(snap.selectedTraffic == lcvr::net::TrafficDensityMode::Low ? "LOW" : "NORMAL");
		pushRow("AMBIENT TRAFFIC", trafficLabel, editableOffline, NetRowAction::CycleTraffic);
		const char *wantedLabel =
			snap.selectedWanted == lcvr::net::WantedPolicy::Disabled ? "OFF" :
			(snap.selectedWanted == lcvr::net::WantedPolicy::PerPlayer ? "PER-PLAYER" : "SHARED CO-OP");
		pushRow("WANTED / POLICE", wantedLabel, editableOffline, NetRowAction::CycleWanted);
		if(snap.selectedWanted != lcvr::net::WantedPolicy::Disabled) {
			char maxStarsBuf[24];
			const unsigned stars = static_cast<unsigned>(std::clamp<uint8_t>(snap.selectedMaxWantedStars, 1u, 6u));
			std::snprintf(maxStarsBuf, sizeof(maxStarsBuf), "%u %s", stars, stars == 1u ? "STAR" : "STARS");
			pushRow("MAX WANTED LEVEL", maxStarsBuf, editableOffline, NetRowAction::CycleMaxWanted);
		}
		pushRow("ALL 3 ISLANDS", snap.selectedUnlockAllIslands ? "UNLOCKED" : "STORY LOCKED", editableOffline, NetRowAction::CycleUnlockIslands);
		pushRow("CHEATS", snap.selectedCheatsAllowed ? "ALLOWED" : "DISALLOWED", editableOffline, NetRowAction::CycleCheats);
		pushRow("INVITE ONLY", snap.selectedInviteOnly ? "ON (CODE/IP)" : "OFF (LAN)", editableOffline, NetRowAction::CycleInviteOnly);
		pushRow("LOBBY PASSWORD", snap.lobbyPassword.empty() ? "NONE" : snap.lobbyPassword, editableOffline, NetRowAction::CycleLobbyPassword);
		pushRow("VOICE CHAT", lcvr::net::VoiceChannelModeName(snap.selectedVoice), true, NetRowAction::CycleVoice);
		if(snap.selectedVoice != lcvr::net::VoiceChannelMode::Off) {
			pushRow("MIC INPUT", lcvr::net::VoiceInputModeName(snap.selectedVoiceInputMode), true, NetRowAction::CycleVoiceInputMode);
		}
		{
			char volBuf[24];
			std::snprintf(volBuf, sizeof(volBuf), "%u%%", static_cast<unsigned>(snap.masterVoiceVolumePct));
			pushRow("VOICE VOLUME", volBuf, true, NetRowAction::CycleMasterVoiceVolume);
		}
		pushRow("PLAYER NAMEPLATES", snap.showPlayerNameplates ? "ON" : "OFF", true, NetRowAction::CycleNameplates);
		pushRow("PLAYER AVATAR",
			snap.avatarLockedByMode ? (snap.localAvatarName + " (ROLE)") : snap.localAvatarName,
			!snap.avatarLockedByMode, NetRowAction::CycleAvatarModel);
		if(snap.connected) {
			if(snap.selectedMode == lcvr::net::GameModeId::FreeRoamCoop) {
				const char *actLabel = snap.coopActivityState.active
					? lcvr::net::CoopActivityName(snap.coopActivityState.kind)
					: "NONE (START)";
				pushRow("CO-OP ACTIVITY", actLabel, true, NetRowAction::CycleCoopActivity);
			}
			pushRow("TACTICAL 3D PING", "SEND PING", true, NetRowAction::SendPing);
			if(snap.selectedMode == lcvr::net::GameModeId::GtaRace) {
				std::string resetLbl = std::string("SPAWN ") + lcvr::net::RaceVehicleShortName(snap.selectedRaceVehicleClass);
				pushRow("RESET RACE CAR", resetLbl, true, NetRowAction::ResetRaceCar);
			}
			if(snap.role == NetGameSession::SessionRole::HostListenServer &&
			   (lcvr::net::IsPvpCombatMode(snap.selectedMode) || snap.selectedMode == lcvr::net::GameModeId::WaveSurvival)) {
				if(lcvr::net::IsPvpCombatMode(snap.selectedMode) &&
				   snap.matchState.phase == lcvr::net::MatchPhase::WaitingForTeams) {
					pushRow("FORCE START MATCH", "START NOW", true, NetRowAction::HostForceStart);
				}
				pushRow("RESTART MATCH", "NEXT ROUND", true, NetRowAction::HostRestartMatch);
				if(lcvr::net::IsTeamGameMode(snap.selectedMode) && !lcvr::net::IsCooperativeMode(snap.selectedMode)) {
					pushRow("AUTO-BALANCE TEAMS", "BALANCE", true, NetRowAction::HostAutoBalance);
				}
			}
		}
		pushRow("ROOM CODE", snap.roomCode.empty() ? "NOT HOSTING" : snap.roomCode, false);
		{
			static std::string cachedLanIp;
			static double cachedLanIpAt = -100.0;
			const double nowS = Now();
			if(nowS - cachedLanIpAt >= 5.0 || cachedLanIp.empty()){
				cachedLanIpAt = nowS;
				cachedLanIp = lcvr::net::GetPrimaryLocalLanIpv4();
			}
			pushRow("LOCAL LAN IP", cachedLanIp.empty() ? "OFFLINE" : cachedLanIp, false);
		}
		char worldBuf[96];
		if(!snap.matchSummary.empty()) {
			std::snprintf(worldBuf, sizeof(worldBuf), "%s", snap.matchSummary.c_str());
		} else if(!snap.objectiveSummary.empty()) {
			std::snprintf(worldBuf, sizeof(worldBuf), "%s", snap.objectiveSummary.c_str());
		} else if(snap.selectedMode == lcvr::net::GameModeId::WaveSurvival && snap.waveState.waveNumber > 0) {
			std::snprintf(worldBuf, sizeof(worldBuf), "WAVE %u (%u LEFT) | %zu ENT",
			              static_cast<unsigned>(snap.waveState.waveNumber),
			              static_cast<unsigned>(snap.waveState.remainingAlive),
			              snap.syncedEntityCount);
		} else if(snap.selectedWanted != lcvr::net::WantedPolicy::Disabled) {
			std::snprintf(worldBuf, sizeof(worldBuf), "%zu ENT | %u/%u STARS",
			              snap.syncedEntityCount,
			              static_cast<unsigned>(snap.effectiveWantedStars),
			              static_cast<unsigned>(std::clamp<uint8_t>(snap.selectedMaxWantedStars, 1u, 6u)));
		} else {
			std::snprintf(worldBuf, sizeof(worldBuf), "%zu ENT | NO POLICE",
			              snap.syncedEntityCount);
		}
		pushRow("OBJECTIVE / SYNC", worldBuf, false);
		pushRow("STATUS", snap.statusText, false);
	} else if(gNetTab == 1) {
		// JOIN tab — auto-refresh LAN scan every 5.0 s while browsing offline without interrupting
		// an active paced unicast sweep so Quest/Pico hosts pop up reliably.
		if(editableOffline) {
			static double lastAutoLanScanS = -100.0;
			const double nowS = Now();
			if(nowS - lastAutoLanScanS >= 5.0) {
				lastAutoLanScanS = nowS;
				NetGameSession::TriggerLanScan(false);
			}
			// Seed Direct Connect IP from our local LAN /24 prefix instead of 127.0.0.1
			// so players can dial another headset's last octet (.1..254) directly in VR.
			if(snap.directHostIp == "127.0.0.1" || snap.directHostIp.empty()) {
				const std::string localIp = lcvr::net::GetPrimaryLocalLanIpv4();
				const size_t lastDot = localIp.rfind('.');
				if(lastDot != std::string::npos) {
					const int selfOctet = std::atoi(localIp.c_str() + lastDot + 1);
					const int initialOctet = (selfOctet == 1) ? 2 : 1;
					NetGameSession::SetDirectConnectTarget(
						localIp.substr(0, lastDot + 1) + std::to_string(initialOctet),
						snap.directPort);
				}
			}
		}
		const auto freshSnap = NetGameSession::GetUiSnapshot();
		pushRow("SCAN LOCAL LAN", "REFRESH", true, NetRowAction::ScanLan);
		pushRow("TARGET IP (-/+ | TAP +10)", freshSnap.directHostIp, editableOffline, NetRowAction::CycleDirectIpOctet);
		pushRow("JOIN PASSWORD", freshSnap.joinPassword.empty() ? "NONE" : freshSnap.joinPassword, editableOffline, NetRowAction::CycleJoinPassword);
		char directBuf[48];
		std::snprintf(directBuf, sizeof(directBuf), "%s:%u",
		              freshSnap.directHostIp.c_str(), static_cast<unsigned>(freshSnap.directPort));
		pushRow("DIRECT CONNECT", directBuf, true, NetRowAction::DirectConnect);
		pushRow("SAVE TO FAVORITES", "SAVE IP", editableOffline, NetRowAction::SaveFavorite);
		const std::string codeVal = !freshSnap.targetJoinRoomCode.empty()
			? freshSnap.targetJoinRoomCode
			: (!freshSnap.lanServers.empty() ? freshSnap.lanServers[0].beacon.roomCode : "LC-XXXX");
		pushRow("JOIN ROOM CODE", codeVal, !freshSnap.targetJoinRoomCode.empty() || !freshSnap.lanServers.empty(), NetRowAction::JoinRoomCode);
		if(!freshSnap.favoriteServers.empty()) {
			for(int fidx = 0; fidx < (int)freshSnap.favoriteServers.size(); ++fidx) {
				const auto &fav = freshSnap.favoriteServers[fidx];
				char fval[48];
				std::snprintf(fval, sizeof(fval), "%s:%u",
				              fav.hostIp.c_str(), static_cast<unsigned>(fav.port));
				pushRow(std::string("[FAV] ") + fav.name, fval, true, NetRowAction::JoinFavorite, fidx);
			}
		}
		if(freshSnap.lanServers.empty()) {
			pushRow("NO LAN SERVERS FOUND", "UDP 23315", false);
		} else {
			for(int idx = 0; idx < (int)freshSnap.lanServers.size(); ++idx) {
				const auto &s = freshSnap.lanServers[idx];
				char val[48];
				std::snprintf(val, sizeof(val), "%s %u/%u",
				              s.beacon.roomCode.c_str(),
				              static_cast<unsigned>(s.beacon.activePlayers),
				              static_cast<unsigned>(s.beacon.maxPlayers));
				pushRow(s.beacon.serverName.empty() ? s.hostIp : s.beacon.serverName,
				        val, true, NetRowAction::JoinLanServer, idx);
			}
		}
	} else if(gNetTab == 2) {
		// SCORE tab
		if(!snap.matchSummary.empty()) {
			pushRow("MATCH", snap.matchSummary, false);
		}
		if(snap.scoreboard.empty()) {
			pushRow("NO ACTIVE MULTIPLAYER MATCH", "-", false);
		} else {
			const bool showTeams = lcvr::net::IsTeamGameMode(snap.selectedMode) &&
				!lcvr::net::IsCooperativeMode(snap.selectedMode);
			for(const auto &r : snap.scoreboard) {
				bool speaking = false, muted = false;
				uint8_t volPct = 100u;
				for(const auto &pv : snap.peerVoiceStates) {
					if(pv.playerId == r.playerId) {
						speaking = pv.speaking;
						muted = pv.muted;
						volPct = pv.volumePct;
						break;
					}
				}
				const bool isSelf = (r.playerId == snap.localPlayerId);
				const char *vTag = speaking ? "[TALK] " : (muted && !isSelf ? "[MUTE] " : "");
				char nameBuf[64];
				if(showTeams) {
					const char *tag = (snap.selectedMode == lcvr::net::GameModeId::CopsAndCrooks)
						? ((r.teamId % 2u) == 0u ? "[CRK] " : "[COP] ")
						: ((r.teamId % 2u) == 0u ? "[RED] " : "[BLU] ");
					std::snprintf(nameBuf, sizeof(nameBuf), "%s%s%s", vTag, tag, r.name.c_str());
				} else {
					std::snprintf(nameBuf, sizeof(nameBuf), "%s%s", vTag, r.name.c_str());
				}
				char stats[56];
				if(isSelf) {
					std::snprintf(stats, sizeof(stats), "K:%u D:%u  %u",
					              static_cast<unsigned>(r.kills),
					              static_cast<unsigned>(r.deaths),
					              static_cast<unsigned>(r.score));
					pushRow(nameBuf, stats, false);
				} else {
					char vStr[16];
					if(muted) std::snprintf(vStr, sizeof(vStr), "MUTED");
					else std::snprintf(vStr, sizeof(vStr), "V:%u%%", static_cast<unsigned>(volPct));
					std::snprintf(stats, sizeof(stats), "K:%u D:%u %s",
					              static_cast<unsigned>(r.kills),
					              static_cast<unsigned>(r.deaths),
					              vStr);
					pushRow(nameBuf, stats, true, NetRowAction::CyclePeerVoiceVolume, static_cast<int>(r.playerId));
				}
			}
		}
	} else {
		// ARCADE tab — Offline Singleplayer Wave Survival, Side-Activities & Street Races
		const bool soloReady = editableOffline && !snap.soloArcadeMissionBlocked;
		const bool soloActive = editableOffline && (snap.soloArcadeMode != lcvr::net::SoloArcadeMode::None);
		if(!editableOffline) {
			gNetHeader = "SOLO ARCADE | DISCONNECT MP TO PLAY SOLO";
		} else if(snap.soloArcadeMissionBlocked) {
			gNetHeader = "SOLO ARCADE | FINISH STORY MISSION FIRST";
		} else if(soloActive && !snap.soloArcadeSummary.empty()) {
			gNetHeader = snap.soloArcadeSummary;
		} else {
			gNetHeader = "SOLO ARCADE | OFFLINE SINGLEPLAYER MODES";
		}

		if(soloActive) {
			pushRow("STOP SOLO ARCADE", lcvr::net::SoloArcadeModeName(snap.soloArcadeMode), true, NetRowAction::SoloStopArcade);
			if(snap.soloArcadeMode == lcvr::net::SoloArcadeMode::StreetRace) {
				pushRow("RESET RACE CAR", lcvr::net::RaceVehicleShortName(snap.soloRaceVehicleClass), true, NetRowAction::SoloResetRaceCar);
			}
		}
		pushRow("START WAVE SURVIVAL", "PLAY SOLO", soloReady, NetRowAction::SoloStartWave);
		pushRow("WAVE ARENA", lcvr::net::SoloWaveArenaDisplayName(snap.soloWaveArena), editableOffline, NetRowAction::SoloCycleWaveArena);
		pushRow("SOLO RAMPAGE", "20 KILLS / 2:00", soloReady, NetRowAction::SoloStartRampage);
		pushRow("SOLO VIGILANTE", "POLICE TARGET", soloReady, NetRowAction::SoloStartVigilante);
		pushRow("SOLO PARAMEDIC", "AMBULANCE RUN", soloReady, NetRowAction::SoloStartParamedic);
		pushRow("SOLO FIREFIGHTER", "EXTINGUISH FIRE", soloReady, NetRowAction::SoloStartFirefighter);
		pushRow("SOLO TAXI", "STREET FARES", soloReady, NetRowAction::SoloStartTaxi);
		pushRow("START STREET RACE", "TIME TRIAL", soloReady, NetRowAction::SoloStartRace);
		pushRow("RACE CIRCUIT", lcvr::net::ArenaDisplayName(snap.soloRaceArena), editableOffline, NetRowAction::SoloCycleRaceArena);
		pushRow("RACE VEHICLE", lcvr::net::RaceVehicleClassName(snap.soloRaceVehicleClass), editableOffline, NetRowAction::SoloCycleRaceVehicle);
		{
			char lapBuf[24];
			std::snprintf(lapBuf, sizeof(lapBuf), "%u %s",
			              static_cast<unsigned>(snap.soloRaceLaps),
			              snap.soloRaceLaps == 1u ? "LAP" : "LAPS");
			pushRow("RACE LAPS", lapBuf, editableOffline, NetRowAction::SoloCycleRaceLaps);
		}
		pushRow("UNLOCK ALL 3 ISLANDS", snap.spAllIslandsUnlocked ? "UNLOCKED" : "STORY LOCKED", editableOffline, NetRowAction::SoloToggleAllIslands);
		pushRow("2*-6* POLICE EVASION DECAY", snap.spHighStarEvasionDecay ? "ON" : "OFF", editableOffline, NetRowAction::SoloToggleEvasionDecay);
		pushRow("QUICK-SAVE SNAPSHOT", snap.quickSnapshotAvailable ? snap.quickSnapshotLabel : "SAVE NOW", editableOffline && NetGameSession::CanSaveQuickSnapshot(), NetRowAction::SoloSaveQuickSnapshot);
		pushRow("QUICK-RESTORE SNAPSHOT", snap.quickSnapshotAvailable ? snap.quickSnapshotLabel : "EMPTY", editableOffline && snap.quickSnapshotAvailable, NetRowAction::SoloRestoreQuickSnapshot);
		pushRow("PLACE 3D TACTICAL PING", "AIM RAY", editableOffline, NetRowAction::SoloPlacePing);
		if(snap.spPingActive) {
			char distBuf[24];
			std::snprintf(distBuf, sizeof(distBuf), "%dm (CLEAR)", static_cast<int>(std::round(snap.spPingDistanceM)));
			pushRow("CLEAR 3D PING", distBuf, editableOffline, NetRowAction::SoloClearPing);
		}
		pushRow("UNFLIP / RESET CAR", "UPRIGHT", editableOffline, NetRowAction::SoloUnflipCar);
		pushRow("AUTO-UNFLIP CAR", snap.spAutoUnflipCar ? "ON (3s)" : "OFF", editableOffline, NetRowAction::SoloToggleAutoUnflip);
		if(!snap.soloArcadeNotice.empty()) {
			pushRow("LAST EVENT", snap.soloArcadeNotice, false);
		}
	}
	if(!gNetRows.empty()) {
		gNetSelection = std::clamp(gNetSelection, 0, (int)gNetRows.size() - 1);
		const int visCap = !gNetHeader.empty() ? (AppRowsVisible - 1) : AppRowsVisible;
		const int maxScroll = std::max(0, (int)gNetRows.size() - visCap);
		gNetScroll = std::clamp(gNetScroll, 0, maxScroll);
	} else {
		gNetSelection = 0;
		gNetScroll = 0;
	}
}

bool CycleNetRow(int rowIndex, int direction) {
	if(direction == 0 || rowIndex < 0 || rowIndex >= (int)gNetRowBindings.size())
		return false;
	const auto snap = NetGameSession::GetUiSnapshot();
	const bool editableOffline = (snap.role == NetGameSession::SessionRole::Offline);
	const NetRowBinding &b = gNetRowBindings[rowIndex];
	switch(b.action) {
	case NetRowAction::CycleMode:
		if(!editableOffline) return false;
		NetGameSession::CycleSelectedMode(direction);
		break;
	case NetRowAction::CycleArena:
		if(!editableOffline) return false;
		NetGameSession::CycleSelectedArena(direction);
		break;
	case NetRowAction::CycleTraffic:
		if(!editableOffline) return false;
		NetGameSession::CycleSelectedTraffic(direction);
		break;
	case NetRowAction::CycleWanted:
		if(!editableOffline) return false;
		NetGameSession::CycleSelectedWanted(direction);
		break;
	case NetRowAction::CycleMaxWanted:
		if(!editableOffline) return false;
		NetGameSession::CycleSelectedMaxWantedStars(direction);
		break;
	case NetRowAction::CycleCheats:
		if(!editableOffline) return false;
		NetGameSession::CycleSelectedCheatsAllowed(direction);
		break;
	case NetRowAction::CycleUnlockIslands:
		if(!editableOffline) return false;
		NetGameSession::CycleSelectedUnlockAllIslands(direction);
		break;
	case NetRowAction::CycleStealthRuleset:
		if(!editableOffline) return false;
		NetGameSession::CycleSelectedStealthRuleset(direction);
		break;
	case NetRowAction::CycleFriendlyFire:
		if(!editableOffline) return false;
		NetGameSession::CycleSelectedFriendlyFire(direction);
		break;
	case NetRowAction::CycleMinPlayers:
		if(!editableOffline) return false;
		NetGameSession::CycleSelectedMinPlayers(direction);
		break;
	case NetRowAction::CycleTargetRounds:
		if(!editableOffline) return false;
		NetGameSession::CycleSelectedTargetRounds(direction);
		break;
	case NetRowAction::CycleKillLimit:
		if(!editableOffline) return false;
		NetGameSession::CycleSelectedKillLimit(direction);
		break;
	case NetRowAction::CycleTimeLimit:
		if(!editableOffline) return false;
		NetGameSession::CycleSelectedTimeLimitMin(direction);
		break;
	case NetRowAction::CycleObjectiveTarget:
		if(!editableOffline) return false;
		NetGameSession::CycleSelectedObjectiveTarget(direction);
		break;
	case NetRowAction::CycleRaceVehicleClass:
		if(!editableOffline) return false;
		NetGameSession::CycleSelectedRaceVehicleClass(direction);
		break;
	case NetRowAction::CycleStrictEvenTeams:
		if(!editableOffline) return false;
		NetGameSession::CycleSelectedStrictEvenTeams(direction);
		break;
	case NetRowAction::SwitchTeam: {
		if(!snap.connected) return false;
		const uint8_t nextTeam = static_cast<uint8_t>((snap.localTeamId + 1u) % 2u);
		NetGameSession::RequestSelectTeam(nextTeam);
		break;
	}
	case NetRowAction::CycleVoice:
		NetGameSession::CycleVoiceMode(direction);
		break;
	case NetRowAction::CycleVoiceInputMode:
		NetGameSession::CycleVoiceInputMode(direction);
		break;
	case NetRowAction::CycleMasterVoiceVolume:
		NetGameSession::CycleMasterVoiceVolume(direction);
		break;
	case NetRowAction::CycleNameplates:
		NetGameSession::CycleShowPlayerNameplates(direction);
		break;
	case NetRowAction::CycleAvatarModel:
		NetGameSession::CycleLocalAvatarModel(direction);
		break;
	case NetRowAction::CyclePeerVoiceVolume:
		if(b.lanIndex >= 0 && b.lanIndex < 255)
			NetGameSession::CyclePeerVoiceVolume(static_cast<uint8_t>(b.lanIndex), direction);
		break;
	case NetRowAction::CycleCoopActivity:
		NetGameSession::CycleCoopActivity(direction);
		break;
	case NetRowAction::CycleInviteOnly:
		if(!editableOffline) return false;
		NetGameSession::CycleSelectedInviteOnly(direction);
		break;
	case NetRowAction::CycleLobbyPassword:
		if(!editableOffline) return false;
		NetGameSession::CycleLobbyPasswordPreset(direction);
		break;
	case NetRowAction::CycleJoinPassword:
		if(!editableOffline) return false;
		NetGameSession::CycleJoinPasswordPreset(direction);
		break;
	case NetRowAction::SoloCycleWaveArena:
		if(!editableOffline) return false;
		NetGameSession::CycleSoloWaveArena(direction);
		break;
	case NetRowAction::SoloCycleRaceArena:
		if(!editableOffline) return false;
		NetGameSession::CycleSoloRaceArena(direction);
		break;
	case NetRowAction::SoloCycleRaceVehicle:
		if(!editableOffline) return false;
		NetGameSession::CycleSoloRaceVehicleClass(direction);
		break;
	case NetRowAction::SoloCycleRaceLaps:
		if(!editableOffline) return false;
		NetGameSession::CycleSoloRaceLaps(direction);
		break;
	case NetRowAction::SoloToggleAllIslands:
		if(!editableOffline) return false;
		NetGameSession::ToggleSinglePlayerAllIslandsUnlocked();
		break;
	case NetRowAction::SoloToggleEvasionDecay:
		if(!editableOffline) return false;
		NetGameSession::ToggleSinglePlayerHighStarEvasionDecay();
		break;
	case NetRowAction::SoloToggleAutoUnflip:
		if(!editableOffline) return false;
		NetGameSession::ToggleSinglePlayerAutoUnflipCar();
		break;
	case NetRowAction::CycleDirectIpOctet: {
		if(!editableOffline) return false;
		std::string ip = snap.directHostIp;
		size_t lastDot = ip.rfind('.');
		if(lastDot == std::string::npos || ip == "127.0.0.1") {
			const std::string localIp = lcvr::net::GetPrimaryLocalLanIpv4();
			const size_t ld = localIp.rfind('.');
			if(ld != std::string::npos) {
				ip = localIp.substr(0, ld + 1) + "1";
				lastDot = ld;
			}
		}
		if(lastDot != std::string::npos) {
			int octet = std::atoi(ip.c_str() + lastDot + 1);
			if(octet < 1 || octet > 254) octet = 1;
			octet = ((octet - 1 + direction) % 254 + 254) % 254 + 1;
			NetGameSession::SetDirectConnectTarget(
				ip.substr(0, lastDot + 1) + std::to_string(octet),
				snap.directPort);
		}
		break;
	}
	default:
		return false;
	}
	RefreshNetRows();
	return true;
}

void ActivateNetRow(int rowIndex) {
	if(rowIndex < 0 || rowIndex >= (int)gNetRowBindings.size())
		return;
	if(gNetRowBindings[rowIndex].action == NetRowAction::CycleDirectIpOctet) {
		CycleNetRow(rowIndex, 10);
		return;
	}
	if(CycleNetRow(rowIndex, 1))
		return;

	const auto snap = NetGameSession::GetUiSnapshot();
	const NetRowBinding &b = gNetRowBindings[rowIndex];
	switch(b.action) {
	case NetRowAction::HostOrDisconnect:
		if(snap.role == NetGameSession::SessionRole::Offline) {
			gNetConfirm.Clear();
			gNetConfirm.kind = NetPendingConfirm::Kind::Host;
			gNetConfirm.mode = snap.selectedMode;
			gNetConfirm.arena = snap.selectedArena;
			gNetConfirm.port = lcvr::net::kDefaultGamePort;
			gNetConfirm.label = std::string("HOST ") + lcvr::net::ArenaDisplayName(snap.selectedArena);
			gNetSelection = 0;
			std::snprintf(gNotice, sizeof(gNotice), "CONFIRM WORLD RELOAD TO HOST");
		} else {
			gNetConfirm.Clear();
			gNetConfirm.kind = NetPendingConfirm::Kind::Disconnect;
			gNetConfirm.label = "SINGLEPLAYER";
			gNetSelection = 0;
			std::snprintf(gNotice, sizeof(gNotice), "CONFIRM RELOAD TO SINGLEPLAYER");
		}
		break;
	case NetRowAction::SendPing:
		if(snap.connected && NetGameSession::SendTacticalPingAtAimOrPos())
			std::snprintf(gNotice, sizeof(gNotice), "3D TACTICAL PING SENT");
		break;
	case NetRowAction::ScanLan:
		NetGameSession::TriggerLanScan(true);
		std::snprintf(gNotice, sizeof(gNotice), "SCANNING LAN (UDP 23315)...");
		break;
	case NetRowAction::DirectConnect:
		gNetConfirm.Clear();
		gNetConfirm.kind = NetPendingConfirm::Kind::DirectConnect;
		gNetConfirm.hostIp = snap.directHostIp;
		gNetConfirm.port = snap.directPort;
		gNetConfirm.label = snap.directHostIp + ":" + std::to_string(snap.directPort);
		gNetSelection = 0;
		std::snprintf(gNotice, sizeof(gNotice), "CONFIRM WORLD RELOAD TO JOIN");
		break;
	case NetRowAction::JoinRoomCode: {
		const std::string code = !snap.targetJoinRoomCode.empty()
			? snap.targetJoinRoomCode
			: (!snap.lanServers.empty() ? snap.lanServers[0].beacon.roomCode : "");
		if(!code.empty()) {
			gNetConfirm.Clear();
			gNetConfirm.kind = NetPendingConfirm::Kind::JoinRoomCode;
			gNetConfirm.roomCode = code;
			gNetConfirm.label = "ROOM " + code;
			gNetSelection = 0;
			std::snprintf(gNotice, sizeof(gNotice), "CONFIRM RELOAD FOR %s", code.c_str());
		} else {
			std::snprintf(gNotice, sizeof(gNotice), "NO MATCHING ROOM CODE");
		}
		break;
	}
	case NetRowAction::JoinLanServer:
		if(b.lanIndex >= 0 && b.lanIndex < (int)snap.lanServers.size()) {
			const auto &srv = snap.lanServers[b.lanIndex];
			gNetConfirm.Clear();
			gNetConfirm.kind = NetPendingConfirm::Kind::JoinLan;
			gNetConfirm.hostIp = srv.hostIp;
			gNetConfirm.port = srv.beacon.gamePort;
			gNetConfirm.label = srv.beacon.serverName.empty() ? srv.hostIp : srv.beacon.serverName;
			gNetSelection = 0;
			std::snprintf(gNotice, sizeof(gNotice), "CONFIRM RELOAD TO JOIN %s", srv.beacon.roomCode.c_str());
		}
		break;
	case NetRowAction::SaveFavorite:
		if(NetGameSession::SaveCurrentTargetAsFavorite())
			std::snprintf(gNotice, sizeof(gNotice), "SAVED FAVORITE %s", snap.directHostIp.c_str());
		break;
	case NetRowAction::JoinFavorite:
		if(b.lanIndex >= 0 && b.lanIndex < (int)snap.favoriteServers.size()) {
			const auto &fav = snap.favoriteServers[b.lanIndex];
			NetGameSession::SetJoinPassword(fav.password);
			if(!fav.brokerIp.empty())
				NetGameSession::SetBrokerEndpoint(fav.brokerIp, fav.brokerPort);
			gNetConfirm.Clear();
			if(!fav.hostIp.empty()) {
				gNetConfirm.kind = NetPendingConfirm::Kind::DirectConnect;
				gNetConfirm.hostIp = fav.hostIp;
				gNetConfirm.port = fav.port;
				gNetConfirm.label = fav.name;
			} else {
				gNetConfirm.kind = NetPendingConfirm::Kind::JoinRoomCode;
				gNetConfirm.roomCode = fav.roomCode;
				gNetConfirm.label = fav.name;
			}
			gNetSelection = 0;
			std::snprintf(gNotice, sizeof(gNotice), "CONFIRM RELOAD TO JOIN %s", fav.name.c_str());
		}
		break;
	case NetRowAction::ConfirmTransition: {
		const NetPendingConfirm req = gNetConfirm;
		gNetConfirm.Clear();
		switch(req.kind) {
		case NetPendingConfirm::Kind::Host:
			NetGameSession::RequestHostWithReload(req.mode, req.arena, req.port);
			std::snprintf(gNotice, sizeof(gNotice), "RELOADING WORLD FOR HOST...");
			QuestPda::ForceCloseAll();
			break;
		case NetPendingConfirm::Kind::DirectConnect:
		case NetPendingConfirm::Kind::JoinLan:
			NetGameSession::RequestJoinWithReload(req.hostIp, req.port);
			std::snprintf(gNotice, sizeof(gNotice), "RELOADING WORLD TO JOIN %s...", req.hostIp.c_str());
			QuestPda::ForceCloseAll();
			break;
		case NetPendingConfirm::Kind::JoinRoomCode:
			NetGameSession::RequestJoinByRoomCodeWithReload(req.roomCode);
			std::snprintf(gNotice, sizeof(gNotice), "RELOADING WORLD FOR %s...", req.roomCode.c_str());
			QuestPda::ForceCloseAll();
			break;
		case NetPendingConfirm::Kind::Disconnect:
			NetGameSession::RequestDisconnectToSinglePlayerWithReload();
			std::snprintf(gNotice, sizeof(gNotice), "RELOADING SINGLEPLAYER WORLD...");
			QuestPda::ForceCloseAll();
			break;
		default:
			break;
		}
		break;
	}
	case NetRowAction::CancelTransition:
		gNetConfirm.Clear();
		std::snprintf(gNotice, sizeof(gNotice), "WORLD RELOAD CANCELLED");
		break;
	case NetRowAction::ResetRaceCar:
		if(NetGameSession::ResetLocalRaceVehicle())
			std::snprintf(gNotice, sizeof(gNotice), "RACE VEHICLE RESET");
		break;
	case NetRowAction::HostForceStart:
		if(NetGameSession::HostForceStartMatch())
			std::snprintf(gNotice, sizeof(gNotice), "FORCE STARTED MATCH");
		break;
	case NetRowAction::HostRestartMatch:
		if(NetGameSession::HostRestartMatch())
			std::snprintf(gNotice, sizeof(gNotice), "MATCH RESTARTED");
		break;
	case NetRowAction::HostAutoBalance:
		if(NetGameSession::HostAutoBalanceTeams())
			std::snprintf(gNotice, sizeof(gNotice), "TEAMS AUTO-BALANCED");
		break;
	case NetRowAction::SoloStopArcade:
		if(NetGameSession::StopSoloArcade())
			std::snprintf(gNotice, sizeof(gNotice), "SOLO ARCADE STOPPED");
		break;
	case NetRowAction::SoloStartWave:
		if(NetGameSession::StartSoloWaveSurvival(snap.soloWaveArena))
			std::snprintf(gNotice, sizeof(gNotice), "SOLO WAVE SURVIVAL STARTED");
		else
			std::snprintf(gNotice, sizeof(gNotice), "FINISH STORY MISSION FIRST");
		break;
	case NetRowAction::SoloStartRampage:
		if(NetGameSession::StartSoloSideActivity(lcvr::net::CoopActivityKind::Rampage))
			std::snprintf(gNotice, sizeof(gNotice), "SOLO RAMPAGE STARTED");
		else
			std::snprintf(gNotice, sizeof(gNotice), "FINISH STORY MISSION FIRST");
		break;
	case NetRowAction::SoloStartVigilante:
		if(NetGameSession::StartSoloSideActivity(lcvr::net::CoopActivityKind::Vigilante))
			std::snprintf(gNotice, sizeof(gNotice), "SOLO VIGILANTE STARTED");
		else
			std::snprintf(gNotice, sizeof(gNotice), "FINISH STORY MISSION FIRST");
		break;
	case NetRowAction::SoloStartParamedic:
		if(NetGameSession::StartSoloSideActivity(lcvr::net::CoopActivityKind::Paramedic))
			std::snprintf(gNotice, sizeof(gNotice), "SOLO PARAMEDIC STARTED");
		else
			std::snprintf(gNotice, sizeof(gNotice), "FINISH STORY MISSION FIRST");
		break;
	case NetRowAction::SoloStartFirefighter:
		if(NetGameSession::StartSoloSideActivity(lcvr::net::CoopActivityKind::Firefighter))
			std::snprintf(gNotice, sizeof(gNotice), "SOLO FIREFIGHTER STARTED");
		else
			std::snprintf(gNotice, sizeof(gNotice), "FINISH STORY MISSION FIRST");
		break;
	case NetRowAction::SoloStartTaxi:
		if(NetGameSession::StartSoloSideActivity(lcvr::net::CoopActivityKind::Taxi))
			std::snprintf(gNotice, sizeof(gNotice), "SOLO TAXI STARTED");
		else
			std::snprintf(gNotice, sizeof(gNotice), "FINISH STORY MISSION FIRST");
		break;
	case NetRowAction::SoloStartRace:
		if(NetGameSession::StartSoloStreetRace(snap.soloRaceArena, snap.soloRaceVehicleClass, snap.soloRaceLaps))
			std::snprintf(gNotice, sizeof(gNotice), "SOLO STREET RACE STARTED");
		else
			std::snprintf(gNotice, sizeof(gNotice), "FINISH STORY MISSION FIRST");
		break;
	case NetRowAction::SoloResetRaceCar:
		if(NetGameSession::ResetSoloRaceVehicle())
			std::snprintf(gNotice, sizeof(gNotice), "RACE VEHICLE RESET");
		break;
	case NetRowAction::SoloSaveQuickSnapshot:
		if(NetGameSession::SaveQuickSnapshot())
			std::snprintf(gNotice, sizeof(gNotice), "QUICK SNAPSHOT SAVED");
		else
			std::snprintf(gNotice, sizeof(gNotice), "SNAPSHOT UNAVAILABLE RIGHT NOW");
		break;
	case NetRowAction::SoloRestoreQuickSnapshot:
		if(NetGameSession::RequestRestoreQuickSnapshot())
			std::snprintf(gNotice, sizeof(gNotice), "RESTORING QUICK SNAPSHOT...");
		else
			std::snprintf(gNotice, sizeof(gNotice), "NO QUICK SNAPSHOT SAVED");
		break;
	case NetRowAction::SoloPlacePing:
		if(NetGameSession::SendTacticalPingAtAimOrPos()) {
			std::snprintf(gNotice, sizeof(gNotice), "3D TACTICAL PING PLACED");
			QuestPda::ForceCloseAll();
		}
		break;
	case NetRowAction::SoloClearPing:
		if(NetGameSession::ClearLocalTacticalPing())
			std::snprintf(gNotice, sizeof(gNotice), "3D PING CLEARED");
		break;
	case NetRowAction::SoloUnflipCar:
		if(NetGameSession::UnflipOrResetLocalVehicle()) {
			std::snprintf(gNotice, sizeof(gNotice), "VEHICLE UNFLIPPED");
			QuestPda::ForceCloseAll();
		} else {
			std::snprintf(gNotice, sizeof(gNotice), "NO NEARBY CAR TO UNFLIP");
		}
		break;
	default:
		break;
	}
	RefreshNetRows();
}


} // namespace detail
} // namespace QuestPda
#endif
