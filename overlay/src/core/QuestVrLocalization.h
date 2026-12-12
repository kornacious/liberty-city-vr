#pragma once
#include <cctype>
#include <string>

// Centralized 5-language localization for Liberty City VR settings & LovePad 2001 PDA.
// Follows GTA III FrontEndMenuManager.m_PrefsLanguage:
//   0 = English, 1 = French, 2 = German, 3 = Italian, 4 = Spanish (Spain).
// Uses clean uppercase ASCII so CFont (Frontend), QuestPdaUi (5x7 bitmap), and
// vrdebug (legacy overlay) render every character crisply without missing glyphs.
namespace QuestVrLoc {

enum Language {
	LangEnglish = 0,
	LangFrench  = 1,
	LangGerman  = 2,
	LangItalian = 3,
	LangSpanish = 4,
	LangCount   = 5
};

inline int ClampLang(int lang) {
	return (lang >= 0 && lang < LangCount) ? lang : LangEnglish;
}

inline std::string ToUpperAscii(const std::string &in) {
	std::string out;
	out.reserve(in.size());
	for(unsigned char ch : in) {
		out.push_back((char)std::toupper(ch));
	}
	return out;
}

const char *LookupExact(int lang, const std::string &upper);
std::string Translate(int lang, const std::string &text);

} // namespace QuestVrLoc
