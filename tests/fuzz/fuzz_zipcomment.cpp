// libFuzzer target: parsing the end of a ZIP file and decoding its comment, on arbitrary bytes.
#include <cstdint>
#include <string>

#include "lycan/encoding.h"
#include "lycan/zipcomment.h"

using namespace lycan;

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    // the input is the tail; the first byte (when there is one) says how much of a larger file is in front of it
    const uint64_t before = size ? (data[0] & 0x0F) * 1000ull : 0;
    ZipTail t = ParseZipTail(data, size, size + before);
    ZipTail t2 = ParseZipTail(data, size, size);
    for (unsigned cp : {0u, kCpBig5, kCpUtf8}) {
        (void)DecodeZipComment(t.comment, cp);
        (void)DecodeZipComment(t2.comment, cp);
    }
    if (t2.found && t2.block == ZipCommentBlock::None)
        (void)BuildCommentField(t2.comment);
    return 0;
}
