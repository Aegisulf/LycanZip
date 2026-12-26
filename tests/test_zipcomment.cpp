// Unit tests of the ZIP archive comment: parsing the end of the file, encoding and sanitizing the text, the bytes that are written,
// decoding old comments. The file tests (writing into real archives) need 7z.dll and are in the second half.
#include "no_dialogs.h"
#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#ifndef LYCAN_TEST_NO_7Z
#include "lycan/archive_source.h"
#include "lycan/compress.h"
#include "lycan/extract.h"
#include "lycan/repack.h"
#include "lycan/update.h"
#endif
#include "lycan/encoding.h"
#include "lycan/error.h"
#include "lycan/zipcomment.h"

using namespace lycan;
namespace fs = std::filesystem;

static int failures = 0;
#define EXPECT(cond)                                                     \
    do {                                                                 \
        if (!(cond)) {                                                   \
            std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #cond); \
            ++failures;                                                  \
        }                                                                \
    } while (0)

// An End of Central Directory record (22 bytes) with the given comment; disk numbers 0 unless given
static std::vector<uint8_t> Eocd(const std::string& comment, uint16_t disk = 0, uint16_t cdDisk = 0, bool zip64 = false) {
    std::vector<uint8_t> r = {0x50, 0x4B, 0x05, 0x06};
    auto u16 = [&](uint16_t v) { r.push_back(v & 0xFF); r.push_back(v >> 8); };
    auto u32 = [&](uint32_t v) { u16(v & 0xFFFF); u16(v >> 16); };
    u16(disk);
    u16(cdDisk);
    u16(zip64 ? 0xFFFF : 1);
    u16(zip64 ? 0xFFFF : 1);
    u32(zip64 ? 0xFFFFFFFF : 46);
    u32(zip64 ? 0xFFFFFFFF : 54);
    u16(static_cast<uint16_t>(comment.size()));
    r.insert(r.end(), comment.begin(), comment.end());
    return r;
}

static std::vector<uint8_t> Filler(size_t n) {
    std::vector<uint8_t> r(n);
    for (size_t i = 0; i < n; ++i) r[i] = static_cast<uint8_t>('a' + i % 26);
    return r;
}

static void Append(std::vector<uint8_t>& a, const std::vector<uint8_t>& b) { a.insert(a.end(), b.begin(), b.end()); }

static bool ThrowsId(void (*fn)(), const wchar_t* id) {
    try {
        fn();
    } catch (const Error& e) {
        return e.message().id == id;
    }
    return false;
}

static std::string Utf8(const std::wstring& w) { return ToUtf8(w); }

static std::string Enc(const std::wstring& w, unsigned cp) {
    int n = WideCharToMultiByte(cp, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(cp, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}

static void PureTests() {
    // ParseFindsEmptyComment
    {
        auto f = Filler(100);
        Append(f, Eocd(""));
        auto t = ParseZipTail(f.data(), f.size(), f.size());
        EXPECT(t.found);
        EXPECT(t.eocdOffset == 100);
        EXPECT(t.commentLength == 0);
        EXPECT(t.block == ZipCommentBlock::None);
    }
    // ParseReadsComment, also when only the tail of a larger file is given
    {
        auto f = Filler(100);
        Append(f, Eocd("hello"));
        auto t = ParseZipTail(f.data(), f.size(), f.size());
        EXPECT(t.found && t.comment == "hello" && t.commentLength == 5);
        auto t2 = ParseZipTail(f.data() + 50, f.size() - 50, f.size());   // the caller read only the last bytes
        EXPECT(t2.found && t2.eocdOffset == 100 && t2.comment == "hello");
    }
    // ParseDataAfterEnd
    {
        auto f = Filler(100);
        Append(f, Eocd(""));
        Append(f, Filler(10));
        auto t = ParseZipTail(f.data(), f.size(), f.size());
        EXPECT(t.found);
        EXPECT(t.block == ZipCommentBlock::DataAfterEnd);
    }
    // ParseSplit
    {
        auto f = Filler(100);
        Append(f, Eocd("", 1, 0));
        auto t = ParseZipTail(f.data(), f.size(), f.size());
        EXPECT(t.found && t.block == ZipCommentBlock::Split);
        auto g = Filler(100);
        Append(g, Eocd("", 0, 2));
        EXPECT(ParseZipTail(g.data(), g.size(), g.size()).block == ZipCommentBlock::Split);
    }
    // ParseNoRecord
    {
        auto f = Filler(200);
        auto t = ParseZipTail(f.data(), f.size(), f.size());
        EXPECT(!t.found);
        EXPECT(t.block == ZipCommentBlock::NoEndRecord);
        auto t0 = ParseZipTail(nullptr, 0, 0);
        EXPECT(!t0.found && t0.block == ZipCommentBlock::NoEndRecord);
    }
    // ParsePicksLastRecord: a signature inside the data in front (a stored zip inside the zip) is not the end record
    {
        auto f = Filler(40);
        Append(f, Eocd("inner"));     // looks like a record, but its length does not reach the end of the file
        Append(f, Filler(30));
        const size_t real = f.size();
        Append(f, Eocd("outer"));
        auto t = ParseZipTail(f.data(), f.size(), f.size());
        EXPECT(t.found && t.eocdOffset == real && t.comment == "outer" && t.block == ZipCommentBlock::None);
    }
    // A comment whose own bytes contain a signature (written by another tool): the real record is still found
    {
        auto f = Filler(60);
        Append(f, Eocd(std::string("ab") + "PK\x05\x06" + "cd"));
        auto t = ParseZipTail(f.data(), f.size(), f.size());
        EXPECT(t.found && t.eocdOffset == 60 && t.commentLength == 8 && t.block == ZipCommentBlock::None);
    }
    // ParseZip64: Zip64 end record (56) + locator (20) + end record with 0xFFFF fields
    {
        auto f = Filler(100);
        std::vector<uint8_t> z64 = {0x50, 0x4B, 0x06, 0x06};
        z64.resize(56, 0);
        z64[4] = 44;   // size of the rest of the record
        Append(f, z64);
        std::vector<uint8_t> loc = {0x50, 0x4B, 0x06, 0x07};
        loc.resize(20, 0);
        loc[8] = 100;  // offset of the Zip64 record
        loc[16] = 1;   // total number of disks
        Append(f, loc);
        const size_t eocd = f.size();
        Append(f, Eocd("z64", 0, 0, true));
        auto t = ParseZipTail(f.data(), f.size(), f.size());
        EXPECT(t.found && t.eocdOffset == eocd && t.comment == "z64" && t.block == ZipCommentBlock::None);
    }
    // EncodeRoundTrip
    {
        const std::wstring w = L"中文 émoji 🐺";
        EXPECT(EncodeZipComment(w) == Utf8(w));
    }
    // EncodeNewlines: every line break is stored as CR LF
    EXPECT(EncodeZipComment(L"a\nb\r\nc\rd") == "a\r\nb\r\nc\r\nd");
    // SanitizeStripsSignatureAndControls
    {
        const std::wstring w(L"x\x05\x06\0y\tz\x1b[0mPK\x05\x06!", 16);
        const std::string s = EncodeZipComment(w);
        EXPECT(s == "xy\tz[0mPK!");
        EXPECT(s.find("PK\x05\x06") == std::string::npos);
        EXPECT(EncodeZipComment(L"") == "");
    }
    // EncodeLimit
    {
        EXPECT(EncodeZipComment(std::wstring(65535, L'a')).size() == 65535);
        EXPECT(ThrowsId([] { EncodeZipComment(std::wstring(65536, L'a')); }, L"core.zip_comment_too_long"));
        EXPECT(ThrowsId([] { EncodeZipComment(std::wstring(21846, L'中')); }, L"core.zip_comment_too_long"));
        EXPECT(EncodeZipComment(std::wstring(21845, L'中')).size() == 65535);
        // a line break counts two bytes after the conversion
        EXPECT(ThrowsId([] { EncodeZipComment(std::wstring(65534, L'a') + L"\n"); }, L"core.zip_comment_too_long"));
    }
    // SanitizeCountsWithoutLimit: the byte counter of the edit dialog sees the size even over the limit
    {
        EXPECT(SanitizeZipComment(std::wstring(70000, L'a')).size() == 70000);
        EXPECT(SanitizeZipComment(L"a\nb\x01") == "a\r\nb");
        EXPECT(SanitizeZipComment(L"中\r\n文") == EncodeZipComment(L"中\r\n文"));
    }
    // BuildField
    {
        EXPECT((BuildCommentField("ab") == std::vector<uint8_t>{2, 0, 'a', 'b'}));
        EXPECT((BuildCommentField("") == std::vector<uint8_t>{0, 0}));
        EXPECT(BuildCommentField(std::string(300, 'x'))[0] == 300 % 256 && BuildCommentField(std::string(300, 'x'))[1] == 1);
    }
    // DecodeLegacyComment
    {
        const std::wstring w = L"說明文件：請先閱讀";
        const std::string big5 = Enc(w, 950);
        EXPECT(DecodeZipComment(big5, 950) == w);                         // the code page of the names of this archive
        EXPECT(DecodeZipComment(Utf8(w), 950) == w);                      // valid UTF-8 wins
        EXPECT(DecodeZipComment("plain ascii", 0) == L"plain ascii");
        EXPECT(DecodeZipComment("", 950).empty());
        EXPECT(DecodeZipComment(Utf8(L"a\r\nb"), 0) == L"a\r\nb");
    }
}

// ---- files ----------------------------------------------------------------------------------------------

static void WriteBytes(const fs::path& p, const std::string& s) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary | std::ios::trunc).write(s.data(), static_cast<std::streamsize>(s.size()));
}
static std::string ReadBytes(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), {});
}
static uint32_t Crc32(const std::string& s) {
    uint32_t c = 0xFFFFFFFF;
    for (unsigned char b : s) {
        c ^= b;
        for (int k = 0; k < 8; ++k) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1)));
    }
    return ~c;
}
static void Put16(std::string& o, uint32_t v) { o += char(v & 0xFF); o += char((v >> 8) & 0xFF); }
static void Put32(std::string& o, uint32_t v) { Put16(o, v & 0xFFFF); Put16(o, v >> 16); }

// A small valid zip of stored files (ASCII names), with the given archive comment
static std::string MakeZip(const std::vector<std::pair<std::string, std::string>>& items, const std::string& comment = "") {
    std::string out, central;
    for (auto const& [name, data] : items) {
        const uint32_t offset = static_cast<uint32_t>(out.size()), crc = Crc32(data), size = static_cast<uint32_t>(data.size());
        Put32(out, 0x04034b50); Put16(out, 10); Put16(out, 0); Put16(out, 0); Put16(out, 0); Put16(out, 0x21);
        Put32(out, crc); Put32(out, size); Put32(out, size); Put16(out, static_cast<uint32_t>(name.size())); Put16(out, 0);
        out += name + data;
        Put32(central, 0x02014b50); Put16(central, 20); Put16(central, 10); Put16(central, 0); Put16(central, 0); Put16(central, 0);
        Put16(central, 0x21); Put32(central, crc); Put32(central, size); Put32(central, size);
        Put16(central, static_cast<uint32_t>(name.size())); Put16(central, 0); Put16(central, 0); Put16(central, 0); Put16(central, 0);
        Put32(central, 0x20); Put32(central, offset);
        central += name;
    }
    const uint32_t cdOffset = static_cast<uint32_t>(out.size());
    out += central;
    Put32(out, 0x06054b50); Put16(out, 0); Put16(out, 0); Put16(out, static_cast<uint32_t>(items.size())); Put16(out, static_cast<uint32_t>(items.size()));
    Put32(out, static_cast<uint32_t>(central.size())); Put32(out, cdOffset); Put16(out, static_cast<uint32_t>(comment.size()));
    return out + comment;
}

static bool WriteThrowsId(const fs::path& f, const std::wstring& text, const wchar_t* id, const ZipCommentInfo* before = nullptr) {
    try {
        WriteZipComment(f, text, before);
    } catch (const Error& e) {
        if (e.message().id != id) std::fprintf(stderr, "  other error: %s\n", e.what());
        return e.message().id == id;
    }
    return false;
}

static void FileTests(const fs::path& dir) {
    const std::vector<std::pair<std::string, std::string>> items = {{"a.txt", std::string(3000, 'a')}, {"dir/b.bin", "\x01\x02\x03"}};
    const std::string plain = MakeZip(items);
    const size_t body = plain.size() - 2;   // everything in front of the comment length field
    // WriteReadBack: the bytes in front of the length field never change
    {
        const fs::path f = dir / L"rw.zip";
        WriteBytes(f, plain);
        auto info = ReadZipComment(f);
        EXPECT(info.isZip && info.editable() && info.raw.empty() && info.text.empty());
        EXPECT(info.eocdOffset == plain.size() - 22 && info.fileSize == plain.size());
        WriteZipComment(f, L"說明\nline 2");
        auto after = ReadZipComment(f);
        EXPECT(after.text == L"說明\r\nline 2");
        EXPECT(after.raw == ToUtf8(L"說明\r\nline 2"));
        const std::string bytes = ReadBytes(f);
        EXPECT(bytes.compare(0, body, plain, 0, body) == 0);
        EXPECT(bytes.size() == plain.size() + after.raw.size());
    }
    // ShorterThenLonger, then removed
    {
        const fs::path f = dir / L"len.zip";
        WriteBytes(f, plain);
        WriteZipComment(f, std::wstring(1000, L'x'));
        EXPECT(fs::file_size(f) == plain.size() + 1000);
        WriteZipComment(f, L"abc");
        EXPECT(fs::file_size(f) == plain.size() + 3);
        EXPECT(ReadZipComment(f).text == L"abc");
        WriteZipComment(f, L"");
        EXPECT(ReadBytes(f) == plain);
        EXPECT(ReadZipComment(f).raw.empty());
    }
    // An old comment that another tool wrote in Big5 is read with the code page of the names
    {
        const fs::path f = dir / L"old.zip";
        WriteBytes(f, MakeZip(items, Enc(L"請先閱讀說明", 950)));
        EXPECT(ReadZipComment(f, 950).text == L"請先閱讀說明");
    }
    // RefuseDataAfterEnd: nothing is written
    {
        const fs::path f = dir / L"after.zip";
        WriteBytes(f, plain + std::string(16, 'Z'));
        auto info = ReadZipComment(f);
        EXPECT(info.isZip && info.block == ZipCommentBlock::DataAfterEnd && !info.editable());
        EXPECT(WriteThrowsId(f, L"x", L"core.zip_comment_cannot_edit"));
        EXPECT(ReadBytes(f) == plain + std::string(16, 'Z'));
    }
    // RefuseReadOnly
    {
        const fs::path f = dir / L"ro.zip";
        WriteBytes(f, plain);
        SetFileAttributesW(f.c_str(), FILE_ATTRIBUTE_READONLY);
        auto info = ReadZipComment(f);
        EXPECT(info.isZip && info.block == ZipCommentBlock::ReadOnly);
        EXPECT(WriteThrowsId(f, L"x", L"core.zip_comment_cannot_edit"));
        SetFileAttributesW(f.c_str(), FILE_ATTRIBUTE_NORMAL);
        EXPECT(ReadBytes(f) == plain);
    }
    // RefuseSplitByName: the first volume of a byte-split set (its own end record is in the last volume)
    {
        const fs::path f = dir / L"set.zip.001";
        WriteBytes(f, plain);
        EXPECT(ReadZipComment(f).block == ZipCommentBlock::Split);
        const fs::path z = dir / L"span.zip";
        WriteBytes(z, plain);
        WriteBytes(dir / L"span.z01", "x");
        EXPECT(ReadZipComment(z).block == ZipCommentBlock::Split);
    }
    // RefuseNotZip: no end record at all
    {
        const fs::path f = dir / L"not.zip";
        WriteBytes(f, std::string(500, 'q'));
        auto info = ReadZipComment(f);
        EXPECT(!info.isZip && info.block == ZipCommentBlock::NoEndRecord);
        EXPECT(WriteThrowsId(f, L"x", L"core.zip_comment_cannot_edit"));
        auto missing = ReadZipComment(dir / L"does-not-exist.zip");
        EXPECT(!missing.isZip && missing.block == ZipCommentBlock::NotZip);
    }
    // RefuseWhenEndRecordMoved: the file changed after the caller read it
    {
        const fs::path f = dir / L"moved.zip";
        WriteBytes(f, plain);
        auto info = ReadZipComment(f);
        WriteZipComment(f, L"someone else wrote this");
        const std::string now = ReadBytes(f);
        EXPECT(WriteThrowsId(f, L"mine", L"core.zip_comment_changed", &info));
        EXPECT(ReadBytes(f) == now);
        auto fresh = ReadZipComment(f);
        WriteZipComment(f, L"mine", &fresh);   // with what is there now it works
        EXPECT(ReadZipComment(f).text == L"mine");
    }
    // Too long: refused before anything is written
    {
        const fs::path f = dir / L"long.zip";
        WriteBytes(f, plain);
        EXPECT(WriteThrowsId(f, std::wstring(70000, L'x'), L"core.zip_comment_too_long"));
        EXPECT(ReadBytes(f) == plain);
    }
    // UpdatesModifiedTime
    {
        const fs::path f = dir / L"time.zip";
        WriteBytes(f, plain);
        const auto old = fs::last_write_time(f) - std::chrono::hours(1);
        fs::last_write_time(f, old);
        WriteZipComment(f, L"t");
        EXPECT(fs::last_write_time(f) > old);
    }
    // The reasons have messages
    for (auto b : {ZipCommentBlock::NotZip, ZipCommentBlock::NoEndRecord, ZipCommentBlock::DataAfterEnd, ZipCommentBlock::Split, ZipCommentBlock::ReadOnly})
        EXPECT(ZipCommentBlockMessage(b).id.rfind(L"core.zip_comment_reason_", 0) == 0);
}

#ifndef LYCAN_TEST_NO_7Z
// ---- with 7z.dll: what 7-Zip makes, and the archive still tests fine ------------------------------------------

static void SevenZipTests(const fs::path& dir) {
    const fs::path in = dir / L"in";
    WriteBytes(in / L"資料" / L"a.txt", std::string(20000, 'a'));
    WriteBytes(in / L"b.bin", std::string("\x01\x02\x03", 3));
    auto crcs = [](const fs::path& arc) {
        std::vector<uint32_t> r;
        for (auto const& e : ArchiveSource::Open(arc)->Entries()) r.push_back(e.crc);
        return r;
    };
    // WriteReadBack on an archive made by 7-Zip: still tests fine, CRCs unchanged
    {
        const fs::path zip = dir / L"7z-made.zip";
        CreateArchive(zip, {in / L"資料", in / L"b.bin"});
        const auto before = crcs(zip);
        WriteZipComment(zip, L"說明\nline 2");
        auto src = ArchiveSource::Open(zip);
        EXPECT(TestArchive(*src, {}).ok());
        EXPECT(crcs(zip) == before);
        EXPECT(src->Details().zipComment.text == L"說明\r\nline 2");
        EXPECT(src->Details().comment == L"說明\r\nline 2");
    }
    // WriteWhileOpen: the archive is open in this process (the preview reads from it)
    {
        const fs::path zip = dir / L"open.zip";
        CreateArchive(zip, {in / L"資料", in / L"b.bin"});
        auto src = ArchiveSource::Open(zip);
        struct Sink : ByteSink {
            std::string s;
            void Write(const void* d, size_t n) override { s.append(static_cast<const char*>(d), n); }
        };
        Sink first;
        for (const auto& e : src->Entries()) if (!e.isDir && first.s.empty()) src->ReadEntry(e.index, first);   // (the first entry can be the folder)
        WriteZipComment(zip, L"while open");
        Sink second;
        for (const auto& e : src->Entries()) if (!e.isDir) src->ReadEntry(e.index, second);
        EXPECT(!first.s.empty() && !second.s.empty());
        EXPECT(ArchiveSource::Open(zip)->Details().zipComment.text == L"while open");
    }
    // RefuseNotZip: a 7z archive
    {
        const fs::path arc = dir / L"other.7z";
        CompressOptions co;
        co.type = ArchiveType::SevenZip;
        CreateArchive(arc, {in / L"b.bin"}, co);
        EXPECT(!ReadZipComment(arc).isZip);
        EXPECT(!ArchiveSource::Open(arc)->Details().zipComment.isZip);
    }
    // CreateWithComment
    {
        const fs::path zip = dir / L"created.zip";
        CompressOptions co;
        co.zipComment = L"Pack v2\nCC BY 4.0";
        auto rep = CreateArchive(zip, {in / L"資料", in / L"b.bin"}, co);
        EXPECT(rep.warnings.empty());
        EXPECT(ReadZipComment(zip).text == L"Pack v2\r\nCC BY 4.0");
        EXPECT(rep.bytesOut == fs::file_size(zip));
        auto src = ArchiveSource::Open(zip);
        EXPECT(TestArchive(*src, {}).ok());
    }
    // CreateSplitWithComment: the end record is at the end of the last volume
    {
        std::string noise(300 * 1024, '\0');
        uint32_t x = 12345;
        for (auto& c : noise) { x = x * 1103515245u + 12345u; c = static_cast<char>(x >> 24); }
        WriteBytes(dir / L"noise" / L"n.bin", noise);
        const fs::path zip = dir / L"split.zip";
        CompressOptions co;
        co.volumeSize = 64 * 1024;
        co.zipComment = L"split comment";
        auto rep = CreateArchive(zip, {dir / L"noise" / L"n.bin"}, co);
        EXPECT(rep.outputs.size() > 1);
        EXPECT(rep.warnings.empty());
        EXPECT(ReadZipComment(rep.outputs.back()).raw == "split comment" && !ReadZipComment(rep.outputs.back()).editable());
        auto src = ArchiveSource::Open(rep.outputs.front());
        EXPECT(TestArchive(*src, {}).ok());
    }
    // CreateSevenZipIgnores
    {
        CompressOptions co;
        co.type = ArchiveType::SevenZip;
        co.zipComment = L"not for 7z";
        auto rep = CreateArchive(dir / L"ignored.7z", {in / L"b.bin"}, co);
        EXPECT(rep.warnings.empty() && fs::exists(dir / L"ignored.7z"));
    }
    // CommentTooLongFailsCreate: nothing is left behind
    {
        CompressOptions co;
        co.zipComment = std::wstring(70000, L'x');
        bool threw = false;
        try {
            CreateArchive(dir / L"toolong.zip", {in / L"b.bin"}, co);
        } catch (const Error& e) {
            threw = e.message().id == L"core.zip_comment_too_long";
        }
        EXPECT(threw);
        EXPECT(!fs::exists(dir / L"toolong.zip") && !fs::exists(dir / L"toolong.zip.lycantmp"));
    }
    // RepackKeepsComment: in place with junk removal (7-Zip's update), to a new zip (unpack and pack again), to 7z (no comment)
    {
        WriteBytes(in / L"junk" / L"Thumbs.db", "junk");
        WriteBytes(in / L"junk" / L"keep.txt", "keep");
        const fs::path zip = dir / L"repack.zip";
        CompressOptions co;
        co.zipComment = L"keep me 說明";
        CreateArchive(zip, {in / L"junk", in / L"b.bin"}, co);
        RepackOptions ro;
        ro.inPlace = true;
        ro.stripJunk = true;
        ro.compress.type = ArchiveType::Zip;
        auto r1 = RepackArchive(zip, {}, ro);
        EXPECT(r1.junkRemoved == 1);
        EXPECT(ReadZipComment(zip).text == L"keep me 說明");
        RepackOptions ro2;
        ro2.compress.type = ArchiveType::Zip;
        ro2.compress.profile = Profile::Smallest;
        RepackArchive(zip, dir / L"repacked.zip", ro2);
        EXPECT(ReadZipComment(dir / L"repacked.zip").text == L"keep me 說明");
        RepackOptions ro3;
        ro3.compress.type = ArchiveType::SevenZip;
        RepackArchive(zip, dir / L"repacked.7z", ro3);
        EXPECT(fs::exists(dir / L"repacked.7z"));
    }
    // UpdateKeepsComment: deleting an item with 7-Zip's update keeps the comment, also an old (Big5) one byte for byte
    {
        const fs::path zip = dir / L"update.zip";
        CreateArchive(zip, {in / L"資料", in / L"b.bin"});
        std::string bytes = ReadBytes(zip);
        const std::string big5 = Enc(L"舊的註解", 950);
        bytes.resize(bytes.size() - 2);
        bytes += static_cast<char>(big5.size());
        bytes += '\0';
        WriteBytes(zip, bytes + big5);
        EXPECT(ReadZipComment(zip).raw == big5);
        UpdateArchive(zip, {UpdateOp::Delete(L"b.bin")}, {});
        EXPECT(ReadZipComment(zip).raw == big5);
    }
}
#endif

int main() {
    PureTests();
    const fs::path dir = fs::temp_directory_path() / (L"lycan_zipcomment_test_" + std::to_wstring(GetCurrentProcessId()));
    fs::remove_all(dir);
    fs::create_directories(dir);
    FileTests(dir);
#ifndef LYCAN_TEST_NO_7Z
    SevenZipTests(dir);
#endif
    fs::remove_all(dir);
    if (failures == 0) std::puts("test_zipcomment: all passed");
    return failures ? 1 : 0;
}
