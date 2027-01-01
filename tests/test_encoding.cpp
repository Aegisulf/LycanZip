// Unit tests of file name encoding detection: real file names are encoded with each code page, then the detection result and the recovery are checked.
#include "no_dialogs.h"
#include <windows.h>

#include <cstdio>
#include <string>
#include <vector>

#include "lycan/encoding.h"

using namespace lycan;

static int failures = 0;
#define EXPECT(cond)                                                     \
    do {                                                                 \
        if (!(cond)) {                                                   \
            std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #cond); \
            ++failures;                                                  \
        }                                                                \
    } while (0)

static std::string Enc(const std::wstring& w, unsigned cp) {
    int n = WideCharToMultiByte(cp, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(cp, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}

static void Case(const char* label, unsigned cp, const std::vector<std::wstring>& names, unsigned acp) {
    std::vector<std::string> raw;
    for (auto& n : names) raw.push_back(Enc(n, cp));
    auto g = DetectNameEncoding(raw, acp);
    bool ok = g.codepage == cp;
    std::printf("%-28s acp=%u -> %u (score %.2f)%s %s\n", label, acp, g.codepage, g.score, g.ambiguous ? " ambiguous" : "",
                ok ? "ok" : "MISMATCH");
    if (!ok) {
        ++failures;
        for (auto& c : g.ranked) std::printf("    cp%u %.2f\n", c.codepage, c.score);
    }
    // Recovery check: decode back to the original string
    if (ok)
        for (size_t i = 0; i < names.size(); ++i) EXPECT(DecodeName(raw[i], cp) == names[i]);
}

int main() {
    const std::vector<std::wstring> tw = {L"測試資料夾/報告書.docx", L"測試資料夾/會議紀錄.txt", L"使用手冊.pdf"};
    const std::vector<std::wstring> cn = {L"测试资料夹/报告书.docx", L"测试资料夹/会议记录.txt", L"使用手册.pdf"};
    const std::vector<std::wstring> jp = {L"テスト/日本語のファイル.txt", L"設計書/説明資料.pptx", L"ひらがなカタカナ.txt"};
    const std::vector<std::wstring> kr = {L"한국어/파일.txt", L"프로젝트/설계문서.docx", L"안녕하세요.txt"};
    const std::vector<std::wstring> one_tw = {L"我的文件.txt"};

    Case("Big5 (acp 950)", kCpBig5, tw, 950);
    Case("Big5 (acp 936)", kCpBig5, tw, 936);   // a non-Traditional-Chinese system should also get it right
    Case("Big5 (acp 1252)", kCpBig5, tw, 1252);
    Case("GBK (acp 936)", kCpGbk, cn, 936);
    Case("GBK (acp 950)", kCpGbk, cn, 950);     // a Traditional Chinese system receives a Simplified Chinese archive
    Case("GBK (acp 1252)", kCpGbk, cn, 1252);
    Case("Shift-JIS (acp 950)", kCpShiftJis, jp, 950);
    Case("Shift-JIS (acp 1252)", kCpShiftJis, jp, 1252);
    Case("EUC-KR (acp 950)", kCpEucKr, kr, 950);
    Case("Big5 single short name", kCpBig5, one_tw, 950);

    // Cyrillic: CP866 (what zip tools of a Russian system write) and Windows-1251, on a Russian and on other systems
    const std::vector<std::wstring> ru = {L"Документы/Отчет за 2023 год.docx", L"Документы/Протокол совещания.txt", L"Фотографии/Отпуск на море.jpg"};
    const std::vector<std::wstring> ru_lower = {L"проект/описание задачи.txt", L"проект/исходники/главный.cpp"};
    const std::vector<std::wstring> ru_caps = {L"ВАЖНО/СПИСОК.txt", L"ДОГОВОР 15.pdf"};
    const std::vector<std::wstring> uk = {L"Документи/Звіт про роботу.docx", L"Фотографії/Відпустка.jpg"};
    const std::vector<std::wstring> ru_short = {L"Отчет.doc"};
    Case("CP866 (acp 1251)", kCpOem866, ru, 1251);
    Case("CP866 (acp 950)", kCpOem866, ru, 950);
    Case("CP866 (acp 1252)", kCpOem866, ru, 1252);
    Case("CP866 lower case (acp 950)", kCpOem866, ru_lower, 950);
    Case("CP866 upper case (acp 1252)", kCpOem866, ru_caps, 1252);
    Case("CP866 single short name", kCpOem866, ru_short, 1252);
    Case("Windows-1251 (acp 1251)", kCpCyrillic, ru, 1251);
    Case("Windows-1251 (acp 950)", kCpCyrillic, ru, 950);
    Case("Windows-1251 lower case (acp 1252)", kCpCyrillic, ru_lower, 1252);
    Case("Windows-1251 upper case (acp 950)", kCpCyrillic, ru_caps, 950);
    Case("Windows-1251 Ukrainian (acp 1252)", kCpCyrillic, uk, 1252);  // (CP866 has no і: Ukrainian DOS used CP1125, not detected)
    Case("Windows-1251 single short name", kCpCyrillic, ru_short, 1252);
    // CJK archives on a Russian system stay CJK
    Case("Big5 (acp 1251)", kCpBig5, tw, 1251);
    Case("GBK (acp 1251)", kCpGbk, cn, 1251);
    Case("Shift-JIS (acp 1251)", kCpShiftJis, jp, 1251);
    Case("EUC-KR (acp 1251)", kCpEucKr, kr, 1251);

    // KOI8-R (old Unix and Linux archives): the letters are where Windows-1251 has other letters of the other case
    Case("KOI8-R (acp 1251)", kCpKoi8r, ru, 1251);
    Case("KOI8-R (acp 1252)", kCpKoi8r, ru, 1252);
    Case("KOI8-R lower case (acp 950)", kCpKoi8r, ru_lower, 950);
    Case("KOI8-R single short name", kCpKoi8r, ru_short, 1251);

    // Turkish (CP857): the letters only Turkish has, also in upper case (İSTANBUL was taken for Shift-JIS: İS is a valid kanji),
    // and a name with only the letters Turkish shares with German
    const std::vector<std::wstring> tr = {L"Belgeler/Yıllık Rapor 2023.docx", L"Belgeler/Toplantı Notları.txt", L"Fotoğraflar/Tatil Şubat.jpg", L"Müşteri Listesi.xlsx"};
    const std::vector<std::wstring> tr_caps = {L"İSTANBUL ŞUBAT/ÖDEME.pdf"};
    const std::vector<std::wstring> tr_short = {L"Ağaç.txt"};
    const std::vector<std::wstring> tr_shared = {L"Müdür Çözüm Özeti.txt", L"Güncel/Ürün.pdf"};
    for (unsigned acp : {1254u, 1252u, 950u, 932u, 1251u}) {
        Case("CP857 Turkish", kCpOem857, tr, acp);
        Case("CP857 upper case", kCpOem857, tr_caps, acp);
        Case("CP857 single short name", kCpOem857, tr_short, acp);
        Case("CP857 only shared letters", kCpOem857, tr_shared, acp);
    }

    // Thai (CP874): was taken for GBK, and for Windows-1251 since Cyrillic was added
    const std::vector<std::wstring> th = {L"เอกสาร/รายงานประจำปี.docx", L"รูปภาพ/วันหยุด.jpg", L"ภาษาไทย.txt"};
    const std::vector<std::wstring> th_mixed = {L"งานนำเสนอ_ครั้งที่1.pptx", L"เพลง/ความรัก.mp3"};
    const std::vector<std::wstring> th_short = {L"ไฟล์.txt"};
    for (unsigned acp : {874u, 1252u, 936u, 950u, 1251u}) {
        Case("CP874 Thai", kCpThai, th, acp);
        Case("CP874 mixed", kCpThai, th_mixed, acp);
        Case("CP874 single short name", kCpThai, th_short, acp);
    }
    // CJK archives on a Thai or Turkish system stay CJK
    for (unsigned acp : {874u, 1254u}) {
        Case("Big5 (Thai/Turkish acp)", kCpBig5, tw, acp);
        Case("GBK (Thai/Turkish acp)", kCpGbk, cn, acp);
        Case("Shift-JIS (Thai/Turkish acp)", kCpShiftJis, jp, acp);
        Case("EUC-KR (Thai/Turkish acp)", kCpEucKr, kr, acp);
    }
    // CJK names mixed with Latin words are still CJK
    const std::vector<std::wstring> jp_mixed = {L"テストABC.txt", L"第1章 Intro.docx", L"Vol.2 日本語版Final.pdf", L"写真Photo/旅行Trip.jpg"};
    const std::vector<std::wstring> tw_mixed = {L"專案Project/報告Report.docx", L"第2版Draft.pdf"};
    Case("Shift-JIS mixed with Latin", kCpShiftJis, jp_mixed, 1252);
    Case("Big5 mixed with Latin", kCpBig5, tw_mixed, 1252);

    // Western names in an OEM code page (a zip from a German or French system) must not be taken for Cyrillic: no decision,
    // so the caller keeps the OEM decoding as before
    for (unsigned cp : {437u, 850u}) {
        std::vector<std::string> raw;
        for (const wchar_t* n : {L"Größe/Übersicht.txt", L"Café crème.doc", L"Müller & Söhne/Bestellung März.pdf", L"Été à Paris.jpg"})
            raw.push_back(Enc(n, cp));
        for (unsigned acp : {1252u, 1251u, 1254u, 874u, 950u}) {
            auto g = DetectNameEncoding(raw, acp);
            std::printf("Western cp%u (acp %u)          -> %u (score %.2f) %s\n", cp, acp, g.codepage, g.score, g.codepage == 0 ? "ok" : "MISMATCH");
            EXPECT(g.codepage == 0);
        }
    }
    // Spanish and Portuguese names in CP850 (ñ ó ç ã): no decision; Año was taken for Big5 (ñ + o is a valid character) and Thai
    {
        std::vector<std::string> raw;
        for (const wchar_t* n : {L"Año nuevo/Canción.mp3", L"Niño.jpg", L"Ação/Informação.pdf", L"Relatório Anual.docx"})
            raw.push_back(Enc(n, 850));
        for (unsigned acp : {1252u, 950u, 874u, 1254u}) {
            auto g = DetectNameEncoding(raw, acp);
            std::printf("Spanish/Portuguese cp850 (acp %u) -> %u (score %.2f) %s\n", acp, g.codepage, g.score, g.codepage == 0 ? "ok" : "MISMATCH");
            EXPECT(g.codepage == 0);
        }
    }
    // German names with only ö ü: detected as CP857 at most, which decodes them the same as CP437 / 850 (the same bytes)
    {
        const std::vector<std::wstring> de = {L"Müller.txt", L"Übung/Lösung.pdf"};
        for (unsigned cp : {437u, 850u}) {
            std::vector<std::string> raw;
            for (auto& n : de) raw.push_back(Enc(n, cp));
            auto g = DetectNameEncoding(raw, 950);
            EXPECT(g.codepage == 0 || g.codepage == kCpOem857);
            for (size_t i = 0; i < de.size(); ++i) EXPECT(DecodeName(raw[i], g.codepage ? g.codepage : cp) == de[i]);
        }
    }
    // Greek (CP737) and Hebrew (CP862) put their letters where CP866 has Cyrillic: on their own systems they keep the OEM decoding
    {
        std::vector<std::string> el, he, ruOnEl;
        for (const wchar_t* n : {L"Έγγραφα/Αναφορά.doc", L"Φωτογραφίες.jpg"}) el.push_back(Enc(n, 737));
        for (const wchar_t* n : {L"מסמכים/דוח שנתי.docx"}) he.push_back(Enc(n, 862));
        for (auto& n : ru) ruOnEl.push_back(Enc(n, kCpOem866));
        EXPECT(DetectNameEncoding(el, 1253).codepage == 0);
        EXPECT(DetectNameEncoding(he, 1255).codepage == 0);
        EXPECT(DetectNameEncoding(ruOnEl, 1253).codepage == kCpOem866);  // a real Russian archive is still found there
    }
    // UTF-8 Cyrillic stays UTF-8
    {
        std::vector<std::string> raw;
        for (auto& n : ru) raw.push_back(Enc(n, CP_UTF8));
        EXPECT(DetectNameEncoding(raw, 1251).codepage == kCpUtf8);
    }
    EXPECT(std::wstring(CodepageName(kCpOem866)) == L"CP866 (DOS Cyrillic)");
    EXPECT(std::wstring(CodepageName(kCpCyrillic)) == L"Windows-1251 (Cyrillic)");
    EXPECT(std::wstring(CodepageName(kCpKoi8r)) == L"KOI8-R (Cyrillic)");
    EXPECT(std::wstring(CodepageName(kCpOem857)) == L"CP857 (DOS Turkish)");
    EXPECT(std::wstring(CodepageName(kCpThai)) == L"Windows-874 (Thai)");
    EXPECT(std::wstring(CodepageName(kCpOem850)) == L"CP850 (DOS Western European)");
    EXPECT(std::wstring(CodepageName(kCpOem437)) == L"CP437 (DOS US)");

    // Big5-UAO: the example of the uao-rs project (Traditional, Simplified and Japanese), characters of the extension, what is broken
    {
        EXPECT(std::wstring(CodepageName(kCpBig5Uao)) == L"Big5-UAO");
        EXPECT(DecodeName("\xa4\x40\xa4\x70\xac\x71\xa4\xa4\xa4\xe5\xb4\xfa\xb8\xd5\x9d\xde\xa4\x40\xa4\x70\xac\x71\xa4\xa4\xa4\xe5\x84\xf2\x86\x49\x9d\xde"
                          "\xa4\xa4\x83\xf6\xc7\x55\xb5\x75\xc6\xea\xc7\xc2\xc7\xb5\xc7\xc4\x9d\xde", kCpBig5Uao) ==
               L"一小段中文測試♥一小段中文测试♥中国の短いテスト♥");
        EXPECT(DecodeName("\x95\x4a\x95\xed.txt", kCpBig5Uao) == L"堃喆.txt");
        EXPECT(DecodeName("\x98\x41", kCpBig5Uao) == L"\x2776");
        for (auto& n : tw) EXPECT(DecodeName(Enc(n, 950), kCpBig5Uao) == n);   // plain Big5 stays the same
        // a lead byte without its trail byte must not swallow what follows (a path separator)
        EXPECT(DecodeName("a\xa4/b\x80\xff\xa4", kCpBig5Uao) == L"a\xFFFD/b\xFFFD\xFFFD\xFFFD");
        // every character that Windows has in CP950 (outside its user-defined area) is the same in UAO
        int same = 0, other = 0;
        for (int l = 0x81; l <= 0xFE; ++l)
            for (int b = 0x40; b <= 0xFE; ++b) {
                const std::string two{static_cast<char>(l), static_cast<char>(b)};
                const std::wstring win = DecodeName(two, 950);
                if (win.size() != 1 || win[0] == L'?' || (win[0] >= 0xE000 && win[0] < 0xF900)) continue;
                ++(DecodeName(two, kCpBig5Uao) == win ? same : other);
            }
        std::printf("Big5-UAO: %d characters as in CP950, %d not\n", same, other);
        EXPECT(same > 13000 && other == 0);
    }

    // UTF-8 bytes (the common case of Info-ZIP without the flag)
    {
        std::vector<std::string> raw;
        for (auto& n : tw) raw.push_back(Enc(n, CP_UTF8));
        auto g = DetectNameEncoding(raw, 950);
        EXPECT(g.codepage == kCpUtf8);
    }
    // pure ASCII: no decision
    {
        auto g = DetectNameEncoding({"readme.txt", "dir/file.bin"}, 950);
        EXPECT(g.codepage == 0);
    }
    // Recover CP437: ASCII and high bytes make the round trip; a character that CP437 does not have counts as Unicode all along
    {
        std::string raw;
        EXPECT(TryRecoverRawBytes(DecodeName(Enc(L"測試.txt", 950), kCpOem437), raw));
        EXPECT(raw == Enc(L"測試.txt", 950));
        EXPECT(!TryRecoverRawBytes(L"測試.txt", raw));
    }

    if (failures == 0) std::puts("test_encoding: all passed");
    return failures ? 1 : 0;
}
