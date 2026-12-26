#include "lycan/zipcomment.h"

#include <windows.h>

#include <cwctype>

#include "lycan/archive_source.h"
#include "lycan/encoding.h"
#include "lycan/error.h"
#include "lycan/security.h"

namespace lycan {
namespace {

constexpr size_t kEocdSize = 22;

uint16_t U16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }

bool IsSignature(const uint8_t* p) { return p[0] == 0x50 && p[1] == 0x4B && p[2] == 0x05 && p[3] == 0x06; }

// Strict UTF-8 (no overlong forms, no surrogates, at most U+10FFFF); pure ASCII is valid UTF-8 too
bool IsValidUtf8(const std::string& s) {
    size_t i = 0;
    while (i < s.size()) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (c < 0x80) { ++i; continue; }
        int len;
        unsigned cp;
        if (c >= 0xC2 && c <= 0xDF) { len = 2; cp = c & 0x1F; }
        else if (c >= 0xE0 && c <= 0xEF) { len = 3; cp = c & 0x0F; }
        else if (c >= 0xF0 && c <= 0xF4) { len = 4; cp = c & 0x07; }
        else return false;
        if (i + len > s.size()) return false;
        for (int k = 1; k < len; ++k) {
            const unsigned char t = static_cast<unsigned char>(s[i + k]);
            if ((t & 0xC0) != 0x80) return false;
            cp = (cp << 6) | (t & 0x3F);
        }
        if ((len == 3 && (cp < 0x800 || (cp >= 0xD800 && cp <= 0xDFFF))) || (len == 4 && (cp < 0x10000 || cp > 0x10FFFF)))
            return false;
        i += len;
    }
    return true;
}

}  // namespace

ZipTail ParseZipTail(const uint8_t* tail, size_t n, uint64_t fileSize) {
    ZipTail t;
    if (!tail || n < kEocdSize || fileSize < n) return t;
    const uint64_t base = fileSize - n;   // absolute offset of tail[0]
    size_t lastSig = SIZE_MAX;
    for (size_t i = n - kEocdSize + 1; i-- > 0;) {
        if (!IsSignature(tail + i)) continue;
        if (lastSig == SIZE_MAX) lastSig = i;
        const uint16_t len = U16(tail + i + 20);
        if (base + i + kEocdSize + len != fileSize) continue;
        t.found = true;
        t.eocdOffset = base + i;
        t.commentLength = len;
        t.diskNumber = U16(tail + i + 4);
        t.cdDisk = U16(tail + i + 6);
        t.comment.assign(reinterpret_cast<const char*>(tail + i + kEocdSize), len);
        t.block = (t.diskNumber || t.cdDisk) ? ZipCommentBlock::Split : ZipCommentBlock::None;
        return t;
    }
    if (lastSig == SIZE_MAX) return t;
    // A record, but something follows its comment (an appended signature, a second archive, garbage): changing the comment there
    // would cut that off, so it is reported and not edited.
    const size_t i = lastSig;
    t.found = true;
    t.eocdOffset = base + i;
    t.commentLength = U16(tail + i + 20);
    t.diskNumber = U16(tail + i + 4);
    t.cdDisk = U16(tail + i + 6);
    const size_t avail = n - i - kEocdSize;
    t.comment.assign(reinterpret_cast<const char*>(tail + i + kEocdSize), std::min<size_t>(avail, t.commentLength));
    t.block = ZipCommentBlock::DataAfterEnd;
    return t;
}

std::string SanitizeZipComment(std::wstring_view text) {
    std::wstring clean;
    clean.reserve(text.size() + 16);
    for (size_t i = 0; i < text.size(); ++i) {
        const wchar_t c = text[i];
        if (c == L'\r' || c == L'\n') {
            clean += L"\r\n";
            if (c == L'\r' && i + 1 < text.size() && text[i + 1] == L'\n') ++i;
        } else if (c == L'\t' || (c >= 0x20 && c != 0x7F)) {
            clean += c;
        }
    }
    return ToUtf8(clean);
}

std::string EncodeZipComment(std::wstring_view text) {
    std::string utf8 = SanitizeZipComment(text);
    if (utf8.size() > kZipCommentMax)
        throw Error(static_cast<long>(0x80070057L) /* E_INVALIDARG */,
                    Message::Make(L"core.zip_comment_too_long", utf8.size(), kZipCommentMax));
    return utf8;
}

std::vector<uint8_t> BuildCommentField(const std::string& utf8) {
    const size_t len = std::min(utf8.size(), kZipCommentMax);
    std::vector<uint8_t> r;
    r.reserve(2 + len);
    r.push_back(static_cast<uint8_t>(len & 0xFF));
    r.push_back(static_cast<uint8_t>(len >> 8));
    r.insert(r.end(), utf8.begin(), utf8.begin() + static_cast<std::ptrdiff_t>(len));
    return r;
}

std::wstring DecodeZipComment(const std::string& bytes, unsigned nameCodepage) {
    if (bytes.empty()) return {};
    if (IsValidUtf8(bytes)) return WideFromUtf8(bytes);
    unsigned cp = nameCodepage == kCpUtf8 ? 0 : nameCodepage;   // names in UTF-8 say nothing about a comment that is not
    if (!cp) cp = DetectNameEncoding({bytes}, GetACP()).codepage;
    if (!cp || cp == kCpUtf8) cp = GetOEMCP();
    return DecodeName(bytes, cp);
}

}  // namespace lycan

namespace lycan {
namespace {

// Reads the last min(size, 22 + 65535) bytes of an open file and parses them
bool ReadTail(HANDLE h, ZipTail& t, uint64_t& size) {
    LARGE_INTEGER li{};
    if (!GetFileSizeEx(h, &li) || li.QuadPart < 0) return false;
    size = static_cast<uint64_t>(li.QuadPart);
    const size_t n = static_cast<size_t>(std::min<uint64_t>(size, kEocdSize + kZipCommentMax));
    std::vector<uint8_t> buf(n);
    LARGE_INTEGER at{};
    at.QuadPart = static_cast<long long>(size - n);
    if (!SetFilePointerEx(h, at, nullptr, FILE_BEGIN)) return false;
    size_t got = 0;
    while (got < n) {
        DWORD r = 0;
        if (!ReadFile(h, buf.data() + got, static_cast<DWORD>(n - got), &r, nullptr) || r == 0) return false;
        got += r;
    }
    t = ParseZipTail(buf.data(), n, size);
    return true;
}

std::wstring Lower(std::wstring s) {
    for (auto& c : s) c = static_cast<wchar_t>(towlower(c));
    return s;
}

// A volume of a set by its name: a byte-split set (name.zip.001, .002 ...) or a spanned zip (name.z01 ... name.zip)
bool IsVolumeByName(const std::filesystem::path& file) {
    const std::wstring ext = Lower(file.extension().wstring());
    auto digits = [](const std::wstring& e, size_t from) {
        if (e.size() <= from) return false;
        for (size_t i = from; i < e.size(); ++i)
            if (!iswdigit(e[i])) return false;
        return true;
    };
    if (ext.size() == 4 && digits(ext, 1)) return true;                     // .001
    if (ext.size() >= 4 && ext.compare(0, 2, L".z") == 0 && digits(ext, 2)) return true;   // .z01
    if (ext == L".zip") {
        std::filesystem::path z01 = file;
        z01.replace_extension(L".z01");
        std::error_code ec;
        if (std::filesystem::exists(ToLongPath(z01), ec)) return true;
    }
    return false;
}

const wchar_t* ReasonId(ZipCommentBlock b) {
    switch (b) {
        case ZipCommentBlock::NotZip: return L"core.zip_comment_reason_not_zip";
        case ZipCommentBlock::NoEndRecord: return L"core.zip_comment_reason_no_end_record";
        case ZipCommentBlock::DataAfterEnd: return L"core.zip_comment_reason_data_after_end";
        case ZipCommentBlock::Split: return L"core.zip_comment_reason_split";
        case ZipCommentBlock::ReadOnly: return L"core.zip_comment_reason_read_only";
        default: return nullptr;
    }
}

}  // namespace

Message ZipCommentBlockMessage(ZipCommentBlock block) {
    const wchar_t* id = ReasonId(block);
    return id ? Message::Make(id) : Message();
}

ZipCommentInfo ReadZipComment(const std::filesystem::path& file, unsigned nameCodepage) {
    ZipCommentInfo r;
    HANDLE h = CreateFileW(ToLongPath(file).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return r;
    ZipTail t;
    uint64_t size = 0;
    const bool ok = ReadTail(h, t, size);
    CloseHandle(h);
    if (!ok) return r;
    r.fileSize = size;
    r.block = t.block;
    if (!t.found) return r;
    r.isZip = true;
    r.eocdOffset = t.eocdOffset;
    r.raw = std::move(t.comment);
    r.text = DecodeZipComment(r.raw, nameCodepage);
    if (r.block == ZipCommentBlock::None && IsVolumeByName(file)) r.block = ZipCommentBlock::Split;
    if (r.block == ZipCommentBlock::None) {
        const DWORD attr = GetFileAttributesW(ToLongPath(file).c_str());
        if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_READONLY)) r.block = ZipCommentBlock::ReadOnly;
    }
    return r;
}

void WriteZipComment(const std::filesystem::path& file, std::wstring_view text, const ZipCommentInfo* readBefore, bool ownLastVolume) {
    const std::vector<uint8_t> field = BuildCommentField(EncodeZipComment(text));   // a too-long text fails before anything else
    ZipCommentInfo now = ReadZipComment(file);
    if (ownLastVolume && now.isZip && now.block == ZipCommentBlock::Split) now.block = ZipCommentBlock::None;   // (a spanned zip still fails below)
    if (!now.editable())
        throw Error(E_FAIL, Message::Make(L"core.zip_comment_cannot_edit",
                                          ZipCommentBlockMessage(now.isZip ? now.block : ZipCommentBlock::NotZip)));
    auto same = [](const ZipCommentInfo& a, const ZipCommentInfo& b) {
        return a.eocdOffset == b.eocdOffset && a.fileSize == b.fileSize && a.raw == b.raw;
    };
    if (readBefore && !same(*readBefore, now)) throw Error(E_FAIL, Message::Make(L"core.zip_comment_changed"));

    FileHold hold(file);   // the archive may be open in this program (list, preview): its handles let go meanwhile
    HANDLE h = CreateFileW(ToLongPath(file).c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        throw Error(HRESULT_FROM_WIN32(GetLastError()), Message::Make(L"core.zip_comment_write_failed", file.wstring()));
    auto fail = [&] {
        const DWORD err = GetLastError();
        CloseHandle(h);
        throw Error(HRESULT_FROM_WIN32(err), Message::Make(L"core.zip_comment_write_failed", file.wstring()));
    };
    // Again, from the handle that writes: nothing may have changed between the check above and now
    ZipTail t;
    uint64_t size = 0;
    if (!ReadTail(h, t, size)) fail();
    if (!t.found || t.block != ZipCommentBlock::None || t.eocdOffset != now.eocdOffset || size != now.fileSize || t.comment != now.raw) {
        CloseHandle(h);
        throw Error(E_FAIL, Message::Make(L"core.zip_comment_changed"));
    }
    // One write of the length and the text, then the cut: when it stops half way the archive itself still opens
    LARGE_INTEGER at{};
    at.QuadPart = static_cast<long long>(t.eocdOffset + 20);
    if (!SetFilePointerEx(h, at, nullptr, FILE_BEGIN)) fail();
    DWORD put = 0;
    if (!WriteFile(h, field.data(), static_cast<DWORD>(field.size()), &put, nullptr) || put != field.size()) fail();
    if (!SetEndOfFile(h)) fail();
    if (!FlushFileBuffers(h)) fail();
    CloseHandle(h);
}

}  // namespace lycan
