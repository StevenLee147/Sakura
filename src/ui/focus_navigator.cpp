// focus_navigator.cpp — Zero-SDL 2D spatial focus solver, viewport-safe tooltip placement, and UTF-8 fuzzy command matcher

#include "ui/focus_navigator.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string_view>
#include <vector>

namespace sakura::ui
{

namespace
{

float SanitizeCoord(float value, float fallback = 0.0f) noexcept
{
    return std::isfinite(value) ? value : fallback;
}

float SanitizeNonNegative(float value, float fallback = 0.0f) noexcept
{
    return (std::isfinite(value) && value >= 0.0f) ? value : fallback;
}

FocusPoint ComputeNodeCenter(const LayoutRect& bounds) noexcept
{
    const float x = SanitizeCoord(bounds.x, 0.0f);
    const float y = SanitizeCoord(bounds.y, 0.0f);
    const float w = SanitizeNonNegative(bounds.width, 0.0f);
    const float h = SanitizeNonNegative(bounds.height, 0.0f);
    return FocusPoint{ x + w * 0.5f, y + h * 0.5f };
}

constexpr bool IsNodeFocusable(const FocusableNode& node) noexcept
{
    return node.enabled && node.id >= 0;
}

std::vector<std::size_t> BuildSortedEnabledIndices(std::span<const FocusableNode> nodes)
{
    std::vector<std::size_t> indices;
    indices.reserve(nodes.size());
    for (std::size_t i = 0U; i < nodes.size(); ++i)
    {
        if (IsNodeFocusable(nodes[i]))
        {
            indices.push_back(i);
        }
    }

    std::sort(indices.begin(), indices.end(), [nodes](std::size_t ia, std::size_t ib) noexcept {
        const FocusableNode& a = nodes[ia];
        const FocusableNode& b = nodes[ib];
        if (a.groupOrder != b.groupOrder)
        {
            return a.groupOrder < b.groupOrder;
        }

        const float ay = SanitizeCoord(a.bounds.y, 0.0f);
        const float by = SanitizeCoord(b.bounds.y, 0.0f);
        if (ay != by)
        {
            return ay < by;
        }

        const float ax = SanitizeCoord(a.bounds.x, 0.0f);
        const float bx = SanitizeCoord(b.bounds.x, 0.0f);
        if (ax != bx)
        {
            return ax < bx;
        }

        return ia < ib;
    });

    return indices;
}

constexpr char32_t FoldAsciiLowerCp(char32_t cp) noexcept
{
    if (cp >= U'A' && cp <= U'Z')
    {
        return cp + (U'a' - U'A');
    }
    return cp;
}

constexpr bool IsWhitespaceCp(char32_t cp) noexcept
{
    return cp == U' ' || cp == U'\t' || cp == U'\n' ||
           cp == U'\r' || cp == U'\v' || cp == U'\f' ||
           cp == U'\u3000';
}

constexpr bool IsWordSeparatorCp(char32_t cp) noexcept
{
    if (IsWhitespaceCp(cp))
    {
        return true;
    }
    switch (cp)
    {
    case U'-':
    case U'_':
    case U'/':
    case U'\\':
    case U'.':
    case U',':
    case U';':
    case U':':
    case U'|':
    case U'+':
    case U'(':
    case U')':
    case U'[':
    case U']':
    case U'{':
    case U'}':
    case U'<':
    case U'>':
    case U'\u00B7':
    case U'\u30FB':
    case U'\u2013':
    case U'\u2014':
    case U'\u3001':
    case U'\uFF0C':
    case U'\uFF1A':
    case U'\uFF08':
    case U'\uFF09':
    case U'\u3010':
    case U'\u3011':
        return true;
    default:
        return false;
    }
}

char32_t DecodeNextUtf8Codepoint(std::string_view bytes, std::size_t& index) noexcept
{
    if (index >= bytes.size())
    {
        return 0;
    }

    const unsigned char b0 = static_cast<unsigned char>(bytes[index]);
    if (b0 < 0x80U)
    {
        ++index;
        return static_cast<char32_t>(b0);
    }

    if (b0 >= 0xC2U && b0 <= 0xDFU)
    {
        if (index + 1U < bytes.size())
        {
            const unsigned char b1 = static_cast<unsigned char>(bytes[index + 1U]);
            if ((b1 & 0xC0U) == 0x80U)
            {
                index += 2U;
                return (static_cast<char32_t>(b0 & 0x1FU) << 6U) |
                       static_cast<char32_t>(b1 & 0x3FU);
            }
        }
        ++index;
        return 0xFFFDU;
    }

    if (b0 >= 0xE0U && b0 <= 0xEFU)
    {
        if (index + 2U < bytes.size())
        {
            const unsigned char b1 = static_cast<unsigned char>(bytes[index + 1U]);
            const unsigned char b2 = static_cast<unsigned char>(bytes[index + 2U]);
            const bool validB1 =
                (b0 == 0xE0U) ? (b1 >= 0xA0U && b1 <= 0xBFU) :
                (b0 == 0xEDU) ? (b1 >= 0x80U && b1 <= 0x9FU) :
                                ((b1 & 0xC0U) == 0x80U);
            if (validB1 && (b2 & 0xC0U) == 0x80U)
            {
                index += 3U;
                return (static_cast<char32_t>(b0 & 0x0FU) << 12U) |
                       (static_cast<char32_t>(b1 & 0x3FU) << 6U) |
                       static_cast<char32_t>(b2 & 0x3FU);
            }
        }
        ++index;
        return 0xFFFDU;
    }

    if (b0 >= 0xF0U && b0 <= 0xF4U)
    {
        if (index + 3U < bytes.size())
        {
            const unsigned char b1 = static_cast<unsigned char>(bytes[index + 1U]);
            const unsigned char b2 = static_cast<unsigned char>(bytes[index + 2U]);
            const unsigned char b3 = static_cast<unsigned char>(bytes[index + 3U]);
            const bool validB1 =
                (b0 == 0xF0U) ? (b1 >= 0x90U && b1 <= 0xBFU) :
                (b0 == 0xF4U) ? (b1 >= 0x80U && b1 <= 0x8FU) :
                                ((b1 & 0xC0U) == 0x80U);
            if (validB1 && (b2 & 0xC0U) == 0x80U && (b3 & 0xC0U) == 0x80U)
            {
                index += 4U;
                return (static_cast<char32_t>(b0 & 0x07U) << 18U) |
                       (static_cast<char32_t>(b1 & 0x3FU) << 12U) |
                       (static_cast<char32_t>(b2 & 0x3FU) << 6U) |
                       static_cast<char32_t>(b3 & 0x3FU);
            }
        }
        ++index;
        return 0xFFFDU;
    }

    ++index;
    return 0xFFFDU;
}

std::vector<char32_t> DecodeFoldedCodepoints(std::string_view utf8)
{
    std::vector<char32_t> out;
    out.reserve(utf8.size());
    std::size_t idx = 0U;
    while (idx < utf8.size())
    {
        out.push_back(FoldAsciiLowerCp(DecodeNextUtf8Codepoint(utf8, idx)));
    }
    return out;
}

std::span<const char32_t> TrimWhitespaceSpan(std::span<const char32_t> seq) noexcept
{
    std::size_t start = 0U;
    std::size_t end   = seq.size();
    while (start < end && IsWhitespaceCp(seq[start]))
    {
        ++start;
    }
    while (end > start && IsWhitespaceCp(seq[end - 1U]))
    {
        --end;
    }
    return seq.subspan(start, end - start);
}

bool MatchesSliceAt(std::span<const char32_t> haystack,
                    std::size_t pos,
                    std::span<const char32_t> needle) noexcept
{
    if (needle.empty() || pos + needle.size() > haystack.size())
    {
        return false;
    }
    for (std::size_t i = 0U; i < needle.size(); ++i)
    {
        if (haystack[pos + i] != needle[i])
        {
            return false;
        }
    }
    return true;
}

struct SubsequenceHit
{
    bool        matched      = false;
    std::size_t startPos     = 0U;
    std::size_t totalGaps    = 0U;
    std::size_t boundaryHits = 0U;
};

SubsequenceHit FindBestSubsequence(std::span<const char32_t> haystack,
                                   std::span<const char32_t> needle) noexcept
{
    SubsequenceHit best{};
    if (needle.empty() || needle.size() > haystack.size())
    {
        return best;
    }

    int bestPenalty = std::numeric_limits<int>::max();
    const std::size_t maxStart = haystack.size() - needle.size();

    for (std::size_t s = 0U; s <= maxStart; ++s)
    {
        if (haystack[s] != needle[0])
        {
            continue;
        }

        std::size_t hIdx = s + 1U;
        std::size_t nIdx = 1U;
        std::size_t boundaryHits = (s == 0U || IsWordSeparatorCp(haystack[s - 1U])) ? 1U : 0U;

        while (nIdx < needle.size() && hIdx < haystack.size())
        {
            if (haystack[hIdx] == needle[nIdx])
            {
                if (IsWordSeparatorCp(haystack[hIdx - 1U]))
                {
                    ++boundaryHits;
                }
                ++nIdx;
            }
            ++hIdx;
        }

        if (nIdx < needle.size())
        {
            break;
        }

        const std::size_t endExclusive = hIdx;
        const std::size_t spanLen      = endExclusive - s;
        const std::size_t gaps         = spanLen - needle.size();
        const int penalty = static_cast<int>(gaps) * 8 +
                            static_cast<int>(s) * 2 -
                            static_cast<int>(boundaryHits) * 6;
        if (!best.matched || penalty < bestPenalty)
        {
            best.matched      = true;
            best.startPos     = s;
            best.totalGaps    = gaps;
            best.boundaryHits = boundaryHits;
            bestPenalty       = penalty;
        }
    }

    return best;
}

// Strict non-overlapping tier bands:
//   Band 4 [4000..4999]: Exact title prefix
//   Band 3 [3000..3899]: Word prefix in title or keyword prefix in keywords
//   Band 2 [2000..2899]: Contiguous substring in title or keywords
//   Band 1 [ 100..1899]: Ordered subsequence
int ScoreSinglePattern(std::span<const char32_t> query,
                       std::span<const char32_t> title,
                       std::span<const char32_t> keywords,
                       std::span<const char32_t> combined) noexcept
{
    if (query.empty())
    {
        return 1;
    }

    // Band 4: Exact title prefix
    if (MatchesSliceAt(title, 0U, query))
    {
        const bool exactFull = (query.size() == title.size());
        const bool wholeWord = exactFull || IsWordSeparatorCp(title[query.size()]);
        const int coverage   = static_cast<int>((200U * query.size()) / std::max<std::size_t>(1U, title.size()));
        const int rawScore   = 4000 + (exactFull ? 500 : 0) + (wholeWord ? 150 : 0) + coverage;
        return std::clamp(rawScore, 4000, 4999);
    }

    // Track earliest contiguous substring in title & keywords while scanning word/keyword prefixes
    bool        hasTitleWordPrefix    = false;
    std::size_t titleWordPrefixPos    = 0U;
    bool        titleWordWholeToken   = false;
    bool        hasTitleSubstring     = false;
    std::size_t titleSubstringPos     = 0U;

    if (title.size() >= query.size())
    {
        const std::size_t limit = title.size() - query.size();
        for (std::size_t pos = 1U; pos <= limit; ++pos)
        {
            if (!MatchesSliceAt(title, pos, query))
            {
                continue;
            }
            if (!hasTitleSubstring)
            {
                hasTitleSubstring = true;
                titleSubstringPos = pos;
            }
            if (IsWordSeparatorCp(title[pos - 1U]) && !hasTitleWordPrefix)
            {
                hasTitleWordPrefix  = true;
                titleWordPrefixPos  = pos;
                const std::size_t endPos = pos + query.size();
                titleWordWholeToken = (endPos == title.size()) || IsWordSeparatorCp(title[endPos]);
            }
        }
    }

    bool        hasKeywordPrefix      = false;
    std::size_t keywordPrefixPos      = 0U;
    bool        keywordWholeToken     = false;
    bool        hasKeywordSubstring   = false;
    std::size_t keywordSubstringPos   = 0U;

    if (keywords.size() >= query.size())
    {
        const std::size_t limit = keywords.size() - query.size();
        for (std::size_t pos = 0U; pos <= limit; ++pos)
        {
            if (!MatchesSliceAt(keywords, pos, query))
            {
                continue;
            }
            if (!hasKeywordSubstring)
            {
                hasKeywordSubstring = true;
                keywordSubstringPos = pos;
            }
            if ((pos == 0U || IsWordSeparatorCp(keywords[pos - 1U])) && !hasKeywordPrefix)
            {
                hasKeywordPrefix  = true;
                keywordPrefixPos  = pos;
                const std::size_t endPos = pos + query.size();
                keywordWholeToken = (endPos == keywords.size()) || IsWordSeparatorCp(keywords[endPos]);
            }
        }
    }

    // Band 3: Word/keyword prefix
    if (hasTitleWordPrefix)
    {
        const int posPenalty = std::min(150, static_cast<int>(titleWordPrefixPos) * 4);
        const int coverage   = static_cast<int>((100U * query.size()) / std::max<std::size_t>(1U, title.size()));
        const int rawScore   = 3450 + (titleWordWholeToken ? 120 : 0) - posPenalty + coverage;
        return std::clamp(rawScore, 3300, 3899);
    }
    if (hasKeywordPrefix)
    {
        const int posPenalty = std::min(80, static_cast<int>(keywordPrefixPos) * 2);
        const int titleBonus = hasTitleSubstring ? 60 : 0;
        const int rawScore   = 3100 + (keywordWholeToken ? 100 : 0) + titleBonus - posPenalty;
        return std::clamp(rawScore, 3000, 3299);
    }

    // Band 2: Contiguous substring
    if (hasTitleSubstring)
    {
        const int posPenalty = std::min(150, static_cast<int>(titleSubstringPos) * 4);
        const int coverage   = static_cast<int>((100U * query.size()) / std::max<std::size_t>(1U, title.size()));
        const int rawScore   = 2450 - posPenalty + coverage;
        return std::clamp(rawScore, 2300, 2899);
    }
    if (hasKeywordSubstring)
    {
        const int posPenalty = std::min(80, static_cast<int>(keywordSubstringPos) * 2);
        const int lenBonus   = std::min(60, static_cast<int>(query.size()) * 8);
        const int rawScore   = 2100 - posPenalty + lenBonus;
        return std::clamp(rawScore, 2000, 2299);
    }

    // Band 1: Ordered subsequence
    const SubsequenceHit titleSubseq = FindBestSubsequence(title, query);
    if (titleSubseq.matched)
    {
        const int gapPenalty   = std::min(550, static_cast<int>(titleSubseq.totalGaps) * 18);
        const int startPenalty = std::min(150, static_cast<int>(titleSubseq.startPos) * 5);
        const int boundBonus   = std::min(120, static_cast<int>(titleSubseq.boundaryHits) * 20);
        const int rawScore     = 1650 - gapPenalty - startPenalty + boundBonus;
        return std::clamp(rawScore, 900, 1899);
    }

    const SubsequenceHit kwSubseq = FindBestSubsequence(keywords, query);
    if (kwSubseq.matched)
    {
        const int gapPenalty   = std::min(300, static_cast<int>(kwSubseq.totalGaps) * 14);
        const int startPenalty = std::min(80, static_cast<int>(kwSubseq.startPos) * 3);
        const int boundBonus   = std::min(80, static_cast<int>(kwSubseq.boundaryHits) * 16);
        const int rawScore     = 800 - gapPenalty - startPenalty + boundBonus;
        return std::clamp(rawScore, 500, 899);
    }

    if (!combined.empty())
    {
        const SubsequenceHit combSubseq = FindBestSubsequence(combined, query);
        if (combSubseq.matched)
        {
            const int gapPenalty = std::min(250, static_cast<int>(combSubseq.totalGaps) * 10);
            const int rawScore   = 420 - gapPenalty;
            return std::clamp(rawScore, 100, 499);
        }
    }

    return 0;
}

} // namespace

void FocusNavigator::SetNodes(std::span<const FocusableNode> nodes)
{
    m_nodes.assign(nodes.begin(), nodes.end());
    if (m_focusedId >= 0)
    {
        const FocusableNode* focused = FindNode(m_focusedId);
        if (focused == nullptr || !focused->enabled)
        {
            m_focusedId = -1;
        }
    }
    else
    {
        m_focusedId = -1;
    }
}

void FocusNavigator::Clear() noexcept
{
    m_nodes.clear();
    m_focusedId      = -1;
    m_keyboardActive = false;
}

void FocusNavigator::SetFocusedId(int id, bool showRing) noexcept
{
    if (id < 0)
    {
        m_focusedId      = -1;
        m_keyboardActive = false;
        return;
    }

    const FocusableNode* node = FindNode(id);
    if (node != nullptr && node->enabled)
    {
        m_focusedId      = id;
        m_keyboardActive = showRing;
    }
}

const FocusableNode* FocusNavigator::FindNode(int id) const noexcept
{
    if (id < 0)
    {
        return nullptr;
    }
    for (const FocusableNode& node : m_nodes)
    {
        if (node.id == id)
        {
            return &node;
        }
    }
    return nullptr;
}

int FocusNavigator::StepTab(bool reverse) noexcept
{
    try
    {
        m_keyboardActive = true;

        const std::vector<std::size_t> sorted = BuildSortedEnabledIndices(m_nodes);
        if (sorted.empty())
        {
            m_focusedId = -1;
            return -1;
        }

        std::size_t currentPos = sorted.size();
        if (m_focusedId >= 0)
        {
            for (std::size_t i = 0U; i < sorted.size(); ++i)
            {
                if (m_nodes[sorted[i]].id == m_focusedId)
                {
                    currentPos = i;
                    break;
                }
            }
        }

        if (currentPos == sorted.size())
        {
            const std::size_t initialPos = reverse ? (sorted.size() - 1U) : 0U;
            m_focusedId = m_nodes[sorted[initialPos]].id;
            return m_focusedId;
        }

        const std::size_t count   = sorted.size();
        const std::size_t nextPos = reverse
            ? ((currentPos + count - 1U) % count)
            : ((currentPos + 1U) % count);
        m_focusedId = m_nodes[sorted[nextPos]].id;
        return m_focusedId;
    }
    catch (...)
    {
        return m_focusedId;
    }
}

int FocusNavigator::StepDirection(FocusDirection dir) noexcept
{
    try
    {
        m_keyboardActive = true;

        const std::vector<std::size_t> sorted = BuildSortedEnabledIndices(m_nodes);
        if (sorted.empty())
        {
            m_focusedId = -1;
            return -1;
        }

        const FocusableNode* current = FindNode(m_focusedId);
        if (current == nullptr || !current->enabled)
        {
            const bool pickLast   = (dir == FocusDirection::Up || dir == FocusDirection::Left);
            const std::size_t idx = pickLast ? (sorted.size() - 1U) : 0U;
            m_focusedId = m_nodes[sorted[idx]].id;
            return m_focusedId;
        }

        float ux = 0.0f;
        float uy = 0.0f;
        switch (dir)
        {
        case FocusDirection::Up:
            uy = -1.0f;
            break;
        case FocusDirection::Down:
            uy = 1.0f;
            break;
        case FocusDirection::Left:
            ux = -1.0f;
            break;
        case FocusDirection::Right:
            ux = 1.0f;
            break;
        default:
            uy = 1.0f;
            break;
        }

        constexpr float kForwardEps   = 1e-4f;
        constexpr float kOrthoPenalty = 2.4f;
        constexpr float kTieEps       = 1e-6f;

        const FocusPoint origin = ComputeNodeCenter(current->bounds);

        // Pass 1: Forward half-plane (dot > 1e-4f) minimizing (d_primary + 2.4f * d_ortho)
        int   bestForwardId        = -1;
        float bestForwardScore     = std::numeric_limits<float>::infinity();
        float bestForwardOrtho     = std::numeric_limits<float>::infinity();
        bool  bestForwardSameGroup = false;

        for (const std::size_t nodeIdx : sorted)
        {
            const FocusableNode& cand = m_nodes[nodeIdx];
            if (cand.id == current->id)
            {
                continue;
            }

            const FocusPoint target = ComputeNodeCenter(cand.bounds);
            const float dx          = target.x - origin.x;
            const float dy          = target.y - origin.y;
            const float dot         = dx * ux + dy * uy;
            if (dot <= kForwardEps)
            {
                continue;
            }

            const float dPrimary  = dot;
            const float dOrtho    = std::fabs(dx * uy - dy * ux);
            const float score     = dPrimary + kOrthoPenalty * dOrtho;
            const bool  sameGroup = (cand.groupOrder == current->groupOrder);

            bool better = false;
            if (score + kTieEps < bestForwardScore)
            {
                better = true;
            }
            else if (std::fabs(score - bestForwardScore) <= kTieEps)
            {
                if (dOrtho + kTieEps < bestForwardOrtho)
                {
                    better = true;
                }
                else if (std::fabs(dOrtho - bestForwardOrtho) <= kTieEps &&
                         sameGroup && !bestForwardSameGroup)
                {
                    better = true;
                }
            }

            if (better)
            {
                bestForwardId        = cand.id;
                bestForwardScore     = score;
                bestForwardOrtho     = dOrtho;
                bestForwardSameGroup = sameGroup;
            }
        }

        if (bestForwardId >= 0)
        {
            m_focusedId = bestForwardId;
            return m_focusedId;
        }

        // Pass 2: Wrap-around fallback along the opposite edge when no forward candidate exists
        int   bestWrapId        = -1;
        float bestWrapScore     = std::numeric_limits<float>::infinity();
        float bestWrapOrtho     = std::numeric_limits<float>::infinity();
        bool  bestWrapSameGroup = false;

        for (const std::size_t nodeIdx : sorted)
        {
            const FocusableNode& cand = m_nodes[nodeIdx];
            if (cand.id == current->id)
            {
                continue;
            }

            const FocusPoint target = ComputeNodeCenter(cand.bounds);
            const float dx          = target.x - origin.x;
            const float dy          = target.y - origin.y;
            const float dot         = dx * ux + dy * uy;
            if (dot >= -kForwardEps)
            {
                continue;
            }

            const float dOrtho    = std::fabs(dx * uy - dy * ux);
            const float wrapScore = dot + kOrthoPenalty * dOrtho;
            const bool  sameGroup = (cand.groupOrder == current->groupOrder);

            bool better = false;
            if (wrapScore + kTieEps < bestWrapScore)
            {
                better = true;
            }
            else if (std::fabs(wrapScore - bestWrapScore) <= kTieEps)
            {
                if (dOrtho + kTieEps < bestWrapOrtho)
                {
                    better = true;
                }
                else if (std::fabs(dOrtho - bestWrapOrtho) <= kTieEps &&
                         sameGroup && !bestWrapSameGroup)
                {
                    better = true;
                }
            }

            if (better)
            {
                bestWrapId        = cand.id;
                bestWrapScore     = wrapScore;
                bestWrapOrtho     = dOrtho;
                bestWrapSameGroup = sameGroup;
            }
        }

        if (bestWrapId >= 0)
        {
            m_focusedId = bestWrapId;
        }
        return m_focusedId;
    }
    catch (...)
    {
        return m_focusedId;
    }
}

LayoutRect ComputeTooltipPlacement(FocusPoint anchor,
                                   float boxW,
                                   float boxH,
                                   LayoutRect safeViewport,
                                   float offsetX,
                                   float offsetY) noexcept
{
    LayoutRect vp = safeViewport;
    if (!std::isfinite(vp.x) || !std::isfinite(vp.y) ||
        !std::isfinite(vp.width) || !std::isfinite(vp.height) ||
        vp.width <= 0.0f || vp.height <= 0.0f)
    {
        vp = LayoutRect{ 0.01f, 0.01f, 0.98f, 0.98f };
    }

    const float vpRight  = vp.x + vp.width;
    const float vpBottom = vp.y + vp.height;

    const float rawW = SanitizeNonNegative(boxW, 0.0f);
    const float rawH = SanitizeNonNegative(boxH, 0.0f);
    float w = std::min(rawW, vp.width);
    float h = std::min(rawH, vp.height);

    const float ax   = SanitizeCoord(anchor.x, vp.x);
    const float ay   = SanitizeCoord(anchor.y, vp.y);
    const float offX = SanitizeCoord(offsetX, 0.0f);
    const float offY = SanitizeCoord(offsetY, 0.0f);

    float x = ax + offX;
    float y = ay + offY;

    if (x + rawW > vpRight)
    {
        x = ax - w - offX;
    }
    if (y + rawH > vpBottom)
    {
        y = ay - h - offY;
    }

    const float maxX = std::max(vp.x, vpRight - w);
    const float maxY = std::max(vp.y, vpBottom - h);
    x = std::clamp(x, vp.x, maxX);
    y = std::clamp(y, vp.y, maxY);

    if (x > vp.x && (x + w) > vpRight)
    {
        x = std::nextafter(x, vp.x);
    }
    if (y > vp.y && (y + h) > vpBottom)
    {
        y = std::nextafter(y, vp.y);
    }
    if (w > 0.0f && (x + w) > vpRight)
    {
        w = std::nextafter(w, 0.0f);
    }
    if (h > 0.0f && (y + h) > vpBottom)
    {
        h = std::nextafter(h, 0.0f);
    }

    return LayoutRect{ x, y, w, h };
}

int ScoreCommandMatch(std::string_view query,
                      std::string_view title,
                      std::string_view keywords) noexcept
{
    try
    {
        const std::vector<char32_t> qDecoded = DecodeFoldedCodepoints(query);
        const std::span<const char32_t> qTrimmed = TrimWhitespaceSpan(qDecoded);
        if (qTrimmed.empty())
        {
            return 1;
        }

        const std::vector<char32_t> tDecoded = DecodeFoldedCodepoints(title);
        const std::vector<char32_t> kDecoded = DecodeFoldedCodepoints(keywords);
        const std::span<const char32_t> tTrimmed = TrimWhitespaceSpan(tDecoded);
        const std::span<const char32_t> kTrimmed = TrimWhitespaceSpan(kDecoded);
        if (tTrimmed.empty() && kTrimmed.empty())
        {
            return 0;
        }

        std::vector<char32_t> combined;
        if (!tTrimmed.empty() && !kTrimmed.empty())
        {
            combined.reserve(tTrimmed.size() + 1U + kTrimmed.size());
            combined.insert(combined.end(), tTrimmed.begin(), tTrimmed.end());
            combined.push_back(U' ');
            combined.insert(combined.end(), kTrimmed.begin(), kTrimmed.end());
        }

        const int fullScore = ScoreSinglePattern(qTrimmed, tTrimmed, kTrimmed, combined);
        if (fullScore > 0)
        {
            return fullScore;
        }

        // Multi-token unordered fallback when query contains multiple whitespace-separated terms
        std::size_t pos        = 0U;
        int         tokenCount = 0;
        int         scoreSum   = 0;
        while (pos < qTrimmed.size())
        {
            while (pos < qTrimmed.size() && IsWhitespaceCp(qTrimmed[pos]))
            {
                ++pos;
            }
            if (pos >= qTrimmed.size())
            {
                break;
            }
            const std::size_t tokStart = pos;
            while (pos < qTrimmed.size() && !IsWhitespaceCp(qTrimmed[pos]))
            {
                ++pos;
            }
            const std::span<const char32_t> token = qTrimmed.subspan(tokStart, pos - tokStart);
            const int tokScore = ScoreSinglePattern(token, tTrimmed, kTrimmed, combined);
            if (tokScore <= 0)
            {
                return 0;
            }
            ++tokenCount;
            scoreSum += tokScore;
        }

        if (tokenCount >= 2)
        {
            const int avgScore = scoreSum / tokenCount;
            return std::clamp(50 + avgScore / 100, 50, 99);
        }
        return 0;
    }
    catch (...)
    {
        return 0;
    }
}

} // namespace sakura::ui
