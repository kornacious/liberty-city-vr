#include "common.h"
#if defined(RW_VULKAN) && (defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP)))
#include "QuestNativeSettings.h"
#include "QuestVrLocalization.h"
#include "VrControllerDiagram.h"
#include "Frontend.h"
#include "Font.h"
#include "Sprite2d.h"
#include "Text.h"
#include "ModelSets.h"
#include <stdio.h>
#include <cstring>

namespace androidgame {
static float X(float value) { return value*SCREEN_WIDTH/640.0f; }
static float Y(float value) { return value*SCREEN_HEIGHT/448.0f; }

static constexpr int kDiagramTexW = 768;
static constexpr int kDiagramTexH = 384;
static RwRaster *gDiagramRaster = nil;
static RwTexture *gDiagramTexture = nil;
static uint8_t gDiagramPixels[kDiagramTexW * kDiagramTexH * 4];
static uint64_t gDiagramHash = 0;

static RwTexture *UpdateControllerDiagramTexture(const QuestNativeSettings::Page &page)
{
    if(!gDiagramRaster || !gDiagramTexture) {
        gDiagramRaster = RwRasterCreate(kDiagramTexW, kDiagramTexH, 32,
                                        rwRASTERTYPETEXTURE | rwRASTERFORMAT8888);
        if(!gDiagramRaster) return nil;
        gDiagramTexture = RwTextureCreate(gDiagramRaster);
        if(!gDiagramTexture) {
            RwRasterDestroy(gDiagramRaster);
            gDiagramRaster = nil;
            return nil;
        }
        RwTextureSetFilterMode(gDiagramTexture, rwFILTERLINEAR);
        gDiagramHash = 0;
    }

    VrControllerDiagram::RenderRequest req;
    req.controller = VrControllerProfiles::ClampControllerType(page.diagramController);
    req.profile = page.diagramProfile;
    req.legendMode = VrControllerDiagram::ClampLegendMode(page.diagramLegendMode);
    req.isDetectedController = page.diagramDetected;
    req.showHeader = true;

    const uint64_t hash = VrControllerDiagram::HashRequest(req);
    if(hash != gDiagramHash) {
        VrControllerDiagram::Render(
            gDiagramPixels, kDiagramTexW, kDiagramTexH,
            0, 0, kDiagramTexW, kDiagramTexH,
            req, VrControllerDiagram::MakeNativeMenuPalette());
        uint8_t *dst = RwRasterLock(gDiagramRaster, 0, rwRASTERLOCKWRITE | rwRASTERLOCKNOFETCH);
        if(dst) {
            std::memcpy(dst, gDiagramPixels, sizeof(gDiagramPixels));
            RwRasterUnlock(gDiagramRaster);
            gDiagramHash = hash;
        }
    }
    return gDiagramTexture;
}

static void NativeText(const std::string &text, float x, float y,
                       float scaleX, float scaleY, const CRGBA &colour,
                       bool right = false, bool centered = false)
{
    wchar value[512];
    AsciiToUnicode(text.substr(0, 250).c_str(), value);
    CFont::SetCentreOff();
    CFont::SetJustifyOff();
    CFont::SetRightJustifyOff();
    CFont::SetBackgroundOff();
    CFont::SetPropOn();
    CFont::SetWrapx(SCREEN_WIDTH);
    // Use the original frontend scales uniformly, never shrink individual rows.
    CFont::SetScale(X(scaleX), Y(scaleY));
    if(centered) x -= CFont::GetStringWidth(value, true)*320.0f/SCREEN_WIDTH;
    if(right) CFont::SetRightJustifyOn();
    CFont::SetColor(colour);
    CFont::PrintString(X(x), Y(y), value);
}

void VrDrawNativeSettings()
{
    QuestNativeSettings::Page page;
    if(!VrCollectNativeSettings(page)) return;
    // The shared frontend page is opaque. Legacy widgets read this alpha
    // through FadeIn(), whose old menu animation is bypassed by this presenter.
    FrontEndMenuManager.m_nMenuFadeAlpha = 255;
    CSprite2d::InitPerFrame();
    CFont::InitPerFrame();
    CFont::SetAlphaFade(255.0f);
    RwRenderStateSet(rwRENDERSTATEZTESTENABLE, (void*)FALSE);
    RwRenderStateSet(rwRENDERSTATEZWRITEENABLE, (void*)FALSE);
    RwRenderStateSet(rwRENDERSTATETEXTUREFILTER, (void*)rwFILTERLINEAR);
    RwRenderStateSet(rwRENDERSTATESRCBLEND, (void*)rwBLENDSRCALPHA);
    RwRenderStateSet(rwRENDERSTATEDESTBLEND, (void*)rwBLENDINVSRCALPHA);
    FrontEndMenuManager.m_aMenuSprites[MENUSPRITE_PLAYERSET].Draw(
        CRect(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT), CRGBA(255,255,255,255));
    CFont::SetDropShadowPosition(1);
    CFont::SetDropColor(CRGBA(0,0,0,220));
    const int lang = FrontEndMenuManager.m_PrefsLanguage;
    CFont::SetFontStyle(FONT_HEADING);
    // The original player/settings texture carries its yellow title strip
    // near the bottom. Keep black headings there and the rows above it.
    NativeText(QuestVrLoc::Translate(lang, page.heading), 600, 355, MENUHEADER_WIDTH, MENUHEADER_HEIGHT, CRGBA(0,0,0,255), true);
    CFont::SetFontStyle(FONT_BANK);
    NativeText(QuestVrLoc::Translate(lang, page.subtitle), 110, 32, SMALLESTTEXT_X_SCALE, SMALLESTTEXT_Y_SCALE, CRGBA(210,190,145,255));
    if(page.controllerDiagram) {
        if(RwTexture *tex = UpdateControllerDiagramTexture(page)) {
            CSprite2d diagramSprite;
            diagramSprite.m_pTexture = tex;
            diagramSprite.Draw(CRect(X(24), Y(50), X(616), Y(340)), CRGBA(255,255,255,255));
            diagramSprite.m_pTexture = nil;
        }
        CFont::SetFontStyle(FONT_BANK);
        NativeText(QuestVrLoc::Translate(lang, "L2 / R2 CONTROLLER   A ON-FOOT / VEHICLE   B BACK"),
                   40.0f, 420, SMALLESTTEXT_X_SCALE, SMALLESTTEXT_Y_SCALE, CRGBA(210,190,145,255));
        CFont::DrawFonts();
        CFont::SetRightJustifyOff();
        return;
    }
    CFont::SetFontStyle(FONT_LOCALE(FONT_HEADING));
    const int first = page.First();
    const bool showRadioStrip = page.radioStation >= 0 && first == 0;
    const bool textOnlyRadioStrip = showRadioStrip && ModelSets::IsModernActive();
    const float radioStripHeight = textOnlyRadioStrip ? 28.0f : 65.0f;
    for(int i=first;i<(int)page.rows.size() && i<first+QuestNativeSettings::Page::RowsPerPage;++i) {
        const auto &row = page.rows[i];
        const float y = 64.0f+(i-first)*(page.categories ? 26.0f : 20.0f)+
            (showRadioStrip && i >= 3 ? radioStripHeight : 0.0f);
        if(row.selected) CSprite2d::DrawRect(CRect(X(10),Y(y-(page.categories ? 4 : 2)),X(630),Y(y+(page.categories ? 23 : 18))),CRGBA(100,200,50,50));
        const CRGBA colour = !row.available ? CRGBA(160,146,114,255) :
            row.selected ? CRGBA(255,217,106,255) : CRGBA(235,170,50,255);
        if(page.categories) {
            NativeText(QuestVrLoc::Translate(lang, row.label), 320, y, BIGTEXT_X_SCALE, BIGTEXT_Y_SCALE, colour, false, true);
        } else {
            NativeText(QuestVrLoc::Translate(lang, row.label), 110, y, MEDIUMTEXT_X_SCALE, MEDIUMTEXT_Y_SCALE, colour);
            if(row.sliderProgress >= 0.0f) {
                const float progress = row.sliderProgress > 1.0f ? 1.0f : row.sliderProgress;
                FrontEndMenuManager.DisplaySlider(X(330),Y(y),Y(2),Y(16),X(190),progress);
            } else if(!row.value.empty()) {
                NativeText(QuestVrLoc::Translate(lang, row.value), 530, y, MEDIUMTEXT_X_SCALE, MEDIUMTEXT_Y_SCALE, colour, true);
            }
        }
    }
    if(showRadioStrip) {
        // Preserve the original station-to-sprite mapping: texture order does
        // not match radio tuning order. Untuned stations use the original red.
        static const int sprites[] = { FE_RADIO1, FE_RADIO2, FE_RADIO5, FE_RADIO7,
            FE_RADIO8, FE_RADIO3, FE_RADIO4, FE_RADIO6, FE_RADIO9 };
        const int count = page.customRadioAvailable ? 10 : 9;
        const float size = page.customRadioAvailable ? 36.0f : 40.0f;
        const float start = (640.0f-(count*size+(count-1)*5.0f))*0.5f;
        for(int station=0;station<count;++station) {
            const float x = start+station*(size+5.0f);
            const bool selected = station == page.radioStation;
            if(textOnlyRadioStrip) {
                static const char *const stations[] = { "HEAD", "DOUBLE", "K-JAH", "RISE",
                    "LIPS", "GAME", "MSX", "FLASH", "CHAT", "USER" };
                const CRGBA colour = selected ? CRGBA(255,217,106,255) : CRGBA(195,160,105,255);
                NativeText(stations[station], x+size*0.5f, 130, 0.35f, 0.65f, colour, false, true);
                continue;
            }
            const CRGBA tint = selected ? CRGBA(255,255,255,255) : CRGBA(225,0,0,170);
            auto &sprite = station == 9 ? FrontEndMenuManager.m_aMenuSprites[MENUSPRITE_MP3LOGO] :
                FrontEndMenuManager.m_aFrontEndSprites[sprites[station]];
            sprite.Draw(CRect(X(x),Y(130),X(x+size),Y(130+size)),tint);
        }
    }
    CFont::SetFontStyle(FONT_BANK);
    // Non-editable explanatory text uses the original helper font.
    if(page.rows.empty()) for(size_t i=0;i<page.notes.size() && i<15;++i)
        NativeText(QuestVrLoc::Translate(lang, page.notes[i]),40,64.0f+(float)i*18.0f,SMALLESTTEXT_X_SCALE,SMALLESTTEXT_Y_SCALE,CRGBA(235,170,50,255));
    if(page.showStatusNotes && !page.rows.empty()) for(size_t i=0;i<page.notes.size() && i<3;++i)
        NativeText(QuestVrLoc::Translate(lang, page.notes[i]),40,280.0f+(float)i*18.0f,SMALLESTTEXT_X_SCALE,SMALLESTTEXT_Y_SCALE,CRGBA(235,170,50,255));
    if(!page.categories && page.rows.size()>QuestNativeSettings::Page::RowsPerPage) {
        char number[64];
        snprintf(number,sizeof(number),"%d / %d",page.Selected()+1,(int)page.rows.size());
        NativeText(number,598,333,SMALLESTTEXT_X_SCALE,SMALLESTTEXT_Y_SCALE,CRGBA(210,190,145,255),true);
    }
    NativeText(QuestVrLoc::Translate(lang, "STICK SELECT / ADJUST   L2 / R2 ADJUST   A SELECT   B BACK"),(page.categories ? 40.0f : 110.0f),420,SMALLESTTEXT_X_SCALE,SMALLESTTEXT_Y_SCALE,CRGBA(210,190,145,255));
    CFont::DrawFonts();
    CFont::SetRightJustifyOff();
}
}
#endif
