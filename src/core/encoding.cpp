#include "lycan/encoding.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <iterator>

namespace lycan {
namespace {

struct Score {
    double sum = 0;
    int units = 0;  // not ASCII
    int invalid = 0;
    double Mean() const { return units ? (sum - 3.0 * invalid) / units : 0; }
};

bool Between(unsigned v, unsigned lo, unsigned hi) { return v >= lo && v <= hi; }
bool IsAsciiLetter(unsigned b) { return Between(b | 0x20, 'a', 'z'); }

// A double-byte character at i whose trail byte is a Latin letter that goes on into a Latin word (a Latin letter before the lead
// byte or after the trail byte): in a real CJK name that is rare, but it is how a Western or Turkish name in a single-byte code
// page looks (İSTANBUL, Año: one accented letter, then more Latin letters). Such a pair is weak evidence.
bool InLatinWord(const std::string& s, size_t i) {
    auto at = [&](size_t k) { return k < s.size() ? static_cast<unsigned char>(s[k]) : 0u; };
    return IsAsciiLetter(at(i + 1)) && ((i && IsAsciiLetter(at(i - 1))) || IsAsciiLetter(at(i + 2)));
}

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
        if (InLatinWord(s, i)) w = 0.1;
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
        if (InLatinWord(s, i)) w = 0.1;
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
        if (InLatinWord(s, i)) w = 0.1;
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
        if (InLatinWord(s, i)) w = 0.1;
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
    if (cp == kCpKoi8r) {
        // 0xC0..0xDF lower case, 0xE0..0xFF the same letters in upper case, in the order of the Latin transliteration
        static const unsigned lower[32] = {0x44E, 0x430, 0x431, 0x446, 0x434, 0x435, 0x444, 0x433,   // ю а б ц д е ф г
                                           0x445, 0x438, 0x439, 0x43A, 0x43B, 0x43C, 0x43D, 0x43E,   // х и й к л м н о
                                           0x43F, 0x44F, 0x440, 0x441, 0x442, 0x443, 0x436, 0x432,   // п я р с т у ж в
                                           0x44C, 0x44B, 0x437, 0x448, 0x44D, 0x449, 0x447, 0x44A};  // ь ы з ш э щ ч ъ
        if (b >= 0xE0) return lower[b - 0xE0] - 0x20;
        if (b >= 0xC0) return lower[b - 0xC0];
        if (b == 0xA3) return 0x451;                            // ё
        if (b == 0xB3) return 0x401;                            // Ё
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

// ---- Turkish (CP857) ------------------------------------------------------------------
// Turkish is written in Latin letters with a few special ones, so a name is mostly ASCII with a lone non-ASCII byte (or two or
// three) inside a word. Evidence: the six letters only Turkish has (ı İ ş Ş ğ Ğ) in such a place. The letters Turkish shares with
// German and French (ç ö ü â î û) are weaker evidence: a name with only those passes the threshold just barely, and that is harmless,
// because CP437 / 850 have them on the same bytes (Müller decodes the same); other accented letters (é ä ß ñ ...) are not Turkish and
// count against it, so that a German, French or Spanish name in CP437 / 850 still gets no decision. Long runs of non-ASCII bytes
// (CJK, Cyrillic, Thai) are not Turkish words: no credit.
double TurkishWeight(unsigned b) {
    switch (b) {
        case 0x8D: case 0x98: case 0x9E: case 0x9F: case 0xA6: case 0xA7: return 1.2;  // ı İ Ş ş Ğ ğ
        case 0x80: case 0x87: case 0x81: case 0x9A: case 0x94: case 0x99: return 0.6;  // Ç ç ü Ü ö Ö
        case 0x83: case 0x8C: case 0x96: case 0xB6: case 0xD7: case 0xEA: return 0.3;  // â î û Â Î Û
        case 0xD5: return -3.0;                                                        // not assigned in CP857
        default: return -0.5;
    }
}

Score ScoreTurkish(const std::string& s) {
    Score r;
    size_t i = 0;
    while (i < s.size()) {
        if (static_cast<unsigned char>(s[i]) < 0x80) { ++i; continue; }
        size_t end = i;
        while (end < s.size() && static_cast<unsigned char>(s[end]) >= 0x80) ++end;
        const bool glued = (i && IsAsciiLetter(static_cast<unsigned char>(s[i - 1]))) ||
                           (end < s.size() && IsAsciiLetter(static_cast<unsigned char>(s[end])));
        for (size_t k = i; k < end; ++k) {
            ++r.units;
            const double w = TurkishWeight(static_cast<unsigned char>(s[k]));
            if (w < 0) r.sum += w;                         // a letter Turkish does not use: against, wherever it is
            else if (glued && end - i <= 3) r.sum += w;   // inside a word made of Latin letters
        }
        i = end;
    }
    return r;
}

// ---- Thai (CP874 / TIS-620) ------------------------------------------------------------
// Thai has a strict order: a leading vowel (เ แ โ ใ ไ) comes before a consonant, the vowel and tone marks above and below
// (ั ิ ี ึ ื ุ ู ่ ้ ๊ ๋ ็ ์) after one. Double-byte CJK or Cyrillic bytes read as Thai break that order all the time.
// Thai is not glued to Latin letters: a Thai letter next to one is an accented letter of a Western name (ñ in Año is ค), no credit.
enum ThaiClass { kThaiNone, kThaiCons, kThaiLead, kThaiAbove, kThaiTone, kThaiFollow, kThaiDigit, kThaiBad };

ThaiClass ThaiOf(unsigned b) {
    if (Between(b, 0xA1, 0xCE)) return kThaiCons;                                     // ก..ฮ
    if (Between(b, 0xE0, 0xE4)) return kThaiLead;                                     // เ แ โ ใ ไ
    if (b == 0xD1 || Between(b, 0xD4, 0xDA)) return kThaiAbove;                       // ั ิ ี ึ ื ุ ู ฺ
    if (Between(b, 0xE7, 0xEE)) return kThaiTone;                                     // ็ ่ ้ ๊ ๋ ์ ํ ๎
    if (b == 0xCF || b == 0xD0 || b == 0xD2 || b == 0xD3 || b == 0xE5 || b == 0xE6) return kThaiFollow;  // ฯ ะ า ำ ๅ ๆ
    if (Between(b, 0xF0, 0xF9)) return kThaiDigit;
    if (Between(b, 0xDB, 0xDE) || Between(b, 0xFA, 0xFF)) return kThaiBad;            // not assigned
    if (b == 0x80 || b == 0x85 || Between(b, 0x91, 0x97) || b == 0xA0 || b == 0xDF) return kThaiNone;  // € … quotes dashes ฿
    return kThaiBad;                                                                  // 0x81..0x9F gaps
}

Score ScoreThai(const std::string& s) {
    Score r;
    ThaiClass prev = kThaiNone;
    for (size_t i = 0; i < s.size(); ++i) {
        const unsigned b = static_cast<unsigned char>(s[i]);
        if (b < 0x80) { prev = kThaiNone; continue; }
        ++r.units;
        const ThaiClass c = ThaiOf(b);
        if (c != kThaiBad && ((i && IsAsciiLetter(static_cast<unsigned char>(s[i - 1]))) ||
                              (i + 1 < s.size() && IsAsciiLetter(static_cast<unsigned char>(s[i + 1]))))) {
            prev = kThaiNone;
            continue;
        }
        const ThaiClass next = i + 1 < s.size() && static_cast<unsigned char>(s[i + 1]) >= 0x80
                                   ? ThaiOf(static_cast<unsigned char>(s[i + 1])) : kThaiNone;
        switch (c) {
            case kThaiBad: ++r.invalid; break;
            case kThaiCons: r.sum += (b == 0xA3 || b == 0xA5 || b == 0xC4 || b == 0xC6) ? 0.4 : 1.1; break;  // ฃ ฅ ฤ ฦ: rare
            case kThaiLead: if (next == kThaiCons) r.sum += 1.1; else ++r.invalid; break;
            case kThaiAbove: if (prev == kThaiCons) r.sum += 1.1; else ++r.invalid; break;
            case kThaiTone: if (prev == kThaiCons || prev == kThaiAbove) r.sum += 1.1; else ++r.invalid; break;
            case kThaiFollow: r.sum += (prev == kThaiCons || prev == kThaiAbove || prev == kThaiTone) ? 1.0 : 0.1; break;
            case kThaiDigit: r.sum += 0.3; break;
            case kThaiNone: break;
        }
        prev = c;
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
        case kCpKoi8r:
        case kCpCyrillic: return ScoreCyrillic(cp, s);
        case kCpOem857: return ScoreTurkish(s);
        case kCpThai: return ScoreThai(s);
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

    static const unsigned cands[] = {kCpUtf8,   kCpBig5,     kCpGbk,  kCpShiftJis, kCpEucKr,
                                     kCpOem866, kCpCyrillic, kCpKoi8r, kCpOem857,  kCpThai};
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
        if (c.codepage == systemAcp || (systemAcp == kCpCyrillic && c.codepage == kCpOem866) ||
            (systemAcp == 1254 && c.codepage == kCpOem857))  // Turkish system: ANSI 1254, zip tools write OEM 857
            c.score += 0.05;
    // On a Greek, Hebrew, Arabic or Thai system the OEM code page has its letters where CP866 has Cyrillic (CP737 even in the same
    // places), and its own archives were decoded right by the OEM fallback before: Cyrillic must have clearly more evidence there.
    if (systemAcp == 1253 || systemAcp == 1255 || systemAcp == 1256 || systemAcp == 874)
        for (auto& c : g.ranked)
            if (c.codepage == kCpOem866 || c.codepage == kCpCyrillic || c.codepage == kCpKoi8r) c.score -= 0.35;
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

// ---- Big5-UAO ---------------------------------------------------------------
constexpr wchar_t kBig5Uao[] = {
#include "big5_uao.inc"
};
constexpr unsigned kUaoTrails = 157;
static_assert(std::size(kBig5Uao) == (0xFE - 0x81 + 1) * kUaoTrails);

static std::wstring DecodeBig5Uao(const std::string& s) {
    std::wstring w;
    w.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        const unsigned lead = static_cast<unsigned char>(s[i]);
        if (lead < 0x80) { w += static_cast<wchar_t>(lead); continue; }
        const unsigned trail = i + 1 < s.size() ? static_cast<unsigned char>(s[i + 1]) : 0;
        const bool low = Between(trail, 0x40, 0x7E);
        if (!Between(lead, 0x81, 0xFE) || !(low || Between(trail, 0xA1, 0xFE))) { w += L'\xFFFD'; continue; }  // the next byte stands for itself
        w += kBig5Uao[(lead - 0x81) * kUaoTrails + (low ? trail - 0x40 : trail - 0xA1 + 63)];
        ++i;
    }
    return w;
}

std::wstring DecodeName(const std::string& raw, unsigned codepage) {
    if (raw.empty()) return {};
    if (codepage == kCpBig5Uao) return DecodeBig5Uao(raw);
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
        case kCpBig5Uao: return L"Big5-UAO";
        case kCpGbk: return L"GBK (CP936)";
        case kCpShiftJis: return L"Shift-JIS (CP932)";
        case kCpEucKr: return L"EUC-KR (CP949)";
        case kCpOem437: return L"CP437 (DOS US)";
        case kCpOem850: return L"CP850 (DOS Western European)";
        case kCpOem866: return L"CP866 (DOS Cyrillic)";
        case kCpCyrillic: return L"Windows-1251 (Cyrillic)";
        case kCpKoi8r: return L"KOI8-R (Cyrillic)";
        case kCpOem857: return L"CP857 (DOS Turkish)";
        case kCpThai: return L"Windows-874 (Thai)";
        default: return L"?";
    }
}

}  // namespace lycan
