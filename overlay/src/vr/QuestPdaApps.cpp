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


struct NetRowBinding {
	lcvr::net::MpMenuRowAction action = lcvr::net::MpMenuRowAction::None;
	int auxIndex = -1;
};

struct NetPendingConfirm {
	lcvr::net::MpMenuRowAction action = lcvr::net::MpMenuRowAction::None;
	int auxIndex = -1;
	std::string label;
	bool Active() const { return action != lcvr::net::MpMenuRowAction::None; }
	void Clear() { *this = NetPendingConfirm{}; }
};

static std::vector<NetRowBinding> gNetRowBindings;
static NetPendingConfirm gNetConfirm;

enum class PdaOskTarget : uint8_t {
	None = 0,
	PlayerName,
	DirectIp,
	DirectPort,
	RoomCode,
	BrokerIp,
	JoinPassword,
	LobbyPassword
};

struct NetPdaOskState {
	bool open = false;
	bool numericOnly = false;
	PdaOskTarget target = PdaOskTarget::None;
	std::string title;
	std::string buffer;
	size_t maxLen = 32;
	int charIdx = 0;

	void Clear() {
		open = false;
		numericOnly = false;
		target = PdaOskTarget::None;
		title.clear();
		buffer.clear();
		charIdx = 0;
	}
};

static NetPdaOskState gNetOsk;
static constexpr const char *kPdaOskFullAlphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.:-_ ";
static constexpr const char *kPdaOskNumAlphabet  = "0123456789";

static const char *PdaOskAlphabet() {
	return gNetOsk.numericOnly ? kPdaOskNumAlphabet : kPdaOskFullAlphabet;
}

static bool TryOpenPdaOsk(lcvr::net::MpMenuRowAction action) {
	using namespace lcvr::net;
	const auto snap = NetGameSession::BuildMultiplayerMenuSnapshot(false, true);
	switch(action) {
	case MpMenuRowAction::EditPlayerName:
		gNetOsk.target = PdaOskTarget::PlayerName;
		gNetOsk.numericOnly = false;
		gNetOsk.title = "NAME";
		gNetOsk.buffer = snap.playerName;
		gNetOsk.maxLen = 20;
		break;
	case MpMenuRowAction::CycleDirectIpOctet:
		gNetOsk.target = PdaOskTarget::DirectIp;
		gNetOsk.numericOnly = false;
		gNetOsk.title = "HOST IP";
		gNetOsk.buffer = snap.directHostIp;
		gNetOsk.maxLen = 48;
		break;
	case MpMenuRowAction::EditDirectPort: {
		gNetOsk.target = PdaOskTarget::DirectPort;
		gNetOsk.numericOnly = true;
		gNetOsk.title = "PORT";
		char pb[16]{};
		std::snprintf(pb, sizeof(pb), "%u", unsigned(snap.directPort));
		gNetOsk.buffer = pb;
		gNetOsk.maxLen = 5;
		break;
	}
	case MpMenuRowAction::EditRoomCode:
		gNetOsk.target = PdaOskTarget::RoomCode;
		gNetOsk.numericOnly = false;
		gNetOsk.title = "ROOM";
		gNetOsk.buffer = snap.targetJoinRoomCode.empty() ? "LC-" : snap.targetJoinRoomCode;
		gNetOsk.maxLen = 10;
		break;
	case MpMenuRowAction::EditBrokerIp:
		gNetOsk.target = PdaOskTarget::BrokerIp;
		gNetOsk.numericOnly = false;
		gNetOsk.title = "BROKER";
		gNetOsk.buffer = snap.brokerIp;
		if(!snap.brokerIp.empty() && snap.brokerPort != 0u && snap.brokerPort != kDefaultBrokerPort)
			gNetOsk.buffer += ":" + std::to_string(snap.brokerPort);
		gNetOsk.maxLen = 48;
		break;
	case MpMenuRowAction::CycleJoinPassword:
		gNetOsk.target = PdaOskTarget::JoinPassword;
		gNetOsk.numericOnly = false;
		gNetOsk.title = "JOIN PW";
		gNetOsk.buffer = snap.joinPassword;
		gNetOsk.maxLen = 24;
		break;
	case MpMenuRowAction::CycleLobbyPassword:
		gNetOsk.target = PdaOskTarget::LobbyPassword;
		gNetOsk.numericOnly = false;
		gNetOsk.title = "HOST PW";
		gNetOsk.buffer = snap.lobbyPassword;
		gNetOsk.maxLen = 24;
		break;
	default:
		return false;
	}
	gNetOsk.open = true;
	gNetOsk.charIdx = 0;
	gNetSelection = 0;
	gNetScroll = 0;
	return true;
}

static void CommitPdaOsk() {
	using namespace lcvr::net;
	switch(gNetOsk.target) {
	case PdaOskTarget::PlayerName:
		NetGameSession::SetLocalPlayerName(gNetOsk.buffer);
		std::snprintf(gNotice, sizeof(gNotice), "NAME: %s", gNetOsk.buffer.empty() ? "DEFAULT" : gNetOsk.buffer.c_str());
		break;
	case PdaOskTarget::DirectIp:
		if(!gNetOsk.buffer.empty()) {
			const auto snap = NetGameSession::BuildMultiplayerMenuSnapshot(false, true);
			NetGameSession::SetDirectConnectTarget(gNetOsk.buffer, snap.directPort);
			std::snprintf(gNotice, sizeof(gNotice), "HOST: %s", gNetOsk.buffer.c_str());
		}
		break;
	case PdaOskTarget::DirectPort: {
		const int p = std::atoi(gNetOsk.buffer.c_str());
		if(p >= 1 && p <= 65535) {
			const auto snap = NetGameSession::BuildMultiplayerMenuSnapshot(false, true);
			NetGameSession::SetDirectConnectTarget(snap.directHostIp, static_cast<uint16_t>(p));
			std::snprintf(gNotice, sizeof(gNotice), "PORT: %d", p);
		} else {
			std::snprintf(gNotice, sizeof(gNotice), "INVALID PORT (1-65535)");
		}
		break;
	}
	case PdaOskTarget::RoomCode:
		NetGameSession::SetTargetJoinRoomCode(gNetOsk.buffer);
		std::snprintf(gNotice, sizeof(gNotice), "ROOM: %s", gNetOsk.buffer.c_str());
		break;
	case PdaOskTarget::BrokerIp: {
		std::string host = gNetOsk.buffer;
		uint16_t port = kDefaultBrokerPort;
		const size_t colon = host.rfind(':');
		if(colon != std::string::npos) {
			const int parsedPort = std::atoi(host.substr(colon + 1).c_str());
			if(parsedPort >= 1 && parsedPort <= 65535) {
				port = static_cast<uint16_t>(parsedPort);
				host = host.substr(0, colon);
			}
		}
		NetGameSession::SetBrokerEndpoint(host, port);
		std::snprintf(gNotice, sizeof(gNotice), "%s", host.empty() ? "WAN BROKER CLEARED" : ("BROKER: " + host).c_str());
		break;
	}
	case PdaOskTarget::JoinPassword:
		NetGameSession::SetJoinPassword(gNetOsk.buffer);
		std::snprintf(gNotice, sizeof(gNotice), "%s", gNetOsk.buffer.empty() ? "JOIN PW CLEARED" : "JOIN PW UPDATED");
		break;
	case PdaOskTarget::LobbyPassword:
		NetGameSession::SetLobbyPassword(gNetOsk.buffer);
		std::snprintf(gNotice, sizeof(gNotice), "%s", gNetOsk.buffer.empty() ? "HOST PW CLEARED" : "HOST PW UPDATED");
		break;
	default:
		break;
	}
	gNetOsk.Clear();
}

static void ClearNetConfirm() { gNetConfirm.Clear(); gNetOsk.Clear(); }

static bool PdaActionNeedsConfirm(lcvr::net::MpMenuRowAction action) {
	using lcvr::net::MpMenuRowAction;
	return action == MpMenuRowAction::HostOrDisconnect ||
	       action == MpMenuRowAction::ReloadStoryCoopWorld ||
	       action == MpMenuRowAction::DirectConnect ||
	       action == MpMenuRowAction::JoinRoomCode ||
	       action == MpMenuRowAction::JoinLanServer ||
	       action == MpMenuRowAction::JoinPublicWanServer ||
	       action == MpMenuRowAction::JoinFavorite;
}

void RefreshNetRows() {
	using namespace lcvr::net;
	gNetRows.clear();
	gNetRowBindings.clear();

	if(gNetOsk.open) {
		gNetHeader = gNetOsk.title + ": " + gNetOsk.buffer + "_";
		const char *alpha = PdaOskAlphabet();
		const int alphaLen = static_cast<int>(std::strlen(alpha));
		gNetOsk.charIdx = ((gNetOsk.charIdx % alphaLen) + alphaLen) % alphaLen;
		const char ch = alpha[gNetOsk.charIdx];
		std::string chLabel = (ch == ' ') ? "SPACE" : std::string(1, ch);

		auto pushOsk = [&](const std::string &lbl, const std::string &val, bool stepper, int opCode) {
			QuestPdaUi::RowView rv;
			rv.label = lbl;
			rv.value = val;
			rv.available = true;
			rv.hasStepper = stepper;
			rv.selected = (gLockMode && (int)gNetRows.size() == gNetSelection);
			gNetRows.push_back(std::move(rv));
			gNetRowBindings.push_back({ MpMenuRowAction::None, opCode });
		};
		pushOsk("APPEND CHARACTER (A:ADD)", chLabel, true, 100);
		if(!gNetOsk.numericOnly) {
			const char *grp = (gNetOsk.charIdx < 13) ? "A-M" :
			                  (gNetOsk.charIdx < 26) ? "N-Z" :
			                  (gNetOsk.charIdx < 36) ? "0-9" : "SYMBOLS";
			pushOsk("JUMP CHAR BANK", grp, true, 101);
		}
		if(gNetOsk.target == PdaOskTarget::DirectIp)
			pushOsk("QUICK PREFIX", "192.168.", false, 106);
		else if(gNetOsk.target == PdaOskTarget::RoomCode)
			pushOsk("QUICK PREFIX", "LC-", false, 106);
		pushOsk("BACKSPACE", "DEL LAST", false, 102);
		pushOsk("CLEAR TEXT", "ERASE ALL", false, 103);
		pushOsk("SAVE & APPLY", gNetOsk.buffer.empty() ? "(EMPTY)" : gNetOsk.buffer, false, 104);
		pushOsk("CANCEL", "DISCARD", false, 105);

		gNetSelection = std::clamp(gNetSelection, 0, std::max(0, (int)gNetRows.size() - 1));
		gNetScroll = 0;
		return;
	}

	if(gNetConfirm.Active()) {
		const bool isReloadCoop = (gNetConfirm.action == MpMenuRowAction::ReloadStoryCoopWorld);
		const bool isLeave = (gNetConfirm.action == MpMenuRowAction::HostOrDisconnect && NetGameSession::IsActive());
		gNetHeader = isReloadCoop
			? "RELOAD CO-OP WORLD IN-SESSION?"
			: (isLeave ? "LEAVE MULTIPLAYER & RESTORE SINGLEPLAYER?"
			           : "ENTER MULTIPLAYER SESSION?");
		auto pushConfirm = [&](const std::string &lbl, const std::string &val, bool avail, MpMenuRowAction act) {
			QuestPdaUi::RowView rv;
			rv.label = lbl;
			rv.value = val;
			rv.available = avail;
			rv.selected = (gLockMode && (int)gNetRows.size() == gNetSelection);
			gNetRows.push_back(std::move(rv));
			gNetRowBindings.push_back({ act, -1 });
		};
		if(isReloadCoop) {
			pushConfirm("CONFIRM RELOAD", "KEEP SERVER", true, MpMenuRowAction::ConfirmTransition);
			pushConfirm("CANCEL", "STAY IN WORLD", true, MpMenuRowAction::CancelTransition);
			pushConfirm("TARGET", gNetConfirm.label, false, MpMenuRowAction::None);
			pushConfirm("NOTE", "PLAYERS STAY CONNECTED", false, MpMenuRowAction::None);
		} else if(isLeave) {
			pushConfirm("CONFIRM LEAVE", "RETURN TO SP", true, MpMenuRowAction::ConfirmTransition);
			pushConfirm("CANCEL", "STAY IN MP", true, MpMenuRowAction::CancelTransition);
			pushConfirm("NOTE", "RESTORES TEMP SP SNAPSHOT", false, MpMenuRowAction::None);
		} else {
			pushConfirm("CONFIRM ENTER", "ENTER MP NOW", true, MpMenuRowAction::ConfirmTransition);
			pushConfirm("CANCEL", "STAY IN SP", true, MpMenuRowAction::CancelTransition);
			pushConfirm("TARGET", gNetConfirm.label, false, MpMenuRowAction::None);
			if(NetGameSession::CanSaveQuickSnapshot())
				pushConfirm("AUTO-SAVE", "SP SAVED TO TEMP SLOT", false, MpMenuRowAction::None);
			else
				pushConfirm("WARNING", "UNSAVED MISSION LOST!", false, MpMenuRowAction::None);
		}
		if(!gNetRows.empty()) {
			gNetSelection = std::clamp(gNetSelection, 0, (int)gNetRows.size() - 1);
			gNetScroll = 0;
		}
		return;
	}

	const int tabIdx = std::clamp(gNetTab, 0, QuestPdaLayout::NetTabCount - 1);
	const MpHubTab tab = static_cast<MpHubTab>(tabIdx);
	if(tab == MpHubTab::Join && !NetGameSession::IsActive()) {
		static double lastAutoLanScanS = -100.0;
		const double nowS = Now();
		if(nowS - lastAutoLanScanS >= 5.0) {
			lastAutoLanScanS = nowS;
			NetGameSession::TriggerLanScan(false);
		}
	}

	const MpMenuSnapshotInput snap = NetGameSession::BuildMultiplayerMenuSnapshot(
		/*inMainMenu=*/false, /*includeSoloArcade=*/true);
	const MpMenuPageView page = BuildMultiplayerMenuPage(tab, snap);
	gNetHeader = page.headerBanner;

	gNetRows.reserve(page.rows.size());
	gNetRowBindings.reserve(page.rows.size());
	for(size_t i = 0; i < page.rows.size(); ++i) {
		const MpMenuRow &src = page.rows[i];
		QuestPdaUi::RowView rv;
		rv.label = src.label;
		rv.value = src.value;
		rv.available = src.available;
		rv.isSectionHeader = src.isSectionHeader;
		rv.hasStepper = src.hasStepper;
		rv.selected = (gLockMode && (int)i == gNetSelection && !src.isSectionHeader);
		gNetRows.push_back(std::move(rv));
		gNetRowBindings.push_back({ src.action, src.auxIndex });
	}

	if(!gNetRows.empty()) {
		gNetSelection = MoveSelectionSkippingHeaders(page.rows, gNetSelection, 0);
		for(size_t i = 0; i < gNetRows.size(); ++i)
			gNetRows[i].selected = (gLockMode && (int)i == gNetSelection && !gNetRows[i].isSectionHeader);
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
	const NetRowBinding &b = gNetRowBindings[rowIndex];
	if(gNetOsk.open) {
		const char *alpha = PdaOskAlphabet();
		const int alphaLen = static_cast<int>(std::strlen(alpha));
		if(b.auxIndex == 100) {
			gNetOsk.charIdx = ((gNetOsk.charIdx + direction) % alphaLen + alphaLen) % alphaLen;
			RefreshNetRows();
			return true;
		}
		if(b.auxIndex == 101 && !gNetOsk.numericOnly) {
			static constexpr int kBankStarts[4] = { 0, 13, 26, 36 };
			int bank = (gNetOsk.charIdx < 13) ? 0 : (gNetOsk.charIdx < 26 ? 1 : (gNetOsk.charIdx < 36 ? 2 : 3));
			bank = ((bank + direction) % 4 + 4) % 4;
			gNetOsk.charIdx = kBankStarts[bank];
			RefreshNetRows();
			return true;
		}
		return false;
	}
	std::string msg;
	if(!NetGameSession::CycleMultiplayerMenuAction(b.action, b.auxIndex, direction, /*inMainMenu=*/false, msg))
		return false;
	if(!msg.empty())
		std::snprintf(gNotice, sizeof(gNotice), "%s", msg.c_str());
	RefreshNetRows();
	return true;
}

void ActivateNetRow(int rowIndex) {
	using lcvr::net::MpMenuRowAction;
	if(rowIndex < 0 || rowIndex >= (int)gNetRowBindings.size())
		return;
	const NetRowBinding b = gNetRowBindings[rowIndex];
	if(gNetOsk.open) {
		const char *alpha = PdaOskAlphabet();
		const int alphaLen = static_cast<int>(std::strlen(alpha));
		switch(b.auxIndex) {
		case 100:
			if(gNetOsk.buffer.size() < gNetOsk.maxLen && alphaLen > 0)
				gNetOsk.buffer.push_back(alpha[((gNetOsk.charIdx % alphaLen) + alphaLen) % alphaLen]);
			break;
		case 101:
			CycleNetRow(rowIndex, 1);
			return;
		case 102:
			if(!gNetOsk.buffer.empty())
				gNetOsk.buffer.pop_back();
			break;
		case 103:
			gNetOsk.buffer.clear();
			break;
		case 104:
			CommitPdaOsk();
			break;
		case 105:
			gNetOsk.Clear();
			std::snprintf(gNotice, sizeof(gNotice), "EDIT CANCELLED");
			break;
		case 106:
			if(gNetOsk.target == PdaOskTarget::DirectIp)
				gNetOsk.buffer = "192.168.";
			else if(gNetOsk.target == PdaOskTarget::RoomCode)
				gNetOsk.buffer = "LC-";
			break;
		default:
			break;
		}
		RefreshNetRows();
		return;
	}
	if(b.action == MpMenuRowAction::SectionHeader || b.action == MpMenuRowAction::None)
		return;
	if(b.action == MpMenuRowAction::SendQuickComms) {
		std::string msg;
		NetGameSession::ActivateMultiplayerMenuAction(b.action, b.auxIndex, /*inMainMenu=*/false, /*skipConfirm=*/true, msg);
		if(!msg.empty())
			std::snprintf(gNotice, sizeof(gNotice), "%s", msg.c_str());
		RefreshNetRows();
		return;
	}
	if(gNetRows[rowIndex].available && TryOpenPdaOsk(b.action)) {
		RefreshNetRows();
		return;
	}
	if(b.action == MpMenuRowAction::ConfirmTransition) {
		const NetPendingConfirm req = gNetConfirm;
		gNetConfirm.Clear();
		std::string msg;
		const bool ok = NetGameSession::ActivateMultiplayerMenuAction(
			req.action, req.auxIndex, /*inMainMenu=*/false, /*skipConfirm=*/true, msg);
		if(!msg.empty())
			std::snprintf(gNotice, sizeof(gNotice), "%s", msg.c_str());
		if(ok && NetGameSession::HasPendingWorldTransition())
			QuestPda::ForceCloseAll();
		RefreshNetRows();
		return;
	}
	if(b.action == MpMenuRowAction::CancelTransition) {
		gNetConfirm.Clear();
		std::snprintf(gNotice, sizeof(gNotice), "WORLD RELOAD CANCELLED");
		RefreshNetRows();
		return;
	}
	if(CycleNetRow(rowIndex, 1))
		return;
	if(PdaActionNeedsConfirm(b.action)) {
		gNetConfirm.Clear();
		gNetConfirm.action = b.action;
		gNetConfirm.auxIndex = b.auxIndex;
		gNetConfirm.label = gNetRows[rowIndex].label +
			(gNetRows[rowIndex].value.empty() ? "" : (" (" + gNetRows[rowIndex].value + ")"));
		gNetSelection = 0;
		std::snprintf(gNotice, sizeof(gNotice), "CONFIRM WORLD RELOAD");
		RefreshNetRows();
		return;
	}
	std::string msg;
	const bool ok = NetGameSession::ActivateMultiplayerMenuAction(
		b.action, b.auxIndex, /*inMainMenu=*/false, /*skipConfirm=*/true, msg);
	if(!msg.empty())
		std::snprintf(gNotice, sizeof(gNotice), "%s", msg.c_str());
	if(ok && (b.action == MpMenuRowAction::SoloPlacePing ||
	          b.action == MpMenuRowAction::SoloUnflipCar ||
	          NetGameSession::HasPendingWorldTransition()))
		QuestPda::ForceCloseAll();
	RefreshNetRows();
}


} // namespace detail
} // namespace QuestPda
#endif
