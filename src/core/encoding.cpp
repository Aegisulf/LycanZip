#include "lycan/encoding.h"

#include <windows.h>

#include <algorithm>
#include <cmath>

namespace lycan {
namespace {

struct Score {
    double sum = 0;
    int units = 0;  // not ASCII
    int invalid = 0;
    double Mean() const { return units ? (sum - 3.0 * invalid) / units : 0; }
};

bool Between(unsigned v, unsigned lo, unsigned hi) { return v >= lo && v <= hi; }

// ---- UTF-8 ----------------------------------------------------------------
Score ScoreUtf8(const std::string& s) {
    Score r;
    size_t i = 0;
    while (i < s.size()) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        if (c < 0x80) { ++i; continue; }
        int len = (c >= 0xC2 && c <= 0xDF) ? 2 : (c >= 0xE0 && c <= 0xEF) ? 3 : (c >= 0xF0 && c <= 0xF4) ? 4 : 0;
        bool ok = len && i + len <= s.size();
        for (int k = 1; ok && k < len; ++k) ok = (static_cast<unsigned char>(s[i + k]) & 0xC0) == 0x80;
        ++r.units;
        if (!ok) { ++r.invalid; ++i; continue; }
        r.sum += 2.0;  // a valid UTF-8 multi-byte sequence is very unlikely to be a coincidence
        i += len;
    }
    return r;
}

// ---- Big5 (CP950) -----------------------------------------------------------
Score ScoreBig5(const std::string& s) {
    Score r;
    size_t i = 0;
    while (i < s.size()) {
        unsigned lead = static_cast<unsigned char>(s[i]);
        if (lead < 0x80) { ++i; continue; }
        ++r.units;
        unsigned trail = i + 1 < s.size() ? static_cast<unsigned char>(s[i + 1]) : 0;
        bool trailOk = Between(trail, 0x40, 0x7E) || Between(trail, 0xA1, 0xFE);
        if (lead == 0x80 || lead == 0xFF || !Between(lead, 0x81, 0xFE) || !trailOk) { ++r.invalid; ++i; continue; }
        double w;
        if (Between(lead, 0xA4, 0xC6)) w = 1.0;           // common characters
        else if (Between(lead, 0xA1, 0xA3)) w = 0.6;      // punctuation and symbols
        else if (Between(lead, 0xC9, 0xF9)) w = 0.35;     // less common characters
        else if (lead < 0xA1) w = 0.1;                    // extension area (HKSCS etc.)
        else w = 0.2;
        r.sum += w;
        i += 2;
    }
    return r;
}

// ---- GBK (CP936) --------------------------------------------------------------
Score ScoreGbk(const std::string& s) {
    Score r;
    size_t i = 0;
    while (i < s.size()) {
        unsigned lead = static_cast<unsigned char>(s[i]);
        if (lead < 0x80) { ++i; continue; }
        ++r.units;
        unsigned trail = i + 1 < s.size() ? static_cast<unsigned char>(s[i + 1]) : 0;
        bool trailOk = Between(trail, 0x40, 0x7E) || Between(trail, 0x80, 0xFE);
        if (lead == 0x80 || lead == 0xFF || !trailOk) { ++r.invalid; ++i; continue; }
        bool gb2312Trail = trail >= 0xA1;
        double w;
        if (Between(lead, 0xB0, 0xD7)) w = gb2312Trail ? 1.0 : 0.15;   // GB2312 level 1
        else if (Between(lead, 0xD8, 0xF7)) w = gb2312Trail ? 0.6 : 0.15;  // GB2312 level 2
        else if (Between(lead, 0xA1, 0xA9)) w = gb2312Trail ? 0.6 : 0.15;  // symbols
        else w = 0.2;                                                   // GBK extension
        r.sum += w;
        i += 2;
    }
    return r;
}

// ---- Shift-JIS (CP932) ---------------------------------------------------------
Score ScoreSjis(const std::string& s) {
    Score r;
    size_t i = 0;
    while (i < s.size()) {
        unsigned c = static_cast<unsigned char>(s[i]);
        if (c < 0x80) { ++i; continue; }
        ++r.units;
        if (Between(c, 0xA1, 0xDF)) { r.sum += 0.4; ++i; continue; }  // half-width katakana
        bool isLead = Between(c, 0x81, 0x9F) || Between(c, 0xE0, 0xFC);
        unsigned trail = i + 1 < s.size() ? static_cast<unsigned char>(s[i + 1]) : 0;
        bool trailOk = (Between(trail, 0x40, 0x7E) || Between(trail, 0x80, 0xFC));
        if (!isLead || !trailOk) { ++r.invalid; ++i; continue; }
        double w;
        if (c == 0x82 && Between(trail, 0x9F, 0xF1)) w = 1.3;        // hiragana
        else if (c == 0x83 && Between(trail, 0x40, 0x96)) w = 1.3;   // katakana
        else if (Between(c, 0x88, 0x9F)) w = 1.0;                    // level 1 kanji
        else if (Between(c, 0xE0, 0xEA)) w = 0.9;                    // level 2 kanji
        else if (c == 0x81 || c == 0x82 || c == 0x83 || c == 0x84) w = 0.6;
        else w = 0.2;
        r.sum += w;
        i += 2;
    }
    return r;
}

// ---- EUC-KR / UHC (CP949) ---------------------------------------------------------
Score ScoreKorean(const std::string& s) {
    Score r;
    size_t i = 0;
    while (i < s.size()) {
        unsigned lead = static_cast<unsigned char>(s[i]);
        if (lead < 0x80) { ++i; continue; }
        ++r.units;
        unsigned trail = i + 1 < s.size() ? static_cast<unsigned char>(s[i + 1]) : 0;
        bool trailOk = Between(trail, 0x41, 0x5A) || Between(trail, 0x61, 0x7A) || Between(trail, 0x81, 0xFE);
        if (lead == 0x80 || lead == 0xFF || !trailOk) { ++r.invalid; ++i; continue; }
        double w;
        if (Between(lead, 0xB0, 0xC8) && trail >= 0xA1) w = 1.2;       // KS X 1001 hangul
        else if (Between(lead, 0xCA, 0xFD) && trail >= 0xA1) w = 0.3;  // hanja
        else if (Between(lead, 0xA1, 0xAF) && trail >= 0xA1) w = 0.5;  // symbols
        else if (Between(lead, 0x81, 0xA0)) w = 0.5;                   // UHC extension hangul
        else w = 0.15;
        r.sum += w;
        i += 2;
    }
    return r;
}

// ---- Cyrillic single-byte (CP866, Windows-1251) ----------------------------------------
// Every byte is one character, so the double-byte structure says nothing. Three things do:
// - how common the letter is in Russian (the frequent letters of one code page are mostly rare letters or symbols in the other,
//   which is what separates CP866 from Windows-1251, and Cyrillic from a CJK code page);
// - letter case: an upper-case letter right after a lower-case one is unlikely;
// - a Cyrillic letter next to a Latin letter in the same word is unlikely: that is how a Western name in another code page looks
//   (Größe or Café, made on a German or French system), and it must not be taken for Cyrillic.

// The character of a byte >= 0x80: a Cyrillic letter (U+0400..U+04FF), 0 for anything else, 0xFFFF for a byte the code page does not have.
unsigned CyrillicChar(unsigned cp, unsigned b) {
    if (cp == kCpOem866) {
        if (b <= 0x9F) return 0x410 + (b - 0x80);               // А..Я
        if (b <= 0xAF) return 0x430 + (b - 0xA0);               // а..п
        if (Between(b, 0xE0, 0xEF)) return 0x440 + (b - 0xE0);  // р..я
        static const unsigned extra[] = {0x401, 0x451, 0x404, 0x454, 0x407, 0x457, 0x40E, 0x45E};  // Ё ё Є є Ї ї Ў ў
        if (Between(b, 0xF0, 0xF7)) return extra[b - 0xF0];
        return 0;                                               // box drawing, symbols
    }
    if (b >= 0xC0) return 0x410 + (b - 0xC0);                   // А..я
    switch (b) {
        case 0x98: return 0xFFFF;                               // not assigned in Windows-1251
        case 0xA8: return 0x401; case 0xB8: return 0x451;       // Ё ё
        case 0xAA: return 0x404; case 0xBA: return 0x454;       // Є є
        case 0xB2: return 0x406; case 0xB3: return 0x456;       // І і
        case 0xAF: return 0x407; case 0xBF: return 0x457;       // Ї ї
        case 0xA1: return 0x40E; case 0xA2: return 0x45E;       // Ў ў
        case 0xA5: return 0x490; case 0xB4: return 0x491;       // Ґ ґ
        default: return 0;                                      // punctuation, the letters of other Slavic languages
    }
}

bool IsCyrillicUpper(unsigned ch) { return Between(ch, 0x400, 0x42F) || ch == 0x490; }

// How common the letter is in Russian file names (the frequency of the letter in Russian text, in three steps).
double CyrillicWeight(unsigned ch) {
    if (Between(ch, 0x410, 0x42F)) ch += 0x20;
    if (Between(ch, 0x430, 0x44F)) {
        //                            а    б    в    г    д    е    ж    з    и    й    к    л    м    н    о    п
        static const double w[32] = {1.2, 0.8, 1.2, 0.8, 1.2, 1.2, 0.3, 0.8, 1.2, 0.8, 1.2, 1.2, 1.2, 1.2, 1.2, 1.2,
        //                            р    с    т    у    ф    х    ц    ч    ш    щ    ъ    ы    ь    э    ю    я
                                     1.2, 1.2, 1.2, 1.2, 0.3, 0.3, 0.3, 0.8, 0.3, 0.3, 0.3, 0.8, 0.8, 0.3, 0.3, 0.8};
        return w[ch - 0x430];
    }
    switch (ch) {
        case 0x406: case 0x456: case 0x407: case 0x457: case 0x404: case 0x454: return 0.6;  // і ї є: common in Ukrainian
        default: return 0.3;                                                                // ё ґ ў
    }
}

bool IsAsciiLetter(unsigned b) { return Between(b | 0x20, 'a', 'z'); }

Score ScoreCyrillic(unsigned cp, const std::string& s) {
    Score r;
    for (size_t i = 0; i < s.size(); ++i) {
        const unsigned b = static_cast<unsigned char>(s[i]);
        if (b < 0x80) continue;
        ++r.units;
        const unsigned ch = CyrillicChar(cp, b);
        if (ch == 0xFFFF) { ++r.invalid; continue; }
        if (!ch) continue;  // a symbol in a name: no evidence either way
        const unsigned prev = i ? static_cast<unsigned char>(s[i - 1]) : 0;
        const unsigned next = i + 1 < s.size() ? static_cast<unsigned char>(s[i + 1]) : 0;
        if (IsAsciiLetter(prev) || IsAsciiLetter(next)) continue;  // Cyrillic glued to Latin: a Western name, most likely
        double w = CyrillicWeight(ch);
        if (IsCyrillicUpper(ch)) {
            const unsigned pch = prev >= 0x80 ? CyrillicChar(cp, prev) : 0;
            const bool afterLower = pch && pch != 0xFFFF && !IsCyrillicUpper(pch);
            w *= afterLower ? 0.1 : 0.9;  // upper case starts a word, or the word is all upper case
        }
        r.sum += w;
    }
    return r;
}

Score Run(unsigned cp, const std::string& s) {
    switch (cp) {
        case kCpUtf8: return ScoreUtf8(s);
        case kCpBig5: return ScoreBig5(s);
        case kCpGbk: return ScoreGbk(s);
        case kCpShiftJis: return ScoreSjis(s);
        case kCpOem866:
        case kCpCyrillic: return ScoreCyrillic(cp, s);
        default: return ScoreKorean(s);
    }
}

}  // namespace

EncodingGuess DetectNameEncoding(const std::vector<std::string>& names, unsigned systemAcp) {
    EncodingGuess g;
    std::string all;
    for (auto& n : names)
        if (std::any_of(n.begin(), n.end(), [](char c) { return static_cast<unsigned char>(c) >= 0x80; })) {
            all += n;
            all += '\n';  // separator, so that the bytes of neighbouring names do not join up
        }
    if (all.empty()) return g;

    static const unsigned cands[] = {kCpUtf8, kCpBig5, kCpGbk, kCpShiftJis, kCpEucKr, kCpOem866, kCpCyrillic};
    int bestUnits = 0;
    for (unsigned cp : cands) {
        Score s = Run(cp, all);
        bestUnits = std::max(bestUnits, s.units);
        // If a name contains an invalid sequence it counts against UTF-8 (its validity is decided in one go, but the invalid ones are not counted)
        double mean = (cp == kCpUtf8 && s.invalid) ? -1.0 : s.Mean();
        g.ranked.push_back({cp, mean});
    }
    // Two safeguards: the ANSI code page of the system gets a small bonus (Big5 / GBK are close, and this leans towards the language of the user)
    // (a Cyrillic system: its ANSI code page is 1251, but zip tools write names in its OEM code page 866, so both lean that way)
    for (auto& c : g.ranked)
        if (c.codepage == systemAcp || (systemAcp == kCpCyrillic && c.codepage == kCpOem866)) c.score += 0.05;
    // On a Greek, Hebrew, Arabic or Thai system the OEM code page has its letters where CP866 has Cyrillic (CP737 even in the same
    // places), and its own archives were decoded right by the OEM fallback before: Cyrillic must have clearly more evidence there.
    if (systemAcp == 1253 || systemAcp == 1255 || systemAcp == 1256 || systemAcp == 874)
        for (auto& c : g.ranked)
            if (c.codepage == kCpOem866 || c.codepage == kCpCyrillic) c.score -= 0.35;
    std::stable_sort(g.ranked.begin(), g.ranked.end(),
                     [](const EncodingCandidate& a, const EncodingCandidate& b) { return a.score > b.score; });

    const auto& best = g.ranked[0];
    if (best.score < 0.55) return g;  // no candidate stands out: keep the sample (the caller uses the OEM decoding)
    g.codepage = best.codepage;
    g.score = best.score;
    // With little evidence (a few characters) a small score gap means nothing: ask for confirmation more readily.
    const double margin = bestUnits < 8 ? 0.35 : 0.15;
    g.ambiguous = g.ranked.size() > 1 && best.score - g.ranked[1].score < margin && g.ranked[1].score >= 0.55;
    return g;
}

std::wstring DecodeName(const std::string& raw, unsigned codepage) {
    if (raw.empty()) return {};
    int n = MultiByteToWideChar(codepage, 0, raw.data(), static_cast<int>(raw.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(codepage, 0, raw.data(), static_cast<int>(raw.size()), w.data(), n);
    return w;
}

bool TryRecoverRawBytes(const std::wstring& decoded, std::string& raw) {
    raw.clear();
    if (decoded.empty()) return true;
    BOOL usedDefault = FALSE;
    int n = WideCharToMultiByte(kCpOem437, WC_NO_BEST_FIT_CHARS, decoded.data(), static_cast<int>(decoded.size()),
                                nullptr, 0, nullptr, &usedDefault);
    if (n <= 0 || usedDefault) return false;
    raw.resize(static_cast<size_t>(n));
    usedDefault = FALSE;
    WideCharToMultiByte(kCpOem437, WC_NO_BEST_FIT_CHARS, decoded.data(), static_cast<int>(decoded.size()), raw.data(), n,
                        nullptr, &usedDefault);
    return !usedDefault;
}

const wchar_t* CodepageName(unsigned cp) {
    switch (cp) {
        case kCpUtf8: return L"UTF-8";
        case kCpBig5: return L"Big5 (CP950)";
        case kCpGbk: return L"GBK (CP936)";
        case kCpShiftJis: return L"Shift-JIS (CP932)";
        case kCpEucKr: return L"EUC-KR (CP949)";
        case kCpOem437: return L"CP437";
        case kCpOem866: return L"CP866 (DOS Cyrillic)";
        case kCpCyrillic: return L"Windows-1251 (Cyrillic)";
        default: return L"?";
    }
}

}  // namespace lycan
