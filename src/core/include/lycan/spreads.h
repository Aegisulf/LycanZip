#pragma once
// Which pages of a book are shown together (the reading mode of the picture preview): the cover alone, a two-page picture alone,
// the others in pairs. Paging in both directions, the thumbnail strip and the End key all ask here, so they always agree.
#include <cstddef>
#include <cstdint>
#include <set>
#include <vector>

namespace lycan {

// Unknown = the size has not been read yet (taken for an upright page). Alone = a two-page picture, or a page that cannot be shown.
enum class PageShape : uint8_t { Unknown, Upright, Alone };

// A scan of one page can be a little wider than high: only a clearly wide picture is a two-page picture
inline PageShape PageShapeOf(uint32_t w, uint32_t h) {
    return static_cast<uint64_t>(w) * 5 > static_cast<uint64_t>(h) * 6 ? PageShape::Alone : PageShape::Upright;
}

struct Spread {
    size_t first = 0;
    size_t count = 1;
};

// The pages shown together with page `pos`. `starts`: pages that begin a new spread whatever comes before ("shift by one page").
inline Spread SpreadAt(const std::vector<PageShape>& pages, const std::set<size_t>& starts, size_t pos) {
    for (size_t i = 0; i < pages.size();) {
        const bool two = i > 0 && i + 1 < pages.size() && pages[i] != PageShape::Alone && pages[i + 1] != PageShape::Alone && !starts.count(i + 1);
        const size_t count = two ? 2 : 1;
        if (pos < i + count) return {i, count};
        i += count;
    }
    return {pos, 1};
}

// "Shift by one page" at page `pos`: two pages are taken apart (the next spread starts one page later); a single page goes back
// together with the page it was taken from, otherwise with the page before it.
inline void ShiftSpread(const std::vector<PageShape>& pages, std::set<size_t>& starts, size_t pos) {
    const Spread s = SpreadAt(pages, starts, pos);
    if (s.count == 2) {
        starts.insert(s.first + 1);
        return;
    }
    if (starts.erase(s.first + 1) && SpreadAt(pages, starts, s.first).count == 2) return;
    if (s.first < 2 || s.first >= pages.size() || pages[s.first] == PageShape::Alone || pages[s.first - 1] == PageShape::Alone) return;
    starts.erase(s.first);
    if (SpreadAt(pages, starts, s.first).first == s.first) starts.insert(s.first - 1);
}

}  // namespace lycan
