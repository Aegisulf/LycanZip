// The spreads of the reading mode: the same groups forwards and backwards, every page shown once
#include "no_dialogs.h"

#include <cstdio>
#include <random>
#include <string>

#include "lycan/spreads.h"

using namespace lycan;

static int failures = 0;
#define EXPECT(cond)                                                     \
    do {                                                                 \
        if (!(cond)) {                                                   \
            std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #cond); \
            ++failures;                                                  \
        }                                                                \
    } while (0)

static std::vector<PageShape> Pages(const std::string& s) {   // '.' upright, 'W' wide, '?' unknown
    std::vector<PageShape> p;
    for (char c : s) p.push_back(c == 'W' ? PageShape::Alone : c == '?' ? PageShape::Unknown : PageShape::Upright);
    return p;
}

// "1 2-3 4": the groups with page numbers from 1
static std::string Forward(const std::vector<PageShape>& p, const std::set<size_t>& starts = {}) {
    std::string out;
    for (size_t i = 0; i < p.size();) {
        const Spread s = SpreadAt(p, starts, i);
        out += (out.empty() ? "" : " ") + std::to_string(s.first + 1) + (s.count == 2 ? "-" + std::to_string(s.first + 2) : "");
        i = s.first + s.count;
    }
    return out;
}
static std::string Backward(const std::vector<PageShape>& p, const std::set<size_t>& starts = {}) {
    std::string out;
    for (size_t end = p.size(); end > 0;) {
        const Spread s = SpreadAt(p, starts, end - 1);
        out = std::to_string(s.first + 1) + (s.count == 2 ? "-" + std::to_string(s.first + 2) : "") + (out.empty() ? "" : " ") + out;
        end = s.first;
    }
    return out;
}

int main() {
    EXPECT(PageShapeOf(1200, 1700) == PageShape::Upright);
    EXPECT(PageShapeOf(1010, 1000) == PageShape::Upright);   // nearly square: one page
    EXPECT(PageShapeOf(1200, 1000) == PageShape::Upright);
    EXPECT(PageShapeOf(1201, 1000) == PageShape::Alone);
    EXPECT(PageShapeOf(4000000000u, 1) == PageShape::Alone);

    EXPECT(Forward(Pages(".......")) == "1 2-3 4-5 6-7");
    EXPECT(Forward(Pages("???????")) == "1 2-3 4-5 6-7");
    EXPECT(Forward(Pages("...W...")) == "1 2-3 4 5-6 7");
    EXPECT(Forward(Pages("..W....")) == "1 2 3 4-5 6-7");
    EXPECT(Forward(Pages(".....WW...")) == "1 2-3 4-5 6 7 8-9 10");
    EXPECT(Forward(Pages("W")) == "1");

    // going back shows the same groups (a page before a wide one used to be left out), for random books and shifts too
    std::mt19937 rng(7);
    for (int round = 0; round < 2000; ++round) {
        std::vector<PageShape> p(1 + rng() % 14);
        for (auto& s : p) s = static_cast<PageShape>(rng() % 3);
        std::set<size_t> starts;
        for (int k = rng() % 4; k > 0; --k) ShiftSpread(p, starts, rng() % p.size());
        EXPECT(Forward(p, starts) == Backward(p, starts));
        for (size_t i = 0; i < p.size(); ++i) {   // each page is in the group it asks for
            const Spread s = SpreadAt(p, starts, i);
            EXPECT(i >= s.first && i < s.first + s.count);
            EXPECT(s.count == 1 || (p[s.first] != PageShape::Alone && p[s.first + 1] != PageShape::Alone));
        }
    }

    // shift by one page
    const auto book = Pages(".......");
    std::set<size_t> starts;
    ShiftSpread(book, starts, 1);
    EXPECT(Forward(book, starts) == "1 2 3-4 5-6 7");
    ShiftSpread(book, starts, 1);   // again: undone
    EXPECT(Forward(book, starts) == "1 2-3 4-5 6-7");
    const auto even = Pages("......");   // 1 2-3 4-5 6: the last page joins the one before it
    ShiftSpread(even, starts, 5);
    EXPECT(SpreadAt(even, starts, 5).first == 4 && SpreadAt(even, starts, 5).count == 2);
    starts.clear();
    ShiftSpread(Pages("..W.."), starts, 2);   // a wide page stays alone
    EXPECT(starts.empty());
    ShiftSpread({}, starts, 0);
    EXPECT(starts.empty());

    if (failures) return 1;
    std::puts("test_spreads OK");
    return 0;
}
