#pragma once
// The comment of a ZIP archive as a whole: the text at the very end of the file, after the End of Central Directory record
// (DESIGN.md "ZIP 壓縮檔註解"). It is changed in place, by rewriting the 2-byte length field of that record and what follows it,
// so a comment of any archive size is changed at once. 7-Zip cannot set it (its update interface has no such property).
// The first part is pure functions (unit-testable without a file); the second reads and writes a file.
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "lycan/message.h"

namespace lycan {

constexpr size_t kZipCommentMax = 65535;  // bytes, after the conversion to UTF-8 (the length field has 16 bits)

// Why the comment of a file cannot be changed (None = it can)
enum class ZipCommentBlock { None, NotZip, NoEndRecord, DataAfterEnd, Split, ReadOnly };

struct ZipTail {
    bool found = false;           // an End of Central Directory record was found
    uint64_t eocdOffset = 0;      // absolute offset of its signature "PK\5\6"
    uint16_t commentLength = 0;   // as stored in the record
    uint16_t diskNumber = 0, cdDisk = 0;
    std::string comment;          // the stored bytes (as many as the file has, when the record is not the last thing in it)
    ZipCommentBlock block = ZipCommentBlock::NoEndRecord;
};

// tail = the last n bytes of the file (the caller reads min(fileSize, 22 + 65535)); fileSize = the size of the whole file.
// The record whose comment ends exactly at the end of the file wins; when there is none, the last signature is reported with
// block DataAfterEnd. A record of a disk other than the first (a multi-disk archive) has block Split.
ZipTail ParseZipTail(const uint8_t* tail, size_t n, uint64_t fileSize);

// The text as it would be stored (see EncodeZipComment), with no limit on the size: for showing how many bytes a text takes.
std::string SanitizeZipComment(std::wstring_view text);

// The text as it is stored: UTF-8, line breaks as CR LF, NUL and the other control characters except tab removed (so the comment can
// never contain the signature of an end record). Throws Error(core.zip_comment_too_long) when longer than kZipCommentMax bytes.
std::string EncodeZipComment(std::wstring_view text);

// The bytes that are written at eocdOffset + 20: the length (16 bits, little-endian), then the comment.
std::vector<uint8_t> BuildCommentField(const std::string& utf8);

// A stored comment as text: UTF-8 when it is valid UTF-8; otherwise the code page of the names of the archive (nameCodepage, 0 = not
// known), else the code page found by DetectNameEncoding, else the OEM code page (what 7-Zip does).
std::wstring DecodeZipComment(const std::string& bytes, unsigned nameCodepage);

// ---- the file ----------------------------------------------------------------------------------------------

struct ZipCommentInfo {
    bool isZip = false;                             // a ZIP end record was found (editable or not)
    ZipCommentBlock block = ZipCommentBlock::NotZip;
    std::string raw;                                // the stored bytes
    std::wstring text;                              // DecodeZipComment(raw, nameCodepage)
    uint64_t eocdOffset = 0, fileSize = 0;          // where the record was when it was read (WriteZipComment checks them)
    bool editable() const { return isZip && block == ZipCommentBlock::None; }
};

// Reads the comment of a file; never throws (a file that cannot be read is NotZip). nameCodepage: the code page of the names of
// the archive, for an old comment that is not UTF-8 (0 = not known).
ZipCommentInfo ReadZipComment(const std::filesystem::path& file, unsigned nameCodepage = 0);

// Sets the comment (empty text removes it), in place: only the length field and the comment are written, then the file is cut
// after them. readBefore: what the caller read and showed (nullptr = no check); when the file has changed since, nothing is written.
// The handles of this process on the file are closed meanwhile (FileHold), so an archive open in the program can be changed.
// Throws Error: core.zip_comment_too_long, core.zip_comment_cannot_edit ({0} = the reason), core.zip_comment_changed,
// core.zip_comment_write_failed ({0} = the file).
// ownLastVolume: the file is the last volume of a set this program has just made (the end record is there); volumes are refused otherwise.
void WriteZipComment(const std::filesystem::path& file, std::wstring_view text, const ZipCommentInfo* readBefore = nullptr,
                     bool ownLastVolume = false);

// The reason as a message (core.zip_comment_reason_*); an empty message for None.
Message ZipCommentBlockMessage(ZipCommentBlock block);

}  // namespace lycan
